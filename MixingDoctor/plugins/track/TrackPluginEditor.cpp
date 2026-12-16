#include "TrackPluginEditor.hpp"
#include "MixingDoctorUi.hpp"

#include <algorithm>

namespace md::plugin {

TrackPluginEditor::TrackPluginEditor(TrackPluginProcessor& processor)
    : AudioProcessorEditor(&processor),
      processor_(processor) {
    setSize(450, 432);

    groupSelector_.addItem("Group 1", 1);
    groupSelector_.addItem("Group 2", 2);
    groupSelector_.addItem("Group 3", 3);
    groupSelector_.addItem("Group 4", 4);
    groupSelector_.setColour(juce::ComboBox::backgroundColourId, juce::Colour(ui::kBgInset));
    groupSelector_.setColour(juce::ComboBox::outlineColourId, juce::Colour(ui::kBorderSubtle));
    groupSelector_.setColour(juce::ComboBox::textColourId, juce::Colour(ui::kTextPrimary));
    groupSelector_.onChange = [this] {
        const int sel = groupSelector_.getSelectedId();
        if (sel >= 1 && sel <= 4) {
            if (auto* param = processor_.sessionGroupParam()) {
                param->beginChangeGesture();
                *param = sel;
                param->endChangeGesture();
            }
        }
    };
    addAndMakeVisible(groupSelector_);

    resetLoudnessButton_.setColour(juce::TextButton::buttonColourId, juce::Colour(ui::kBgInset));
    resetLoudnessButton_.setColour(juce::TextButton::textColourOffId, juce::Colour(ui::kTextPrimary));
    resetLoudnessButton_.onClick = [this] {
        processor_.runtime().resetLoudnessMeasurement();
        snapshot_ = processor_.runtime().snapshot();
        repaint();
    };
    addAndMakeVisible(resetLoudnessButton_);

    resetTruePeakButton_.setColour(juce::TextButton::buttonColourId, juce::Colour(ui::kBgInset));
    resetTruePeakButton_.setColour(juce::TextButton::textColourOffId, juce::Colour(ui::kTextPrimary));
    resetTruePeakButton_.onClick = [this] {
        processor_.runtime().resetTruePeakMeasurement();
        snapshot_ = processor_.runtime().snapshot();
        repaint();
    };
    addAndMakeVisible(resetTruePeakButton_);

    snapshot_ = processor_.runtime().snapshot();
    groupSelector_.setSelectedId(std::clamp<int>(snapshot_.sessionGroupId, 1, 4),
                                 juce::dontSendNotification);
    startTimerHz(15);
}

TrackPluginEditor::~TrackPluginEditor() {
    stopTimer();
}

void TrackPluginEditor::timerCallback() {
    snapshot_ = processor_.runtime().snapshot();
    const int paramGroup = (processor_.sessionGroupParam() != nullptr)
                               ? std::clamp(processor_.sessionGroupParam()->get(), 1, 4)
                               : static_cast<int>(snapshot_.sessionGroupId);
    if (groupSelector_.getSelectedId() != paramGroup) {
        groupSelector_.setSelectedId(paramGroup, juce::dontSendNotification);
    }
    repaint();
}

void TrackPluginEditor::resized() {
    groupSelector_.setBounds(getWidth() - 122, 16, 104, 26);
    resetLoudnessButton_.setBounds(getWidth() - 88, 283, 62, 24);
    resetTruePeakButton_.setBounds(getWidth() - 88, 357, 62, 24);
}

void TrackPluginEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(ui::kBgPrimary));

    const auto bounds = getLocalBounds().toFloat().reduced(14.0f);

    // Header
    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(15.5f, true, false));
    g.drawText("MIXING DOCTOR  ·  TRACK", 18, 14, 260, 22, juce::Justification::centredLeft);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, false, false));
    g.drawText("Zero-Latency Transparent Pass-Through  ·  ITU-R BS.1770-4",
               18,
               36,
               310,
               16,
               juce::Justification::centredLeft);

    // Status + Identity Card
    auto cardTop = juce::Rectangle<float>(bounds.getX(), 62.0f, bounds.getWidth(), 94.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(cardTop, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(cardTop, 8.0f, 1.0f);

    juce::String statusLabel = "DISCONNECTED";
    juce::Colour statusColour(ui::kTextMuted);
    switch (snapshot_.connectionState) {
        case ClientConnectionState::Connected:
            if (snapshot_.sessionConflict) {
                statusLabel = "SESSION CONFLICT";
                statusColour = juce::Colour(ui::kAccentRed);
            } else {
                statusLabel = "CONNECTED TO MASTER";
                statusColour = juce::Colour(ui::kAccentGreen);
            }
            break;
        case ClientConnectionState::Connecting:
            statusLabel = "CONNECTING";
            statusColour = juce::Colour(ui::kAccentBlue);
            break;
        case ClientConnectionState::Reconnecting:
            statusLabel = "RECONNECTING";
            statusColour = juce::Colour(ui::kAccentAmber);
            break;
        case ClientConnectionState::Disconnected:
            statusLabel = "DISCONNECTED";
            statusColour = juce::Colour(ui::kTextMuted);
            break;
    }

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(cardTop.getX() + 12.0f, cardTop.getY() + 12.0f, 152.0f, 22.0f),
                      statusLabel,
                      statusColour);

    // Track swatch & name
    g.setColour(juce::Colour(snapshot_.colourArgb));
    g.fillRoundedRectangle(cardTop.getX() + 176.0f, cardTop.getY() + 16.0f, 10.0f, 14.0f, 2.0f);

    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(13.5f, true, false));
    g.drawText(juce::String(snapshot_.displayName),
               static_cast<int>(cardTop.getX() + 194.0f),
               static_cast<int>(cardTop.getY() + 12.0f),
               static_cast<int>(cardTop.getWidth() - 206.0f),
               22,
               juce::Justification::centredLeft,
               true);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, false, true));
    const juce::String idLine = "UID: " + juce::String(snapshot_.persistentUidHex) +
                                "   Runtime: " + juce::String(snapshot_.runtimeIdHex) +
                                "   PID: " + juce::String(static_cast<int>(snapshot_.hostPid));
    g.drawText(idLine,
               static_cast<int>(cardTop.getX() + 12.0f),
               static_cast<int>(cardTop.getY() + 44.0f),
               static_cast<int>(cardTop.getWidth() - 24.0f),
               18,
               juce::Justification::centredLeft,
               true);

    const juce::String peerLine =
        "Master PID: " +
        (snapshot_.serverPid > 0 ? juce::String(static_cast<int>(snapshot_.serverPid)) : juce::String("--")) +
        "   Audio: " + juce::String(static_cast<int>(snapshot_.sampleRate)) + " Hz / " +
        juce::String(static_cast<int>(snapshot_.numChannels)) + " ch" +
        "   TX Frames: " + juce::String(static_cast<juce::int64>(snapshot_.txFeatureFrames));
    g.drawText(peerLine,
               static_cast<int>(cardTop.getX() + 12.0f),
               static_cast<int>(cardTop.getY() + 66.0f),
               static_cast<int>(cardTop.getWidth() - 24.0f),
               18,
               juce::Justification::centredLeft,
               true);

    // Signal Activity Card
    auto cardSig = juce::Rectangle<float>(bounds.getX(), 166.0f, bounds.getWidth(), 82.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(cardSig, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(cardSig, 8.0f, 1.0f);

    const juce::String actText = snapshot_.isBypassed
                                     ? "BYPASSED (PASS-THROUGH)"
                                     : (snapshot_.isSilent ? "SILENT" : "SIGNAL ACTIVE");
    const juce::Colour actCol(snapshot_.isBypassed
                                  ? ui::kAccentAmber
                                  : (snapshot_.isSilent ? ui::kTextMuted : ui::kAccentGreen));

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.5f, true, false));
    g.drawText("SIGNAL ACTIVITY",
               static_cast<int>(cardSig.getX() + 12.0f),
               static_cast<int>(cardSig.getY() + 10.0f),
               140,
               18,
               juce::Justification::centredLeft);

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(cardSig.getRight() - 166.0f, cardSig.getY() + 8.0f, 154.0f, 20.0f),
                      actText,
                      actCol);

    ui::drawDualStereoMeter(g,
                            juce::Rectangle<float>(cardSig.getX() + 12.0f,
                                                   cardSig.getY() + 34.0f,
                                                   cardSig.getWidth() - 24.0f,
                                                   22.0f),
                            snapshot_.rmsDb[0],
                            snapshot_.rmsDb[1],
                            snapshot_.peakDb[0],
                            snapshot_.peakDb[1]);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, false, true));
    const juce::String lvlText =
        "RMS L/R: " + juce::String(ui::formatDb(snapshot_.rmsDb[0])) + " / " +
        juce::String(ui::formatDb(snapshot_.rmsDb[1])) +
        "   Peak: " + juce::String(ui::formatDb(std::max(snapshot_.peakDb[0], snapshot_.peakDb[1]))) +
        "   Drops: " + juce::String(static_cast<juce::int64>(snapshot_.droppedAudioSamples));
    g.drawText(lvlText,
               static_cast<int>(cardSig.getX() + 12.0f),
               static_cast<int>(cardSig.getY() + 60.0f),
               static_cast<int>(cardSig.getWidth() - 24.0f),
               16,
               juce::Justification::centredLeft,
               true);

    // Integrated Loudness (BS.1770-4) Card
    auto cardLufs = juce::Rectangle<float>(bounds.getX(), 258.0f, bounds.getWidth(), 64.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(cardLufs, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(cardLufs, 8.0f, 1.0f);

    const ui::LoudnessDisplayInfo lufsInfo = ui::formatLoudnessDisplay(snapshot_.loudness);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, true, false));
    g.drawText("INTEGRATED LOUDNESS (LUFS-I)",
               static_cast<int>(cardLufs.getX() + 12.0f),
               static_cast<int>(cardLufs.getY() + 8.0f),
               210,
               16,
               juce::Justification::centredLeft);

    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(21.0f, true, true));
    g.drawText(juce::String(lufsInfo.valueText),
               static_cast<int>(cardLufs.getX() + 12.0f),
               static_cast<int>(cardLufs.getY() + 27.0f),
               154,
               28,
               juce::Justification::centredLeft);

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(cardLufs.getX() + 174.0f,
                                             cardLufs.getY() + 26.0f,
                                             164.0f,
                                             22.0f),
                      juce::String(lufsInfo.statusText),
                      juce::Colour(lufsInfo.accentHex));

    // Max True Peak (BS.1770-4) Card
    auto cardTp = juce::Rectangle<float>(bounds.getX(), 332.0f, bounds.getWidth(), 64.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(cardTp, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(cardTp, 8.0f, 1.0f);

    const ui::TruePeakDisplayInfo tpInfo = ui::formatTruePeakDisplay(snapshot_.truePeak);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, true, false));
    g.drawText("MAX TRUE PEAK (dBTP)",
               static_cast<int>(cardTp.getX() + 12.0f),
               static_cast<int>(cardTp.getY() + 8.0f),
               210,
               16,
               juce::Justification::centredLeft);

    g.setColour(juce::Colour(tpInfo.valueHex));
    g.setFont(ui::makeFont(21.0f, true, true));
    g.drawText(juce::String(tpInfo.valueText),
               static_cast<int>(cardTp.getX() + 12.0f),
               static_cast<int>(cardTp.getY() + 27.0f),
               154,
               28,
               juce::Justification::centredLeft);

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(cardTp.getX() + 174.0f,
                                             cardTp.getY() + 26.0f,
                                             164.0f,
                                             22.0f),
                      juce::String(tpInfo.statusText),
                      juce::Colour(tpInfo.accentHex));

    // Footer socket path
    g.setColour(juce::Colour(ui::kTextMuted));
    g.setFont(ui::makeFont(10.5f, false, true));
    const juce::String sockStr = snapshot_.resolvedSocketPath.empty()
                                     ? "Socket: resolving..."
                                     : ("Socket: " + juce::String(snapshot_.resolvedSocketPath));
    g.drawText(sockStr,
               static_cast<int>(bounds.getX()),
               getHeight() - 26,
               static_cast<int>(bounds.getWidth()),
               18,
               juce::Justification::centredLeft,
               true);
}

} // namespace md::plugin
