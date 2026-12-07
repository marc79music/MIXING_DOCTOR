#include "md/BasicAnalyzer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace md {

namespace {

constexpr std::array<std::pair<float, float>, protocol::kNumBasicBands> kBandEdgesHz = {{
    {20.0f, 60.0f},
    {60.0f, 125.0f},
    {125.0f, 250.0f},
    {250.0f, 500.0f},
    {500.0f, 1000.0f},
    {1000.0f, 2000.0f},
    {2000.0f, 4000.0f},
    {4000.0f, 20000.0f},
}};

std::size_t clampedPowerOfTwo(std::size_t requested, std::size_t minVal, std::size_t maxVal) noexcept {
    const std::size_t clamped = std::clamp(requested, minVal, maxVal);
    std::size_t p = minVal;
    while (p < clamped && p < maxVal) {
        p <<= 1;
    }
    return p;
}

void radix2FftInPlace(std::vector<std::complex<float>>& a) noexcept {
    const std::size_t n = a.size();
    if (n <= 1) return;

    // Bit-reversal permutation
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }

    // Iterative Cooley-Tukey butterfly
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double angle = -2.0 * std::numbers::pi / static_cast<double>(len);
        const std::complex<float> wLen(static_cast<float>(std::cos(angle)),
                                       static_cast<float>(std::sin(angle)));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            const std::size_t half = len >> 1;
            for (std::size_t j = 0; j < half; ++j) {
                const std::complex<float> u = a[i + j];
                const std::complex<float> v = a[i + j + half] * w;
                a[i + j] = u + v;
                a[i + j + half] = u - v;
                w *= wLen;
            }
        }
    }
}

} // namespace

void BasicAnalyzer::prepare(double sampleRate, std::size_t numChannels, std::size_t fftSize) {
    sampleRate_ = (std::isfinite(sampleRate) && sampleRate > 0.0) ? sampleRate : 48000.0;
    numChannels_ = std::clamp<std::size_t>(numChannels, 1, 2);
    fftSize_ = clampedPowerOfTwo(fftSize, kMinFftSize, kMaxFftSize);

    channelFrameBuffers_[0].assign(fftSize_, 0.0f);
    if (numChannels_ > 1) {
        channelFrameBuffers_[1].assign(fftSize_, 0.0f);
    } else {
        channelFrameBuffers_[1].clear();
    }

    hannWindow_.resize(fftSize_);
    fftWork_.resize(fftSize_);
    binToBand_.assign(fftSize_ / 2 + 1, protocol::kNumBasicBands);

    windowPowerSum_ = 0.0;
    for (std::size_t n = 0; n < fftSize_; ++n) {
        const float w = 0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(n) /
                                                static_cast<float>(fftSize_)));
        hannWindow_[n] = w;
        windowPowerSum_ += static_cast<double>(w) * static_cast<double>(w);
    }

    const double binHz = sampleRate_ / static_cast<double>(fftSize_);
    for (std::size_t k = 1; k < fftSize_ / 2; ++k) {
        const float freq = static_cast<float>(static_cast<double>(k) * binHz);
        for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
            if (freq >= kBandEdgesHz[b].first && freq < kBandEdgesHz[b].second) {
                binToBand_[k] = b;
                break;
            }
        }
    }

    reset();
}

void BasicAnalyzer::reset() noexcept {
    sumSquares_ = {0.0, 0.0};
    maxAbs_ = {0.0f, 0.0f};
    meterSampleCount_ = 0;
    nonFiniteSampleCount_ = 0;
    fftFillPos_ = 0;
    frameHadCh1_ = false;
    spectrumUpdated_ = false;
    hasCompletedSpectrum_ = false;
    lastBandEnergyDb_.fill(kMinDb);

    std::fill(channelFrameBuffers_[0].begin(), channelFrameBuffers_[0].end(), 0.0f);
    std::fill(channelFrameBuffers_[1].begin(), channelFrameBuffers_[1].end(), 0.0f);
    std::fill(fftWork_.begin(), fftWork_.end(), std::complex<float>(0.0f, 0.0f));
}

float BasicAnalyzer::sanitizeSample(float s, uint64_t& nonFiniteCounter) noexcept {
    if (!std::isfinite(s)) {
        ++nonFiniteCounter;
        return 0.0f;
    }
    return s;
}

void BasicAnalyzer::pushSamples(const float* const* channels,
                                std::size_t numChannels,
                                std::size_t numSamples) noexcept {
    if (channels == nullptr || numChannels == 0 || numSamples == 0 || fftSize_ == 0) {
        return;
    }

    const std::size_t chCount = std::min(numChannels, numChannels_);
    const float* ch0 = channels[0];
    const float* ch1 = (chCount > 1) ? channels[1] : nullptr;

    for (std::size_t i = 0; i < numSamples; ++i) {
        const float s0 = (ch0 != nullptr) ? sanitizeSample(ch0[i], nonFiniteSampleCount_) : 0.0f;
        const float abs0 = std::abs(s0);
        sumSquares_[0] += static_cast<double>(s0) * static_cast<double>(s0);
        maxAbs_[0] = std::max(maxAbs_[0], abs0);
        channelFrameBuffers_[0][fftFillPos_] = s0;

        if (chCount > 1) {
            const float s1 = (ch1 != nullptr) ? sanitizeSample(ch1[i], nonFiniteSampleCount_) : 0.0f;
            const float abs1 = std::abs(s1);
            sumSquares_[1] += static_cast<double>(s1) * static_cast<double>(s1);
            maxAbs_[1] = std::max(maxAbs_[1], abs1);
            if (numChannels_ > 1) {
                channelFrameBuffers_[1][fftFillPos_] = s1;
            }
            frameHadCh1_ = true;
        } else {
            // Mono block: mirror mono energy into metering channel 1 while keeping ch1 FFT buffer clean
            sumSquares_[1] += static_cast<double>(s0) * static_cast<double>(s0);
            maxAbs_[1] = std::max(maxAbs_[1], abs0);
            if (numChannels_ > 1) {
                channelFrameBuffers_[1][fftFillPos_] = 0.0f;
            }
        }

        ++fftFillPos_;
        if (fftFillPos_ == fftSize_) {
            runFftAndUpdateBands();
            fftFillPos_ = 0;
            // Reset per-frame stereo flag strictly for the NEXT FFT frame
            frameHadCh1_ = false;
        }
    }

    meterSampleCount_ += numSamples;
}

