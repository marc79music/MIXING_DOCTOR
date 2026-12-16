#include "dsp/TruePeak.hpp"

#include <algorithm>
#include <cmath>

namespace md::dsp {

namespace {

// Exact ITU-R BS.1770-4 Annex 2 Table 4 48-tap 4-phase polyphase FIR coefficients
// (binary rationals multiples of 2^-13, unity scaled).
constexpr std::array<std::array<double, TruePeak::kTapsPerPhase>, TruePeak::kOversamplingFactor>
    kBs1770PolyphaseCoeffs{{
        {0.001708984375,
         0.010986328125,
         -0.0196533203125,
         0.033203125,
         -0.0594482421875,
         0.1373291015625,
         0.97216796875,
         -0.102294921875,
         0.047607421875,
         -0.026611328125,
         0.014892578125,
         -0.00830078125},
        {-0.0291748046875,
         0.029296875,
         -0.0517578125,
         0.089111328125,
         -0.16650390625,
         0.465087890625,
         0.77978515625,
         -0.2003173828125,
         0.1015625,
         -0.0582275390625,
         0.0330810546875,
         -0.0189208984375},
        {-0.0189208984375,
         0.0330810546875,
         -0.0582275390625,
         0.1015625,
         -0.2003173828125,
         0.77978515625,
         0.465087890625,
         -0.16650390625,
         0.089111328125,
         -0.0517578125,
         0.029296875,
         -0.0291748046875},
        {-0.00830078125,
         0.014892578125,
         -0.026611328125,
         0.047607421875,
         -0.102294921875,
         0.97216796875,
         0.1373291015625,
         -0.0594482421875,
         0.033203125,
         -0.0196533203125,
         0.010986328125,
         0.001708984375},
    }};

} // namespace

bool TruePeak::isSupportedSampleRate(double sampleRate) noexcept {
    if (!std::isfinite(sampleRate) || sampleRate <= 0.0) {
        return false;
    }
    for (const double sr : kSupportedSampleRates) {
        if (std::abs(sampleRate - sr) <= 1e-6) {
            return true;
        }
    }
    return false;
}

bool TruePeak::isSupportedChannelCount(std::size_t channelCount) noexcept {
    return channelCount >= kMinChannels && channelCount <= kMaxChannels;
}

double TruePeak::linearToDbtp(double linearPeak) noexcept {
    if (!std::isfinite(linearPeak) || linearPeak <= 0.0) {
        return -std::numeric_limits<double>::infinity();
    }
    return 20.0 * std::log10(linearPeak);
}

const std::array<std::array<double, TruePeak::kTapsPerPhase>, TruePeak::kOversamplingFactor>&
TruePeak::polyphaseCoeffs() noexcept {
    return kBs1770PolyphaseCoeffs;
}

bool TruePeak::prepare(double sampleRate, std::size_t channelCount) noexcept {
    prepared_ = false;
    runtimeConfigError_ = false;
    numericalError_ = false;
    sampleRate_ = 0.0;
    channelCount_ = 0;

    if (!isSupportedSampleRate(sampleRate) || !isSupportedChannelCount(channelCount)) {
        reset();
        return false;
    }

    sampleRate_ = sampleRate;
    channelCount_ = channelCount;
    prepared_ = true;
    reset();
    return true;
}

void TruePeak::clearDelayLines() noexcept {
    for (auto& chDelay : delayLines_) {
        chDelay.fill(0.0);
    }
    writePos_.fill(0u);
}

void TruePeak::reset() noexcept {
    runtimeConfigError_ = false;
    numericalError_ = false;
    clearDelayLines();
    channelMaxLinear_.fill(0.0);
    overallMaxLinear_ = 0.0;
    totalSamplesProcessed_ = 0;
    nonFiniteSampleCount_ = 0;
    overshootSampleCount_ = 0;
}

void TruePeak::resetDiscontinuity() noexcept {
    clearDelayLines();
}

template <typename SampleT>
void TruePeak::processBlockImpl(const SampleT* const* audioData,
                                std::size_t numSamples,
                                std::size_t channelCount) noexcept {
    if (!prepared_ || runtimeConfigError_ || numericalError_) {
        return;
    }
    if (channelCount != channelCount_) {
        runtimeConfigError_ = true;
        return;
    }
    if (numSamples == 0) {
        return;
    }
    if (audioData == nullptr) {
        runtimeConfigError_ = true;
        return;
    }
    for (std::size_t ch = 0; ch < channelCount_; ++ch) {
        if (audioData[ch] == nullptr) {
            runtimeConfigError_ = true;
            return;
        }
    }

    const auto& c0 = kBs1770PolyphaseCoeffs[0];
    const auto& c1 = kBs1770PolyphaseCoeffs[1];
    const auto& c2 = kBs1770PolyphaseCoeffs[2];
    const auto& c3 = kBs1770PolyphaseCoeffs[3];

    for (std::size_t n = 0; n < numSamples; ++n) {
        bool frameOvershoot = false;

        for (std::size_t ch = 0; ch < channelCount_; ++ch) {
            const SampleT rawSample = audioData[ch][n];
            double x = static_cast<double>(rawSample);
            if (!std::isfinite(x)) {
                ++nonFiniteSampleCount_;
                x = 0.0;
            }

            std::size_t pos = writePos_[ch];
            pos = (pos == 0u) ? (kTapsPerPhase - 1u) : (pos - 1u);
            writePos_[ch] = pos;

            auto& delay = delayLines_[ch];
            delay[pos] = x;
            delay[pos + kTapsPerPhase] = x;

            const double* w = &delay[pos];

            double y0 = 0.0;
            double y1 = 0.0;
            double y2 = 0.0;
            double y3 = 0.0;
            for (std::size_t m = 0; m < kTapsPerPhase; ++m) {
                const double xm = w[m];
                y0 += c0[m] * xm;
                y1 += c1[m] * xm;
                y2 += c2[m] * xm;
                y3 += c3[m] * xm;
            }

            if (!std::isfinite(y0) || !std::isfinite(y1) ||
                !std::isfinite(y2) || !std::isfinite(y3)) {
                numericalError_ = true;
                clearDelayLines();
                return;
            }

            const double sampleMax = std::max(
                std::abs(x),
                std::max(std::max(std::abs(y0), std::abs(y1)),
                         std::max(std::abs(y2), std::abs(y3))));

            if (sampleMax > channelMaxLinear_[ch]) {
                channelMaxLinear_[ch] = sampleMax;
            }
            if (sampleMax > overallMaxLinear_) {
                overallMaxLinear_ = sampleMax;
            }
            if (sampleMax > 1.0) {
                frameOvershoot = true;
            }
        }

        if (frameOvershoot) {
            ++overshootSampleCount_;
        }
        ++totalSamplesProcessed_;
    }
}

void TruePeak::processBlock(const float* const* audioData,
                            std::size_t numSamples,
                            std::size_t channelCount) noexcept {
    processBlockImpl<float>(audioData, numSamples, channelCount);
}

void TruePeak::processBlock(const double* const* audioData,
                            std::size_t numSamples,
                            std::size_t channelCount) noexcept {
    processBlockImpl<double>(audioData, numSamples, channelCount);
}

MeasurementStatus TruePeak::getMeasurementStatus() const noexcept {
    if (!prepared_ || runtimeConfigError_) {
        return MeasurementStatus::InvalidConfiguration;
    }
    if (numericalError_) {
        return MeasurementStatus::NumericalError;
    }
    if (totalSamplesProcessed_ == 0u) {
        return MeasurementStatus::NoMeasurementYet;
    }
    if (!std::isfinite(overallMaxLinear_)) {
        return MeasurementStatus::NumericalError;
    }
    if (overallMaxLinear_ <= 0.0) {
        return MeasurementStatus::SilenceOrBelowGate;
    }
    return MeasurementStatus::Valid;
}

double TruePeak::getMaxTruePeakDbtp() const noexcept {
    const MeasurementStatus st = getMeasurementStatus();
    if (st != MeasurementStatus::Valid) {
        return -std::numeric_limits<double>::infinity();
    }
    return linearToDbtp(overallMaxLinear_);
}

TruePeakResult TruePeak::getResult() const noexcept {
    TruePeakResult res{};
    res.totalSamplesProcessed = totalSamplesProcessed_;
    res.nonFiniteSampleCount = nonFiniteSampleCount_;
    res.overshootSampleCount = overshootSampleCount_;
    res.status = getMeasurementStatus();

    if (res.status == MeasurementStatus::InvalidConfiguration ||
        res.status == MeasurementStatus::NumericalError) {
        return res;
    }

    res.maxTruePeakLinear = overallMaxLinear_;
    res.maxTruePeakDbtp = linearToDbtp(overallMaxLinear_);
    for (std::size_t ch = 0; ch < channelCount_; ++ch) {
        res.channelMaxTruePeakLinear[ch] = channelMaxLinear_[ch];
        res.channelMaxTruePeakDbtp[ch] = linearToDbtp(channelMaxLinear_[ch]);
    }
    return res;
}

TruePeakCalibrationInfo TruePeak::getCalibrationInfo() const noexcept {
    TruePeakCalibrationInfo info{};
    info.sampleRate = sampleRate_;
    info.channelCount = channelCount_;
    info.oversamplingFactor = kOversamplingFactor;
    info.tapsPerPhase = kTapsPerPhase;
    info.totalPrototypeTaps = kTotalPrototypeTaps;
    info.memoryFootprintBytes = memoryFootprintBytes();
    return info;
}

std::size_t TruePeak::memoryFootprintBytes() const noexcept {
    return sizeof(*this);
}

} // namespace md::dsp
