#pragma once

#include "md/Protocol.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace md {

enum class SpectralState : uint8_t {
    Unavailable = 0, // No FFT frame has completed yet since prepare()/reset()
    Fresh,           // A new non-silent FFT completed during this computeResult() window
    Retained,        // No new FFT completed in this window; carrying last valid spectrum
    Silent           // Signal in this window is silent
};

struct AnalysisResult {
    std::array<float, 2> rmsDb{-120.0f, -120.0f};
    std::array<float, 2> peakDb{-120.0f, -120.0f};
    std::array<float, protocol::kNumBasicBands> bandEnergyDb{
        -120.0f, -120.0f, -120.0f, -120.0f, -120.0f, -120.0f, -120.0f, -120.0f};
    bool isSilent = true;
    bool hasNewSpectrum = false;
    bool hasValidSpectrum = false;
    SpectralState spectralState = SpectralState::Unavailable;
    uint64_t nonFiniteSampleCount = 0;
};

/**
 * Worker-thread basic DSP analyzer (Phase 0).
 * Computes independent per-channel RMS and sample peak, plus stereo-safe 8-band
 * FFT energy (averaging per-channel FFT power spectra for stereo input so
 * opposite-polarity signals never cancel), with zero heap allocations during
 * pushSamples() and computeResult().
 *
 * Invalid-sample policy:
 *  - Individual NaN, +Inf, or -Inf input samples are sanitized to 0.0f before
 *    accumulating RMS, peak, or FFT buffers so a single invalid sample never
 *    contaminates the block or subsequent frames (while increment-counting
 *    nonFiniteSampleCount).
 *  - Denormals and -0.0f are finite and handled cleanly without producing NaN/Inf.
 */
class BasicAnalyzer {
public:
    static constexpr std::size_t kMinFftSize = 64;
    static constexpr std::size_t kDefaultFftSize = 2048;
    static constexpr std::size_t kMaxFftSize = 16384;
    static constexpr float kMinDb = -120.0f;
    static constexpr float kSilenceThresholdDb = -70.0f;

    void prepare(double sampleRate, std::size_t numChannels, std::size_t fftSize = kDefaultFftSize);
    void reset() noexcept;

    void pushSamples(const float* const* channels, std::size_t numChannels, std::size_t numSamples) noexcept;
    void computeResult(AnalysisResult& out) noexcept;

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] std::size_t fftSize() const noexcept { return fftSize_; }
    [[nodiscard]] std::size_t numChannels() const noexcept { return numChannels_; }

private:
    void runFftAndUpdateBands() noexcept;
    void accumulateChannelBandPower(std::size_t chIndex,
                                    std::array<double, protocol::kNumBasicBands>& outBandPower,
                                    double norm) noexcept;
    static float sanitizeSample(float s, uint64_t& nonFiniteCounter) noexcept;
    static float linearPowerToDb(double power) noexcept;
    static float linearAmplitudeToDb(float amp) noexcept;

    double sampleRate_ = 48000.0;
    std::size_t numChannels_ = 2;
    std::size_t fftSize_ = kDefaultFftSize;

    // Metering accumulators (reset each computeResult window)
    std::array<double, 2> sumSquares_{0.0, 0.0};
    std::array<float, 2> maxAbs_{0.0f, 0.0f};
    std::size_t meterSampleCount_ = 0;
    uint64_t nonFiniteSampleCount_ = 0;

    // Preallocated planar FFT buffers (no allocations after prepare)
    std::array<std::vector<float>, 2> channelFrameBuffers_{};
    std::vector<float> hannWindow_;
    std::vector<std::complex<float>> fftWork_;
    std::vector<std::size_t> binToBand_;
    double windowPowerSum_ = 1.0;
    std::size_t fftFillPos_ = 0;
    bool frameHadCh1_ = false;
    bool spectrumUpdated_ = false;
    bool hasCompletedSpectrum_ = false;
    std::array<float, protocol::kNumBasicBands> lastBandEnergyDb_{
        kMinDb, kMinDb, kMinDb, kMinDb, kMinDb, kMinDb, kMinDb, kMinDb};
};

} // namespace md