void BasicAnalyzer::computeResult(AnalysisResult& out) noexcept {
    if (meterSampleCount_ > 0) {
        const double invN = 1.0 / static_cast<double>(meterSampleCount_);
        out.rmsDb[0] = linearPowerToDb(sumSquares_[0] * invN);
        out.rmsDb[1] = linearPowerToDb(sumSquares_[1] * invN);
        out.peakDb[0] = linearAmplitudeToDb(maxAbs_[0]);
        out.peakDb[1] = linearAmplitudeToDb(maxAbs_[1]);
    } else {
        out.rmsDb = {kMinDb, kMinDb};
        out.peakDb = {kMinDb, kMinDb};
    }

    const float maxPeak = std::max(out.peakDb[0], out.peakDb[1]);
    out.isSilent = (maxPeak < kSilenceThresholdDb);
    out.hasNewSpectrum = spectrumUpdated_;
    out.hasValidSpectrum = hasCompletedSpectrum_;
    out.nonFiniteSampleCount = nonFiniteSampleCount_;

    if (!hasCompletedSpectrum_) {
        out.bandEnergyDb.fill(kMinDb);
        out.spectralState = SpectralState::Unavailable;
    } else {
        out.bandEnergyDb = lastBandEnergyDb_;
        if (out.isSilent) {
            out.spectralState = SpectralState::Silent;
        } else if (spectrumUpdated_) {
            out.spectralState = SpectralState::Fresh;
        } else {
            out.spectralState = SpectralState::Retained;
        }
    }

    // Reset per-frame metering accumulators while keeping lastBandEnergyDb_ until next FFT completes
    sumSquares_ = {0.0, 0.0};
    maxAbs_ = {0.0f, 0.0f};
    meterSampleCount_ = 0;
    nonFiniteSampleCount_ = 0;
    spectrumUpdated_ = false;
}

void BasicAnalyzer::accumulateChannelBandPower(std::size_t chIndex,
                                               std::array<double, protocol::kNumBasicBands>& outBandPower,
                                               double norm) noexcept {
    const auto& buf = channelFrameBuffers_[chIndex];
    for (std::size_t n = 0; n < fftSize_; ++n) {
        fftWork_[n] = std::complex<float>(buf[n] * hannWindow_[n], 0.0f);
    }

    radix2FftInPlace(fftWork_);

    for (std::size_t k = 1; k < fftSize_ / 2; ++k) {
        const std::size_t band = binToBand_[k];
        if (band < protocol::kNumBasicBands) {
            const double re = static_cast<double>(fftWork_[k].real());
            const double im = static_cast<double>(fftWork_[k].imag());
            // One-sided spectrum doubles positive-frequency bins
            outBandPower[band] += 2.0 * (re * re + im * im) * norm;
        }
    }
}

void BasicAnalyzer::runFftAndUpdateBands() noexcept {
    std::array<double, protocol::kNumBasicBands> bandPowerCh0{};
    const double norm = 1.0 / (static_cast<double>(fftSize_) * windowPowerSum_);

    accumulateChannelBandPower(0, bandPowerCh0, norm);

    if (numChannels_ > 1 && frameHadCh1_) {
        std::array<double, protocol::kNumBasicBands> bandPowerCh1{};
        accumulateChannelBandPower(1, bandPowerCh1, norm);
        for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
            const double avgPower = 0.5 * (bandPowerCh0[b] + bandPowerCh1[b]);
            lastBandEnergyDb_[b] = linearPowerToDb(avgPower);
        }
    } else {
        for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
            lastBandEnergyDb_[b] = linearPowerToDb(bandPowerCh0[b]);
        }
    }

    hasCompletedSpectrum_ = true;
    spectrumUpdated_ = true;
}

float BasicAnalyzer::linearPowerToDb(double power) noexcept {
    if (!std::isfinite(power) || power <= 1e-12) {
        return kMinDb;
    }
    const float db = static_cast<float>(10.0 * std::log10(power));
    return std::isfinite(db) ? std::max(db, kMinDb) : kMinDb;
}

float BasicAnalyzer::linearAmplitudeToDb(float amp) noexcept {
    if (!std::isfinite(amp) || amp <= 1e-6f) {
        return kMinDb;
    }
    const float db = 20.0f * std::log10(amp);
    return std::isfinite(db) ? std::max(db, kMinDb) : kMinDb;
}

} // namespace md
