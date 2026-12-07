#pragma once

#include "MixingDoctorPluginUtils.hpp"
#include "md/MasterRuntime.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>

namespace md::plugin {

class MasterPluginProcessor final : public juce::AudioProcessor {
public:
    MasterPluginProcessor();
    ~MasterPluginProcessor() override;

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

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    [[nodiscard]] MasterRuntime& runtime() noexcept { return runtime_; }
    [[nodiscard]] const MasterRuntime& runtime() const noexcept { return runtime_; }
    [[nodiscard]] juce::AudioParameterInt* sessionGroupParam() const noexcept {
        return sessionGroupParam_;
    }

private:
    friend class SafeProcessorTimer<MasterPluginProcessor>;

    void onTimerTick();
    void applyPendingStateOnMessageThread();

    juce::AudioParameterInt* sessionGroupParam_ = nullptr;
    MasterRuntime runtime_;

    std::mutex stateMutex_;
    uint16_t appliedGroup_ = 1;
    uint16_t pendingGroup_ = 1;
    bool hasPendingParamSync_ = false;
    bool stateRestored_ = false;
    bool runtimeStarted_ = false;
    std::chrono::steady_clock::time_point constructedAt_;

    std::shared_ptr<ProcessorHandle<MasterPluginProcessor>> handle_;
    std::shared_ptr<SafeProcessorTimer<MasterPluginProcessor>> timerBridge_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MasterPluginProcessor)
};

} // namespace md::plugin
