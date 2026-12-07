#include "MasterPluginProcessor.hpp"
#include "MasterPluginEditor.hpp"

#include <algorithm>

namespace md::plugin {

MasterPluginProcessor::MasterPluginProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      handle_(std::make_shared<ProcessorHandle<MasterPluginProcessor>>()) {
    sessionGroupParam_ = new juce::AudioParameterInt(
        juce::ParameterID{"sessionGroup", 1},
        "Session Group",
        1,
        4,
        1);
    addParameter(sessionGroupParam_);

    setLatencySamples(0);

    handle_->owner = this;
    timerBridge_ = std::make_shared<SafeProcessorTimer<MasterPluginProcessor>>(handle_);
    // Wait briefly for host setStateInformation() before binding default Group 1
    timerBridge_->startOnMessageThreadOrAsync(50, timerBridge_);
}

MasterPluginProcessor::~MasterPluginProcessor() {
    {
        std::lock_guard<std::mutex> lock(handle_->mutex);
        handle_->owner = nullptr;
    }
    timerBridge_->stopSafely(timerBridge_);
    runtime_.release();
    stateController_.beginShutdown([this] { runtime_.stop(); });
}

const juce::String MasterPluginProcessor::getName() const {
    return JucePlugin_Name;
}

bool MasterPluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto& mainIn = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainOut != mainIn) {
        return false;
    }
    return mainOut == juce::AudioChannelSet::mono() ||
           mainOut == juce::AudioChannelSet::stereo();
}

void MasterPluginProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    setLatencySamples(0);
    const std::size_t ch = static_cast<std::size_t>(std::clamp(getTotalNumInputChannels(), 1, 2));
    const std::size_t blk = static_cast<std::size_t>(std::max(samplesPerBlock, 64));
    runtime_.prepare(sampleRate, ch, blk);
}

void MasterPluginProcessor::releaseResources() {
    runtime_.release();
}

void MasterPluginProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midiMessages) {
    juce::ignoreUnused(midiMessages);
    // Bit-transparent pass-through: NEVER modify audio buffer contents.
    const std::size_t numCh = static_cast<std::size_t>(std::max(0, buffer.getNumChannels()));
    const std::size_t numSamples = static_cast<std::size_t>(std::max(0, buffer.getNumSamples()));
    runtime_.tapAudioFloat(buffer.getArrayOfReadPointers(),
                           numCh,
                           numSamples,
                           capturePlayhead(getPlayHead()),
                           false);
}

void MasterPluginProcessor::processBlock(juce::AudioBuffer<double>& buffer,
                                         juce::MidiBuffer& midiMessages) {
    juce::ignoreUnused(midiMessages);
    // Bit-transparent 64-bit pass-through: NEVER modify audio buffer contents.
    const std::size_t numCh = static_cast<std::size_t>(std::max(0, buffer.getNumChannels()));
    const std::size_t numSamples = static_cast<std::size_t>(std::max(0, buffer.getNumSamples()));
    runtime_.tapAudioDouble(buffer.getArrayOfReadPointers(),
                            numCh,
                            numSamples,
                            capturePlayhead(getPlayHead()),
                            false);
}

void MasterPluginProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages) {
    juce::ignoreUnused(midiMessages);
    const std::size_t numCh = static_cast<std::size_t>(std::max(0, buffer.getNumChannels()));
    const std::size_t numSamples = static_cast<std::size_t>(std::max(0, buffer.getNumSamples()));
    runtime_.tapAudioFloat(buffer.getArrayOfReadPointers(),
                           numCh,
                           numSamples,
                           capturePlayhead(getPlayHead()),
                           true);
}

void MasterPluginProcessor::processBlockBypassed(juce::AudioBuffer<double>& buffer,
                                                 juce::MidiBuffer& midiMessages) {
    juce::ignoreUnused(midiMessages);
    const std::size_t numCh = static_cast<std::size_t>(std::max(0, buffer.getNumChannels()));
    const std::size_t numSamples = static_cast<std::size_t>(std::max(0, buffer.getNumSamples()));
    runtime_.tapAudioDouble(buffer.getArrayOfReadPointers(),
                            numCh,
                            numSamples,
                            capturePlayhead(getPlayHead()),
                            true);
}

void MasterPluginProcessor::getStateInformation(juce::MemoryBlock& destData) {
    const uint16_t paramGrp =
        (sessionGroupParam_ != nullptr)
            ? static_cast<uint16_t>(std::clamp(sessionGroupParam_->get(), 1, 4))
            : uint16_t{1};
    const uint16_t grp = stateController_.getStateGroup(paramGrp);
    saveMasterStateXml(destData, grp);
}

void MasterPluginProcessor::setStateInformation(const void* data, int sizeInBytes) {
    uint16_t loadedGroup = 1;
    loadMasterStateXml(data, sizeInBytes, loadedGroup);

    const uint64_t stateGen = stateController_.onSetStateInformation(loadedGroup);
    stateController_.reconcileFromStateLoad(
        [this](uint16_t grp) { (void)runtime_.start(grp); },
        [this](uint16_t grp) { (void)runtime_.setSessionGroup(grp); });

    if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        mm != nullptr && mm->isThisTheMessageThread()) {
        applyPendingStateOnMessageThread(stateGen);
    } else if (mm != nullptr) {
        auto h = handle_;
        juce::MessageManager::callAsync([h, stateGen] {
            std::lock_guard<std::mutex> lock(h->mutex);
            if (h->owner != nullptr) {
                h->owner->applyPendingStateOnMessageThread(stateGen);
            }
        });
    }
}

void MasterPluginProcessor::applyPendingStateOnMessageThread(
    std::optional<uint64_t> expectedGeneration) {
    const auto sync = stateController_.beginParamSync(expectedGeneration);
    if (!sync.has_value()) {
        return;
    }
    if (sessionGroupParam_ != nullptr) {
        *sessionGroupParam_ = static_cast<int>(sync->group);
    }
    stateController_.finishParamSync(sync->generation);
}

void MasterPluginProcessor::onTimerTick() {
    applyPendingStateOnMessageThread(std::nullopt);

    const uint16_t paramGroup =
        (sessionGroupParam_ != nullptr)
            ? static_cast<uint16_t>(std::clamp(sessionGroupParam_->get(), 1, 4))
            : uint16_t{1};

    stateController_.reconcileOnTimer(
        paramGroup,
        [this](uint16_t grp) { (void)runtime_.start(grp); },
        [this](uint16_t grp) { (void)runtime_.setSessionGroup(grp); });
}

juce::AudioProcessorEditor* MasterPluginProcessor::createEditor() {
    return new MasterPluginEditor(*this);
}

} // namespace md::plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new md::plugin::MasterPluginProcessor();
}
