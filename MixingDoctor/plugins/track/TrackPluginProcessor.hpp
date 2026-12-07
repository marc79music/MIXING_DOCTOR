#pragma once

#include "MixingDoctorPluginUtils.hpp"
#include "md/TrackRuntime.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>

namespace md::plugin {

class TrackPluginProcessor final : public juce::AudioProcessor {
public:
    TrackPluginProcessor();
    ~TrackPluginProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    bool supportsDoublePrecisionProcessing() const override { return true; }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlock(juce::AudioBuffer<double>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlockBypassed(juce::AudioBuffer<double>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override;
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int index) override { juce::ignoreUnused(index); }
    const juce::String getProgramName(int index) override {
        juce::ignoreUnused(index);
        return {};
    }
    void changeProgramName(int index, const juce::String& newName) override {
        juce::ignoreUnused(index, newName);
    }

    void updateTrackProperties(const TrackProperties& properties) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    [[nodiscard]] TrackRuntime& runtime() noexcept { return runtime_; }
    [[nodiscard]] const TrackRuntime& runtime() const noexcept { return runtime_; }
    [[nodiscard]] juce::AudioParameterInt* sessionGroupParam() const noexcept {
        return sessionGroupParam_;
    }

private:
    friend class SafeProcessorTimer<TrackPluginProcessor>;

    void onTimerTick();
    void applyPendingStateOnMessageThread();

    juce::AudioParameterInt* sessionGroupParam_ = nullptr;
    TrackRuntime runtime_;

    std::mutex stateMutex_;
    uint16_t appliedGroup_ = 1;
    uint16_t pendingGroup_ = 1;
    bool hasPendingParamSync_ = false;
    bool stateRestored_ = false;
    bool runtimeStarted_ = false;
    std::chrono::steady_clock::time_point constructedAt_;

    std::shared_ptr<ProcessorHandle<TrackPluginProcessor>> handle_;
    std::shared_ptr<SafeProcessorTimer<TrackPluginProcessor>> timerBridge_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrackPluginProcessor)
};

} // namespace md::plugin
