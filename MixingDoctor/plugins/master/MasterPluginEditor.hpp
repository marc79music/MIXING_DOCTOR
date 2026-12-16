#pragma once

#include "MasterPluginProcessor.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

namespace md::plugin {

class MasterPluginEditor final : public juce::AudioProcessorEditor,
                                 private juce::Timer,
                                 private juce::ListBoxModel {
public:
    explicit MasterPluginEditor(MasterPluginProcessor& processor);
    ~MasterPluginEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    int getNumRows() override;
    void paintListBoxItem(int rowNumber,
                          juce::Graphics& g,
                          int width,
                          int height,
                          bool rowIsSelected) override;

    MasterPluginProcessor& processor_;
    MasterUiSnapshot snapshot_;
    juce::ComboBox groupSelector_;
    juce::TextButton resetLoudnessButton_{"Reset"};
    juce::TextButton resetTruePeakButton_{"Reset"};
    juce::ListBox trackList_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MasterPluginEditor)
};

} // namespace md::plugin
