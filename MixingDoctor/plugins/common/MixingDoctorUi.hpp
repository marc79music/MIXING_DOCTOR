#pragma once

#include "md/LoudnessTelemetry.hpp"
#include "md/TruePeakTelemetry.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>

namespace md::ui {

inline constexpr uint32_t kBgPrimary = 0xFF131519u;
inline constexpr uint32_t kBgPanel = 0xFF1B1F26u;
inline constexpr uint32_t kBgInset = 0xFF101216u;
inline constexpr uint32_t kBorderSubtle = 0xFF2B313Cu;
inline constexpr uint32_t kTextPrimary = 0xFFE8ECF2u;
inline constexpr uint32_t kTextSecondary = 0xFF939CA9u;
inline constexpr uint32_t kTextMuted = 0xFF6B7380u;
inline constexpr uint32_t kAccentGreen = 0xFF34C77Bu;
inline constexpr uint32_t kAccentAmber = 0xFFE3A03Bu;
inline constexpr uint32_t kAccentRed = 0xFFE15B5Bu;
inline constexpr uint32_t kAccentBlue = 0xFF548FF5u;

struct LoudnessDisplayInfo {
    std::string valueText;
    std::string statusText;
    uint32_t accentHex = kTextMuted;
};

struct TruePeakDisplayInfo {
    std::string valueText;
    std::string statusText;
    uint32_t accentHex = kTextMuted;
    uint32_t valueHex = kTextPrimary;
};

inline juce::Font makeFont(float height, bool bold = false, bool mono = false) {
    auto opts = juce::FontOptions(height);
    if (mono) {
        opts = opts.withName(juce::Font::getDefaultMonospacedFontName());
    }
    if (bold) {
        opts = opts.withStyle("Bold");
    }
    return juce::Font(opts);
}

inline std::string formatDb(float db) {
    if (db <= -119.5f) {
        return "-inf dB";
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << db << " dB";
    return oss.str();
}

inline std::string formatLufs(double lufs) {
    if (!std::isfinite(lufs)) {
        return "-- LUFS";
    }
    double rounded = std::round(lufs * 10.0) / 10.0;
    if (std::abs(rounded) < 0.05) {
        rounded = 0.0;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << rounded << " LUFS";
    return oss.str();
}

inline LoudnessDisplayInfo formatLoudnessDisplay(const md::LoudnessTelemetrySnapshot& snap) {
    if (!snap.formatSupported ||
        snap.status == dsp::MeasurementStatus::InvalidConfiguration) {
        return {"-- LUFS", "UNSUPPORTED FORMAT", kAccentRed};
    }
    if (snap.status == dsp::MeasurementStatus::NumericalError) {
        return {"-- LUFS", "NUMERICAL ERROR", kAccentRed};
    }
    if (snap.capacityExceeded ||
        snap.status == dsp::MeasurementStatus::CapacityExceeded) {
        return {formatLufs(snap.integratedLufs), "CAPACITY EXCEEDED", kAccentRed};
    }
    if (snap.analysisGapDetected) {
        return {formatLufs(snap.integratedLufs), "ANALYSIS GAP", kAccentAmber};
    }
    switch (snap.status) {
        case dsp::MeasurementStatus::SilenceOrBelowGate:
            return {"-- LUFS", "SILENCE", kTextMuted};
        case dsp::MeasurementStatus::NoMeasurementYet:
            return {"-- LUFS", "MEASURING...", kAccentBlue};
        case dsp::MeasurementStatus::Valid:
            return {formatLufs(snap.integratedLufs), "MEASURING...", kAccentGreen};
        case dsp::MeasurementStatus::CapacityExceeded:
            return {formatLufs(snap.integratedLufs), "CAPACITY EXCEEDED", kAccentRed};
        case dsp::MeasurementStatus::NumericalError:
            return {"-- LUFS", "NUMERICAL ERROR", kAccentRed};
        case dsp::MeasurementStatus::InvalidConfiguration:
        default:
            return {"-- LUFS", "UNSUPPORTED FORMAT", kAccentRed};
    }
}

inline std::string formatDbtp(double dbtp) {
    if (!std::isfinite(dbtp)) {
        return "-- dBTP";
    }
    double rounded = std::round(dbtp * 10.0) / 10.0;
    if (std::abs(rounded) < 0.05) {
        rounded = 0.0;
    }
    std::ostringstream oss;
    if (rounded > 0.0) {
        oss << '+';
    }
    oss << std::fixed << std::setprecision(1) << rounded << " dBTP";
    return oss.str();
}

inline TruePeakDisplayInfo formatTruePeakDisplay(const md::TruePeakTelemetrySnapshot& snap) {
    if (!snap.formatSupported ||
        snap.status == dsp::MeasurementStatus::InvalidConfiguration) {
        return {"-- dBTP", "UNSUPPORTED FORMAT", kAccentRed, kTextMuted};
    }
    if (snap.status == dsp::MeasurementStatus::NumericalError) {
        return {"-- dBTP", "NUMERICAL ERROR", kAccentRed, kTextMuted};
    }

    const uint32_t valueCol =
        !std::isfinite(snap.maxTruePeakDbtp)
            ? kTextMuted
            : (snap.maxTruePeakDbtp > 0.05
                   ? kAccentRed
                   : (snap.maxTruePeakDbtp >= -1.05 ? kAccentAmber : kTextPrimary));

    if (snap.analysisGapDetected) {
        return {formatDbtp(snap.maxTruePeakDbtp), "ANALYSIS GAP", kAccentAmber, valueCol};
    }
    switch (snap.status) {
        case dsp::MeasurementStatus::SilenceOrBelowGate:
            return {"-- dBTP", "NO SIGNAL", kTextMuted, kTextMuted};
        case dsp::MeasurementStatus::NoMeasurementYet:
            return {"-- dBTP", "MEASURING...", kAccentBlue, kTextPrimary};
        case dsp::MeasurementStatus::Valid:
            return {formatDbtp(snap.maxTruePeakDbtp), "MEASURING...", kAccentGreen, valueCol};
        case dsp::MeasurementStatus::NumericalError:
            return {"-- dBTP", "NUMERICAL ERROR", kAccentRed, kTextMuted};
        case dsp::MeasurementStatus::CapacityExceeded:
        case dsp::MeasurementStatus::InvalidConfiguration:
        default:
            return {"-- dBTP", "UNSUPPORTED FORMAT", kAccentRed, kTextMuted};
    }
}

inline float normalizedMeter(float db) noexcept {
    constexpr float kMinDb = -70.0f;
    constexpr float kMaxDb = 0.0f;
    const float clamped = std::clamp(db, kMinDb, kMaxDb);
    return (clamped - kMinDb) / (kMaxDb - kMinDb);
}

inline void drawDualStereoMeter(juce::Graphics& g,
                                juce::Rectangle<float> bounds,
                                float rmsL,
                                float rmsR,
                                float peakL,
                                float peakR) {
    const float barGap = 4.0f;
    const float barH = std::max(4.0f, (bounds.getHeight() - barGap) * 0.5f);

    const float rmsVals[2] = {rmsL, rmsR};
    const float peakVals[2] = {peakL, peakR};

    for (int ch = 0; ch < 2; ++ch) {
        auto bar = bounds.withHeight(barH).withY(bounds.getY() + static_cast<float>(ch) * (barH + barGap));
        g.setColour(juce::Colour(kBgInset));
        g.fillRoundedRectangle(bar, 2.0f);

        const float normRms = normalizedMeter(rmsVals[ch]);
        const float normPeak = normalizedMeter(peakVals[ch]);

        if (normRms > 0.001f) {
            const float fillW = bar.getWidth() * normRms;
            juce::Colour barCol = juce::Colour(kAccentGreen);
            if (peakVals[ch] > -1.0f) {
                barCol = juce::Colour(kAccentRed);
            } else if (peakVals[ch] > -9.0f) {
                barCol = juce::Colour(kAccentAmber);
            }
            g.setColour(barCol.withAlpha(0.88f));
            g.fillRoundedRectangle(bar.withWidth(fillW), 2.0f);
        }

        if (normPeak > 0.002f) {
            const float px = bar.getX() + bar.getWidth() * normPeak;
            g.setColour(juce::Colour(peakVals[ch] > -0.5f ? kAccentRed : kTextPrimary));
            g.fillRect(px - 1.0f, bar.getY(), 2.0f, bar.getHeight());
        }

        g.setColour(juce::Colour(kBorderSubtle));
        g.drawRoundedRectangle(bar, 2.0f, 1.0f);
    }
}

inline void drawStatusTag(juce::Graphics& g,
                          juce::Rectangle<float> bounds,
                          const juce::String& text,
                          juce::Colour accent) {
    g.setColour(accent.withAlpha(0.14f));
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(accent.withAlpha(0.55f));
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);
    g.setColour(accent);
    g.setFont(makeFont(11.5f, true, false));
    g.drawText(text, bounds.toNearestInt(), juce::Justification::centred, true);
}

} // namespace md::ui
