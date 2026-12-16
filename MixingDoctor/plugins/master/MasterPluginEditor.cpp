#include "MasterPluginEditor.hpp"
#include "MixingDoctorUi.hpp"

#include <algorithm>

namespace md::plugin {

MasterPluginEditor::MasterPluginEditor(MasterPluginProcessor& processor)
    : AudioProcessorEditor(&processor),
      processor_(processor) {
    setResizable(true, true);
    setResizeLimits(620, 475, 1120, 940);
    setSize(720, 578);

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

    trackList_.setModel(this);
    trackList_.setRowHeight(48);
    trackList_.setColour(juce::ListBox::backgroundColourId, juce::Colour(ui::kBgInset));
    trackList_.setColour(juce::ListBox::outlineColourId, juce::Colour(ui::kBorderSubtle));
    trackList_.setOutlineThickness(1);
    addAndMakeVisible(trackList_);

    snapshot_ = processor_.runtime().snapshot();
    groupSelector_.setSelectedId(std::clamp<int>(snapshot_.sessionGroupId, 1, 4),
                                 juce::dontSendNotification);
    startTimerHz(15);
}

MasterPluginEditor::~MasterPluginEditor() {
    stopTimer();
    trackList_.setModel(nullptr);
}

void MasterPluginEditor::timerCallback() {
    snapshot_ = processor_.runtime().snapshot();
    const int paramGroup = (processor_.sessionGroupParam() != nullptr)
                               ? std::clamp(processor_.sessionGroupParam()->get(), 1, 4)
                               : static_cast<int>(snapshot_.sessionGroupId);
    if (groupSelector_.getSelectedId() != paramGroup) {
        groupSelector_.setSelectedId(paramGroup, juce::dontSendNotification);
    }
    trackList_.updateContent();
    trackList_.repaint();
    repaint();
}

void MasterPluginEditor::resized() {
    groupSelector_.setBounds(getWidth() - 122, 16, 104, 26);
    resetLoudnessButton_.setBounds(getWidth() - 88, 166, 62, 24);
    resetTruePeakButton_.setBounds(getWidth() - 88, 230, 62, 24);
    trackList_.setBounds(14, 278, getWidth() - 28, std::max(120, getHeight() - 312));
}

int MasterPluginEditor::getNumRows() {
    return static_cast<int>(snapshot_.session.tracks.size());
}

void MasterPluginEditor::paintListBoxItem(int rowNumber,
                                          juce::Graphics& g,
                                          int width,
                                          int height,
                                          bool /*rowIsSelected*/) {
    if (rowNumber < 0 || static_cast<std::size_t>(rowNumber) >= snapshot_.session.tracks.size()) {
        return;
    }

    const TrackEntry& tr = snapshot_.session.tracks[static_cast<std::size_t>(rowNumber)];
    g.fillAll(juce::Colour((rowNumber % 2 == 0) ? ui::kBgPanel : ui::kBgInset));

    // Track colour accent strip
    g.setColour(juce::Colour(tr.colourArgb));
    g.fillRect(4, 6, 4, height - 12);

    const std::string& label = tr.disambiguatedName.empty() ? tr.displayName : tr.disambiguatedName;
    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(13.0f, true, false));
    g.drawText(juce::String(label), 16, 6, 190, 18, juce::Justification::centredLeft, true);

    g.setColour(juce::Colour(ui::kTextMuted));
    g.setFont(ui::makeFont(10.5f, false, true));
    const juce::String metaStr = "UID:" + juce::String(tr.persistentTrackUid.toShortHex(6)) +
                                 "  PID:" + juce::String(static_cast<int>(tr.hostPid)) +
                                 "  " + juce::String(static_cast<int>(tr.sampleRate / 1000)) + "k/" +
                                 juce::String(static_cast<int>(tr.numChannels)) + "ch";
    g.drawText(metaStr, 16, 25, 220, 16, juce::Justification::centredLeft, true);

