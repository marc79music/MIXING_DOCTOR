#pragma once

#include "TrackPluginProcessor.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

namespace md::plugin {

class TrackPluginEditor final : public juce::AudioProcessorEditor,
                                private juce::Timer {
public:
    explicit TrackPluginEditor(TrackPluginProcessor& processor);
    ~TrackPluginEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    TrackPluginProcessor& processor_;
    TrackUiSnapshot snapshot_;
    juce::ComboBox groupSelector_;
    juce::TextButton resetLoudnessButton_{"Reset"};
    juce::TextButton resetTruePeakButton_{"Reset"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrackPluginEditor)
};

} // namespace md::plugin
