#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace md::dsp {

/**
 * Measurement lifecycle and validity state for IntegratedLoudness.
 *
 * Strictly distinguishes:
 *  - InvalidConfiguration : Unprepared or invalid sample rate / channel count / null input.
 *  - NoMeasurementYet     : Valid configuration, < 400 ms contiguous audio accumulated.
 *  - SilenceOrBelowGate   : >= 1 complete 400 ms block observed, 0 blocks survived gates (-inf LUFS).
 *  - Valid                : Valid finite ITU-R BS.1770-4 Integrated Loudness (LUFS) available.
 *  - NumericalError       : Internal non-finite state / extreme energy overflow encountered.
 */
enum class MeasurementStatus : uint8_t {
    InvalidConfiguration = 0,
    NoMeasurementYet,
    SilenceOrBelowGate,
    Valid,
    NumericalError
};

/**
 * Pole stability disclosure for second-order IIR biquad sections.
 */
struct BiquadPoleInfo {
    double radius1 = 0.0;
    double radius2 = 0.0;
    double maxRadius = 0.0;
    double stabilityMargin = 0.0; // 1.0 - maxRadius (> 0.0 indicates strictly inside unit circle)
    bool isStable = false;
};

/**
 * Explicit calibration & resource disclosure for the configured K-weighting filterbank.
 *
 * Exposes the validated frequency range, exact unified histogram domain [-70.0, +130.0] LUFS,
 * 1 milli-LU bin resolution, and preallocated footprint.
 */
struct LoudnessCalibrationInfo {
    double sampleRate = 0.0;
    std::size_t channelCount = 0;
    std::size_t hopSamples = 0;
    std::size_t blockSamples = 0;
    double validatedBandMaxHz = 20000.0;
    bool hasExtendedHighFrequencyRange = false;
    bool highFrequencyExtendedCalibrated = false;
    double max48kCurveDeviationDb50To20k = 0.0;
    std::size_t maxExactBlocks = 0;
    std::size_t memoryFootprintBytes = 0;
    double histogramMinLufs = -70.0;
    double histogramMaxLufs = 130.0;
    double histogramBinWidthLu = 0.001;
    std::size_t histogramTotalBins = 200000;
};

struct IntegratedLoudnessResult {
    MeasurementStatus status = MeasurementStatus::InvalidConfiguration;
    double integratedLufs = -std::numeric_limits<double>::infinity();
    double ungatedLufs = -std::numeric_limits<double>::infinity();
    double relativeThresholdLufs = -std::numeric_limits<double>::infinity();
    uint64_t totalSamplesProcessed = 0;
    uint64_t totalSubBlocks100ms = 0;
    uint64_t totalBlocks400ms = 0;
    uint64_t absGatedBlockCount = 0;
    uint64_t relGatedBlockCount = 0;
    uint64_t nonFiniteSampleCount = 0;
    bool usingHistogramFallback = false;
    bool highFrequencyExtendedCalibrated = false;
};

/**
 * Compact histogram bin tracking energy sum, block count, and empirical minimum/maximum
 * block energies within the bin interval for exact boundary threshold classification.
 */
struct HistogramBin {
    double energySum = 0.0;
    float minEnergy = std::numeric_limits<float>::infinity();
    float maxEnergy = 0.0f;
    uint32_t count = 0;
};

/**
 * Standalone ITU-R BS.1770-4 Integrated Loudness (LUFS-I) DSP analysis engine.
 *
 * Design guarantees:
 *  - Pure C++20 with zero JUCE or OS/platform dependencies; intended for worker-thread use.
 *  - Zero heap allocations and zero locks during processBlock(), reset(), resetDiscontinuity(),
 *    and getIntegratedLoudness() / getResult().
 *  - IEEE-754 double-precision K-weighting filter coefficients and Direct Form II Transposed
 *    biquad state per channel (no shared channel state).
 *  - Supported sample rates: 44100, 48000, 88200, 96000, 176400, 192000 Hz.
 *  - Supported channel layouts: Mono (1, weight G=1.0) and Stereo (2, weights G_L=G_R=1.0).
 *  - Deterministic across arbitrary callback segmentation sizes (1 .. 4096+ samples).
 *  - Bounded preallocated gating storage: exact double block energies up to maxExactBlocks
 *    (default 72,000 blocks = 2 hours), backed by a unified 200,000-bin (1 milli-LU = 0.001 LU,
 *    [-70.0, +130.0] LUFS) histogram with sub-bin min/max energy boundary classification
 *    for continuous streams exceeding maxExactBlocks.
 *  - Non-finite input samples (NaN, +Inf, -Inf) are sanitized to 0.0 prior to filtering so
 *    a bad sample never poisons filter delay state or subsequent blocks.
 *  - Declared numerical domain: [-70.0, +130.0] LUFS. Blocks exceeding +130.0 LUFS or non-finite
 *    energy trigger a deterministic NumericalError status.
 */
class IntegratedLoudness {
public:
    static constexpr std::array<double, 6> kSupportedSampleRates{
        44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0};
    static constexpr std::size_t kMinChannels = 1;
    static constexpr std::size_t kMaxChannels = 2;

    static constexpr double kAbsoluteGateLufs = -70.0;
    static constexpr double kRelativeGateOffsetLu = -10.0;
    static constexpr double kLoudnessOffsetDb = -0.691;