    // Status pill
    juce::String statusStr = "WAITING";
    juce::Colour statusCol(ui::kTextMuted);
    const bool bypassed = (tr.featureFlags & protocol::FeatureFlags::kIsBypassed) != 0u;
    const bool silent = (tr.featureFlags & protocol::FeatureFlags::kIsSilent) != 0u;
    if (!tr.hasFeatureFrame) {
        statusStr = "CONNECTED";
        statusCol = juce::Colour(ui::kAccentBlue);
    } else if (bypassed) {
        statusStr = "BYPASSED";
        statusCol = juce::Colour(ui::kAccentAmber);
    } else if (silent) {
        statusStr = "SILENT";
        statusCol = juce::Colour(ui::kTextSecondary);
    } else {
        statusStr = "LIVE";
        statusCol = juce::Colour(ui::kAccentGreen);
    }

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(244.0f, 13.0f, 82.0f, 22.0f),
                      statusStr,
                      statusCol);

    // RMS / Peak meter
    const float meterX = 338.0f;
    const float meterW = std::max(70.0f, static_cast<float>(width) - meterX - 188.0f);
    ui::drawDualStereoMeter(g,
                            juce::Rectangle<float>(meterX, 12.0f, meterW, 24.0f),
                            tr.rmsDb[0],
                            tr.rmsDb[1],
                            tr.peakDb[0],
                            tr.peakDb[1]);

    // Numeric RMS / Peak + Frame counter
    const float avgRms = (tr.numChannels > 1) ? 0.5f * (tr.rmsDb[0] + tr.rmsDb[1]) : tr.rmsDb[0];
    const float maxPeak = (tr.numChannels > 1) ? std::max(tr.peakDb[0], tr.peakDb[1]) : tr.peakDb[0];
    const int infoX = static_cast<int>(meterX + meterW + 10.0f);

    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(11.0f, false, true));
    g.drawText("RMS " + juce::String(ui::formatDb(avgRms)) + "  PK " + juce::String(ui::formatDb(maxPeak)),
               infoX,
               7,
               172,
               16,
               juce::Justification::centredRight,
               true);

    g.setColour(juce::Colour(tr.droppedAudioSamples > 0 ? ui::kAccentRed : ui::kTextMuted));
    g.setFont(ui::makeFont(10.5f, false, true));
    g.drawText("Frm:" + juce::String(static_cast<juce::int64>(tr.frameCount)) +
                   "  Drop:" + juce::String(static_cast<juce::int64>(tr.droppedAudioSamples)),
               infoX,
               25,
               172,
               16,
               juce::Justification::centredRight,
               true);

    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawLine(0.0f, static_cast<float>(height - 1), static_cast<float>(width), static_cast<float>(height - 1));
}

void MasterPluginEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(ui::kBgPrimary));

    const auto bounds = getLocalBounds().toFloat().reduced(14.0f);

    // Header
    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(15.5f, true, false));
    g.drawText("MIXING DOCTOR  ·  MASTER", 18, 14, 280, 22, juce::Justification::centredLeft);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, false, false));
    g.drawText("Session Monitor  ·  Zero-Latency Transparent Pass-Through  ·  ITU-R BS.1770-4",
               18,
               36,
               460,
               16,
               juce::Justification::centredLeft);

    // Server status summary card
    auto statusCard = juce::Rectangle<float>(bounds.getX(), 60.0f, bounds.getWidth(), 80.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(statusCard, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(statusCard, 8.0f, 1.0f);

    juce::String serverLabel = "SERVER STOPPED";
    juce::Colour serverCol(ui::kTextMuted);
    switch (snapshot_.bindStatus) {
        case TransportBindStatus::Ok:
            if (snapshot_.serverStarted) {
                serverLabel = "IPC SERVER LISTENING";
                serverCol = juce::Colour(ui::kAccentGreen);
            }
            break;
        case TransportBindStatus::GroupConflict:
            serverLabel = "GROUP CONFLICT";
            serverCol = juce::Colour(ui::kAccentRed);
            break;
        case TransportBindStatus::PermissionError:
            serverLabel = "PERMISSION ERROR";
            serverCol = juce::Colour(ui::kAccentRed);
            break;
        case TransportBindStatus::PathTooLong:
            serverLabel = "PATH TOO LONG";
            serverCol = juce::Colour(ui::kAccentRed);
            break;
        case TransportBindStatus::SocketError:
            serverLabel = "SOCKET ERROR";
            serverCol = juce::Colour(ui::kAccentRed);
            break;
    }

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(statusCard.getX() + 12.0f, statusCard.getY() + 12.0f, 158.0f, 22.0f),
                      serverLabel,
                      serverCol);

    const std::size_t trackCount = snapshot_.session.tracks.size();
    const juce::String trackCountStr = juce::String(static_cast<int>(trackCount)) +
                                       (trackCount == 1 ? " TRACK CONNECTED" : " TRACKS CONNECTED");
    ui::drawStatusTag(g,
                      juce::Rectangle<float>(statusCard.getX() + 178.0f, statusCard.getY() + 12.0f, 152.0f, 22.0f),
                      trackCountStr,
                      juce::Colour(trackCount > 0 ? ui::kAccentBlue : ui::kTextMuted));

    // Stereo Out bus pass-through mini-meter on right of top card
    ui::drawDualStereoMeter(g,
                            juce::Rectangle<float>(statusCard.getRight() - 172.0f,
                                                   statusCard.getY() + 12.0f,
                                                   158.0f,
                                                   22.0f),
                            snapshot_.masterBusRmsDb[0],
                            snapshot_.masterBusRmsDb[1],
                            snapshot_.masterBusPeakDb[0],
                            snapshot_.masterBusPeakDb[1]);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, false, true));
    const juce::String statsLine =
        "Master PID: " + juce::String(static_cast<int>(snapshot_.serverPid)) +
        "   Sockets: " + juce::String(static_cast<int>(snapshot_.activeConnections)) +
        "   RX Packets: " + juce::String(static_cast<juce::int64>(snapshot_.totalPacketsReceived)) +
        "   Feature Frames: " + juce::String(static_cast<juce::int64>(snapshot_.totalFeatureFramesReceived));
    g.drawText(statsLine,
               static_cast<int>(statusCard.getX() + 12.0f),
               static_cast<int>(statusCard.getY() + 42.0f),
               static_cast<int>(statusCard.getWidth() - 24.0f),
               16,
               juce::Justification::centredLeft,
               true);

    const juce::String sockLine =
        snapshot_.resolvedSocketPath.empty()
            ? ("Diagnostic: " + juce::String(snapshot_.diagnosticLog))
            : ("Socket: " + juce::String(snapshot_.resolvedSocketPath));
    g.setColour(juce::Colour(ui::kTextMuted));
    g.setFont(ui::makeFont(10.5f, false, true));
    g.drawText(sockLine,
               static_cast<int>(statusCard.getX() + 12.0f),
               static_cast<int>(statusCard.getY() + 59.0f),
               static_cast<int>(statusCard.getWidth() - 24.0f),
               16,
               juce::Justification::centredLeft,
               true);

    // Master Bus Integrated Loudness (BS.1770-4) Card
    auto lufsCard = juce::Rectangle<float>(bounds.getX(), 150.0f, bounds.getWidth(), 54.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(lufsCard, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(lufsCard, 8.0f, 1.0f);

    const ui::LoudnessDisplayInfo lufsInfo = ui::formatLoudnessDisplay(snapshot_.loudness);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, true, false));
    g.drawText("MASTER BUS INTEGRATED LOUDNESS (LUFS-I)",
               static_cast<int>(lufsCard.getX() + 12.0f),
               static_cast<int>(lufsCard.getY() + 7.0f),
               300,
               14,
               juce::Justification::centredLeft);

    g.setColour(juce::Colour(ui::kTextPrimary));
    g.setFont(ui::makeFont(20.0f, true, true));
    g.drawText(juce::String(lufsInfo.valueText),
               static_cast<int>(lufsCard.getX() + 12.0f),
               static_cast<int>(lufsCard.getY() + 23.0f),
               160,
               24,
               juce::Justification::centredLeft);

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(lufsCard.getX() + 180.0f,
                                             lufsCard.getY() + 22.0f,
                                             164.0f,
                                             22.0f),
                      juce::String(lufsInfo.statusText),
                      juce::Colour(lufsInfo.accentHex));

    // Master Bus Max True Peak (BS.1770-4) Card
    auto tpCard = juce::Rectangle<float>(bounds.getX(), 214.0f, bounds.getWidth(), 54.0f);
    g.setColour(juce::Colour(ui::kBgPanel));
    g.fillRoundedRectangle(tpCard, 8.0f);
    g.setColour(juce::Colour(ui::kBorderSubtle));
    g.drawRoundedRectangle(tpCard, 8.0f, 1.0f);

    const ui::TruePeakDisplayInfo tpInfo = ui::formatTruePeakDisplay(snapshot_.truePeak);

    g.setColour(juce::Colour(ui::kTextSecondary));
    g.setFont(ui::makeFont(11.0f, true, false));
    g.drawText("MASTER BUS MAX TRUE PEAK (dBTP)",
               static_cast<int>(tpCard.getX() + 12.0f),
               static_cast<int>(tpCard.getY() + 7.0f),
               300,
               14,
               juce::Justification::centredLeft);

    g.setColour(juce::Colour(tpInfo.valueHex));
    g.setFont(ui::makeFont(20.0f, true, true));
    g.drawText(juce::String(tpInfo.valueText),
               static_cast<int>(tpCard.getX() + 12.0f),
               static_cast<int>(tpCard.getY() + 23.0f),
               160,
               24,
               juce::Justification::centredLeft);

    ui::drawStatusTag(g,
                      juce::Rectangle<float>(tpCard.getX() + 180.0f,
                                             tpCard.getY() + 22.0f,
                                             164.0f,
                                             22.0f),
                      juce::String(tpInfo.statusText),
                      juce::Colour(tpInfo.accentHex));

    // Empty-state overlay inside list box bounds when 0 tracks connected
    if (trackCount == 0) {
        const auto listBounds = trackList_.getBounds();
        g.setColour(juce::Colour(ui::kTextSecondary));
        g.setFont(ui::makeFont(12.5f, false, false));
        const juce::String msg =
            (snapshot_.bindStatus == TransportBindStatus::GroupConflict)
                ? "Another MIXING DOCTOR MASTER instance already owns Group " +
                      juce::String(static_cast<int>(snapshot_.sessionGroupId)) +
                      ". Close the duplicate MASTER or select a different Group."
                : "No MIXING DOCTOR TRACK instances connected on Group " +
                      juce::String(static_cast<int>(snapshot_.sessionGroupId)) +
                      ". Insert MIXING DOCTOR TRACK on audio or instrument tracks.";
        g.drawFittedText(msg, listBounds.reduced(24), juce::Justification::centred, 3);
    }

    // Footer
    g.setColour(juce::Colour(ui::kTextMuted));
    g.setFont(ui::makeFont(10.5f, false, true));
    g.drawText("Stereo Out Bus RMS L/R: " + juce::String(ui::formatDb(snapshot_.masterBusRmsDb[0])) +
                   " / " + juce::String(ui::formatDb(snapshot_.masterBusRmsDb[1])) +
                   "   Peak: " + juce::String(ui::formatDb(std::max(snapshot_.masterBusPeakDb[0],
                                                                      snapshot_.masterBusPeakDb[1]))),
               16,
               getHeight() - 26,
               getWidth() - 32,
               16,
               juce::Justification::centredLeft,
               true);
}

} // namespace md::plugin
