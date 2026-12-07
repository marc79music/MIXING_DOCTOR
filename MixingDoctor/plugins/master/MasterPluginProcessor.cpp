#include "MasterPluginProcessor.hpp"
#include "MasterPluginEditor.hpp"

#include <algorithm>

namespace md::plugin {

namespace {
constexpr auto kDefaultStartupGracePeriod = std::chrono::milliseconds(200);
} // namespace

MasterPluginProcessor::MasterPluginProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      constructedAt_(std::chrono::steady_clock::now()),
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
    runtime_.stop();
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
    uint16_t grp = 1;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (hasPendingParamSync_) {
            grp = pendingGroup_;
        } else {
            grp = static_cast<uint16_t>(std::clamp(sessionGroupParam_->get(), 1, 4));
        }
    }
    saveMasterStateXml(destData, grp);
}

void MasterPluginProcessor::setStateInformation(const void* data, int sizeInBytes) {
    uint16_t loadedGroup = 1;
    loadMasterStateXml(data, sizeInBytes, loadedGroup);

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        pendingGroup_ = loadedGroup;
        hasPendingParamSync_ = true;
        stateRestored_ = true;
        appliedGroup_ = loadedGroup;
        if (!runtimeStarted_) {
            runtimeStarted_ = true;
            (void)runtime_.start(loadedGroup);
        } else {
            (void)runtime_.setSessionGroup(loadedGroup);
        }
    }

    if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        mm != nullptr && mm->isThisTheMessageThread()) {
        applyPendingStateOnMessageThread();
    } else if (mm != nullptr) {
        auto h = handle_;
        juce::MessageManager::callAsync([h] {
            std::lock_guard<std::mutex> lock(h->mutex);
            if (h->owner != nullptr) {
                h->owner->applyPendingStateOnMessageThread();
            }
        });
    }
}

void MasterPluginProcessor::applyPendingStateOnMessageThread() {
    uint16_t groupToApply = 1;
    bool shouldApplyParam = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (hasPendingParamSync_) {
            groupToApply = pendingGroup_;
            hasPendingParamSync_ = false;
            shouldApplyParam = true;
        }
    }
    if (shouldApplyParam && sessionGroupParam_ != nullptr) {
        *sessionGroupParam_ = static_cast<int>(groupToApply);
    }
}

void MasterPluginProcessor::onTimerTick() {
    applyPendingStateOnMessageThread();

    const uint16_t paramGroup = static_cast<uint16_t>(std::clamp(sessionGroupParam_->get(), 1, 4));
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (!runtimeStarted_) {
        const bool graceElapsed =
            (std::chrono::steady_clock::now() - constructedAt_) >= kDefaultStartupGracePeriod;
        if (stateRestored_ || paramGroup != 1u || graceElapsed) {
            const uint16_t initialGroup = stateRestored_ ? pendingGroup_ : paramGroup;
            appliedGroup_ = initialGroup;
            runtimeStarted_ = true;
            (void)runtime_.start(initialGroup);
        }
    } else if (!hasPendingParamSync_ && paramGroup != appliedGroup_) {
        appliedGroup_ = paramGroup;
        (void)runtime_.setSessionGroup(paramGroup);
    }
}

juce::AudioProcessorEditor* MasterPluginProcessor::createEditor() {
    return new MasterPluginEditor(*this);
}

} // namespace md::plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new md::plugin::MasterPluginProcessor();
}
