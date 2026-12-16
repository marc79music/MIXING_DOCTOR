#pragma once

#include "dsp/IntegratedLoudness.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace md::dsp {

/**
 * Calibration and resource disclosure for the ITU-R BS.1770-4 4x oversampling
 * True Peak measurement engine.
 */
struct TruePeakCalibrationInfo {
    double sampleRate = 0.0;
    std::size_t channelCount = 0;
    std::size_t oversamplingFactor = 4;
    std::size_t tapsPerPhase = 12;
    std::size_t totalPrototypeTaps = 48;
    std::size_t memoryFootprintBytes = 0;
};

struct TruePeakResult {
    MeasurementStatus status = MeasurementStatus::InvalidConfiguration;
    double maxTruePeakDbtp = -std::numeric_limits<double>::infinity();
    double maxTruePeakLinear = 0.0;
    std::array<double, 2> channelMaxTruePeakDbtp{
        -std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity()};
    std::array<double, 2> channelMaxTruePeakLinear{0.0, 0.0};
    uint64_t totalSamplesProcessed = 0;
    uint64_t nonFiniteSampleCount = 0;
    uint64_t overshootSampleCount = 0;
};

/**
 * Standalone ITU-R BS.1770-4 Annex 2 True Peak (dBTP) measurement engine.
 *
 * Design guarantees:
 *  - Pure C++20 with zero JUCE or OS/platform dependencies; intended for worker-thread use.
 *  - Zero heap allocations and zero locks across prepare(), reset(), resetDiscontinuity(),
 *    processBlock(), and getResult().
 *  - Exact 4x polyphase FIR interpolation using ITU-R BS.1770-4 Annex 2 Table 4
 *    48-tap prototype filter split into 4 branches of 12 taps/phase (exact binary fractions
 *    in IEEE-754 double precision) evaluated alongside |x[n]| so True Peak never falls
 *    below raw digital sample peak.
 *  - Delay lines and accumulators are maintained strictly per channel in IEEE-754 double.
 *  - Supported sample rates: 44100, 48000, 88200, 96000, 176400, 192000 Hz.
 *  - Supported channel layouts: Mono (1) and Stereo (2).
 *  - Deterministic across arbitrary callback segmentation sizes (1 .. 4096+ samples).
 *  - Non-finite input samples (NaN, +Inf, -Inf) are sanitized to 0.0 prior to FIR
 *    convolution and counted in nonFiniteSampleCount without poisoning filter state.
 *  - Internal IEEE-754 non-finite overflow deterministically enters NumericalError.
 */
class TruePeak {
public:
    static constexpr std::array<double, 6> kSupportedSampleRates{
        44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0};
    static constexpr std::size_t kMinChannels = 1;
    static constexpr std::size_t kMaxChannels = 2;
    static constexpr std::size_t kOversamplingFactor = 4;
    static constexpr std::size_t kTapsPerPhase = 12;
    static constexpr std::size_t kTotalPrototypeTaps = kOversamplingFactor * kTapsPerPhase;

    TruePeak() = default;

    /**
     * Configures the engine for the given sample rate and channel count, and resets
     * filter delay lines and session peak state. Returns false and enters
     * InvalidConfiguration on unsupported sample rates or channel counts.
     */
    bool prepare(double sampleRate, std::size_t channelCount) noexcept;

    /**
     * Clears filter delay lines, session true-peak maxima, and sample counters while
     * preserving the prepared sample rate and channel count. Zero heap allocations.
     */
    void reset() noexcept;

    /**
     * Discontinuity boundary reset: zeros per-channel 12-tap polyphase FIR delay lines so
     * samples across playback stops, seeks, loops, bypass transitions, or queue overflows
     * are never interpolated together, while preserving session maximum True Peak history.
     */
    void resetDiscontinuity() noexcept;

    /**
     * Analyzes an immutable block of planar float samples without modifying input buffers
     * or allocating memory.
     */
    void processBlock(const float* const* audioData,
                      std::size_t numSamples,
                      std::size_t channelCount) noexcept;

    /**
     * Analyzes an immutable block of planar IEEE-754 double samples without modifying input
     * buffers or allocating memory.
     */
    void processBlock(const double* const* audioData,
                      std::size_t numSamples,
                      std::size_t channelCount) noexcept;

    [[nodiscard]] MeasurementStatus getMeasurementStatus() const noexcept;
    [[nodiscard]] double getMaxTruePeakDbtp() const noexcept;
    [[nodiscard]] TruePeakResult getResult() const noexcept;
    [[nodiscard]] TruePeakCalibrationInfo getCalibrationInfo() const noexcept;

    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] std::size_t channelCount() const noexcept { return channelCount_; }
    [[nodiscard]] std::size_t memoryFootprintBytes() const noexcept;

    [[nodiscard]] static bool isSupportedSampleRate(double sampleRate) noexcept;
    [[nodiscard]] static bool isSupportedChannelCount(std::size_t channelCount) noexcept;
    [[nodiscard]] static double linearToDbtp(double linearPeak) noexcept;
    [[nodiscard]] static const std::array<std::array<double, kTapsPerPhase>, kOversamplingFactor>&
    polyphaseCoeffs() noexcept;

private:
    template <typename SampleT>
    void processBlockImpl(const SampleT* const* audioData,
                          std::size_t numSamples,
                          std::size_t channelCount) noexcept;

    void clearDelayLines() noexcept;

    bool prepared_ = false;
    bool runtimeConfigError_ = false;
    bool numericalError_ = false;

    double sampleRate_ = 0.0;
    std::size_t channelCount_ = 0;

    // Mirrored 2x12 ring buffer per channel enables contiguous 12-tap SIMD-friendly loads.
    std::array<std::array<double, kTapsPerPhase * 2>, kMaxChannels> delayLines_{};
    std::array<std::size_t, kMaxChannels> writePos_{0, 0};

    std::array<double, kMaxChannels> channelMaxLinear_{0.0, 0.0};
    double overallMaxLinear_ = 0.0;

    uint64_t totalSamplesProcessed_ = 0;
    uint64_t nonFiniteSampleCount_ = 0;
    uint64_t overshootSampleCount_ = 0;
};

} // namespace md::dsp