    static constexpr std::size_t kSubBlocksPerGatingBlock = 4; // 4 x 100 ms = 400 ms
    static constexpr std::size_t kDefaultMaxExactBlocks = 72000; // 2 hours @ 10 hops/s

    // Unified high-resolution histogram: [-70.0, +130.0] LUFS @ 0.001 LU (1 milli-LU)
    static constexpr double kHistogramMinLufs = -70.0;
    static constexpr double kHistogramMaxLufs = 130.0;
    static constexpr double kHistogramBinWidthLu = 0.001;
    static constexpr std::size_t kHistogramBins = 200000;

    IntegratedLoudness() = default;

    /**
     * Configures the engine for the given sample rate and channel count, and preallocates
     * all internal storage. Returns false and enters InvalidConfiguration on unsupported
     * sample rates, channel counts, or maxExactBlocks == 0.
     */
    bool prepare(double sampleRate,
                 std::size_t channelCount,
                 std::size_t maxExactBlocks = kDefaultMaxExactBlocks);

    /**
     * Clears filter delay lines, active sliding windows, and all historical gating blocks,
     * preserving the prepared sample rate and channel configuration.
     */
    void reset() noexcept;

    /**
     * Strategy A discontinuity boundary reset: zeros K-weighting delay lines, discards the
     * active partial 100 ms sub-block, and clears the 400 ms sliding sub-block ring while
     * preserving already committed programme-long Integrated Loudness gating history.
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
    [[nodiscard]] double getIntegratedLoudness() const noexcept;
    [[nodiscard]] IntegratedLoudnessResult getResult() const noexcept;
    [[nodiscard]] LoudnessCalibrationInfo getCalibrationInfo() const noexcept;

    [[nodiscard]] double evaluateKWeightMagnitudeDb(double freqHz) const noexcept;
    [[nodiscard]] BiquadPoleInfo getStage1PoleInfo() const noexcept;
    [[nodiscard]] BiquadPoleInfo getStage2PoleInfo() const noexcept;

    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] std::size_t channelCount() const noexcept { return channelCount_; }
    [[nodiscard]] std::size_t hopSamples() const noexcept { return hopSamples_; }
    [[nodiscard]] std::size_t blockSamples() const noexcept { return blockSamples_; }
    [[nodiscard]] std::size_t memoryFootprintBytes() const noexcept;

    [[nodiscard]] static bool isSupportedSampleRate(double sampleRate) noexcept;
    [[nodiscard]] static bool isSupportedChannelCount(std::size_t channelCount) noexcept;
    [[nodiscard]] static double energyToLufs(double weightedEnergySum) noexcept;
    [[nodiscard]] static double lufsToEnergy(double lufs) noexcept;

private:
    struct BiquadCoeffs {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
    };

    struct BiquadState {
        double z1 = 0.0;
        double z2 = 0.0;

        double process(double x, const BiquadCoeffs& c) noexcept {
            const double y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            return y;
        }

        void reset() noexcept {
            z1 = 0.0;
            z2 = 0.0;
        }
    };

    template <typename SampleT>
    void processBlockImpl(const SampleT* const* audioData,
                          std::size_t numSamples,
                          std::size_t channelCount) noexcept;

    void configureKWeighting(double sampleRate) noexcept;
    void clearFilterAndWindowState() noexcept;
    void commitCompletedSubBlock() noexcept;
    void recordAbsoluteGatedBlock(double weightedBlockEnergy) noexcept;

    bool prepared_ = false;
    bool runtimeConfigError_ = false;
    bool numericalError_ = false;

    double sampleRate_ = 0.0;
    std::size_t channelCount_ = 0;
    std::size_t hopSamples_ = 0;
    std::size_t blockSamples_ = 0;
    double max48kCurveDeviationDb50To20k_ = 0.0;

    // K-weighting biquad stages (Stage 1: +4 dB High-Shelf, Stage 2: RLB High-Pass)
    BiquadCoeffs stage1Coeffs_{};
    BiquadCoeffs stage2Coeffs_{};
    std::array<BiquadState, kMaxChannels> stage1State_{};
    std::array<BiquadState, kMaxChannels> stage2State_{};

    // Active 100 ms sub-block accumulators and 400 ms sliding ring
    std::array<double, kMaxChannels> partialSumSq_{0.0, 0.0};
    std::size_t partialSampleCount_ = 0;
    std::array<std::array<double, kMaxChannels>, kSubBlocksPerGatingBlock> subBlockMeanSq_{};
    std::size_t subBlockWritePos_ = 0;
    std::size_t contiguousSubBlocks_ = 0;

    // Programme-long gating accumulators & bounded preallocated storage
    uint64_t totalSamplesProcessed_ = 0;
    uint64_t totalSubBlocks100ms_ = 0;
    uint64_t totalBlocks400ms_ = 0;
    uint64_t absGatedBlockCount_ = 0;
    uint64_t nonFiniteSampleCount_ = 0;
    double absGatedEnergySum_ = 0.0;
    bool usingHistogramFallback_ = false;

    std::size_t maxExactBlocks_ = kDefaultMaxExactBlocks;
    std::vector<double> exactBlocks_;

    // Unified high-resolution histogram: 200,000 bins covering [-70.0, +130.0] LUFS @ 0.001 LU
    std::vector<HistogramBin> bins_;
    std::size_t minOccupiedBin_ = kHistogramBins;
    std::size_t maxOccupiedBin_ = 0;
};

} // namespace md::dsp
