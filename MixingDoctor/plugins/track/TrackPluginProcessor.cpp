#include "TrackPluginProcessor.hpp"
#include "TrackPluginEditor.hpp"

#include <algorithm>

namespace md::plugin {

namespace {
constexpr auto kDefaultStartupGracePeriod = std::chrono::milliseconds(200);
} // namespace

TrackPluginProcessor::TrackPluginProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      constructedAt_(std::chrono::steady_clock::now()),
      handle_(std::make_shared<ProcessorHandle<TrackPluginProcessor>>()) {
    sessionGroupParam_ = new juce::AudioParameterInt(
        juce::ParameterID{"sessionGroup", 1},
        "Session Group",
        1,
        4,
        1);
    addParameter(sessionGroupParam_);

    setLatencySamples(0);

    handle_->owner = this;
    timerBridge_ = std::make_shared<SafeProcessorTimer<TrackPluginProcessor>>(handle_);
    // Wait briefly for host setStateInformation() before falling back to default Group 1
    timerBridge_->startOnMessageThreadOrAsync(50, timerBridge_);
}

TrackPluginProcessor::~TrackPluginProcessor() {
    {
        std::lock_guard<std::mutex> lock(handle_->mutex);
        handle_->owner = nullptr;
    }
    timerBridge_->stopSafely(timerBridge_);
    runtime_.release();
    runtime_.stop();
}

const juce::String TrackPluginProcessor::getName() const {
    return JucePlugin_Name;
}

bool TrackPluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto& mainIn = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainOut != mainIn) {
        return false;
    }
    return mainOut == juce::AudioChannelSet::mono() ||
           mainOut == juce::AudioChannelSet::stereo();
}

void TrackPluginProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    setLatencySamples(0);
    const std::size_t ch = static_cast<std::size_t>(std::clamp(getTotalNumInputChannels(), 1, 2));
    const std::size_t blk = static_cast<std::size_t>(std::max(samplesPerBlock, 64));
    runtime_.prepare(sampleRate, ch, blk);
}

void TrackPluginProcessor::releaseResources() {
    runtime_.release();
}

void TrackPluginProcessor::processBlock(juce::AudioBuffer<float>& buffer,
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

void TrackPluginProcessor::processBlock(juce::AudioBuffer<double>& buffer,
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

void TrackPluginProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer,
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

void TrackPluginProcessor::processBlockBypassed(juce::AudioBuffer<double>& buffer,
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

void TrackPluginProcessor::updateTrackProperties(const TrackProperties& properties) {
    const bool hasName = properties.name.has_value() && properties.name->isNotEmpty();
    const std::string name = hasName ? properties.name->toStdString() : std::string{};
    const bool hasColour = properties.colourARGB.has_value();
    const uint32_t colour = hasColour ? *properties.colourARGB : 0xFF5A6578u;
    runtime_.setTrackMetadata(name, hasName, colour, hasColour);
}

void TrackPluginProcessor::getStateInformation(juce::MemoryBlock& destData) {
    uint16_t grp = 1;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (hasPendingParamSync_) {
            grp = pendingGroup_;
        } else {
            grp = static_cast<uint16_t>(std::clamp(sessionGroupParam_->get(), 1, 4));
        }
    }
    saveTrackStateXml(destData, grp, runtime_.persistentTrackUid());
}

void TrackPluginProcessor::setStateInformation(const void* data, int sizeInBytes) {
    uint16_t loadedGroup = 1;
    Uuid loadedUid{};
    bool hasUid = false;
    loadTrackStateXml(data, sizeInBytes, loadedGroup, loadedUid, hasUid);

    if (hasUid) {
        runtime_.setPersistentTrackUid(loadedUid);
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        pendingGroup_ = loadedGroup;
        hasPendingParamSync_ = true;
        stateRestored_ = true;
        appliedGroup_ = loadedGroup;
        if (!runtimeStarted_) {
            runtimeStarted_ = true;
            runtime_.start(loadedGroup);
        } else {
            runtime_.setSessionGroup(loadedGroup);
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

void TrackPluginProcessor::applyPendingStateOnMessageThread() {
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

void TrackPluginProcessor::onTimerTick() {
    applyPendingStateOnMessageThread();

    const uint16_t paramGroup = static_cast<uint16_t>(std::clamp(sessionGroupParam_->get(), 1, 4));
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (!runtimeStarted_) {
            const bool graceElapsed =
                (std::chrono::steady_clock::now() - constructedAt_) >= kDefaultStartupGracePeriod;
            if (stateRestored_ || paramGroup != 1u || graceElapsed) {
                const uint16_t initialGroup = stateRestored_ ? pendingGroup_ : paramGroup;
                appliedGroup_ = initialGroup;
                runtimeStarted_ = true;
                runtime_.start(initialGroup);
            }
        } else if (!hasPendingParamSync_ && paramGroup != appliedGroup_) {
            appliedGroup_ = paramGroup;
            runtime_.setSessionGroup(paramGroup);
        }
    }

    if (runtime_.consumeUidReassignedFlag()) {
        updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
    }
}

juce::AudioProcessorEditor* TrackPluginProcessor::createEditor() {
    return new TrackPluginEditor(*this);
}

} // namespace md::plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new md::plugin::TrackPluginProcessor();
}
