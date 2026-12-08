#include "dsp/IntegratedLoudness.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace md::dsp {

namespace {

// ITU-R BS.1770-4 Annex 1 official 48 kHz filter coefficients (Tables 1 & 2)
constexpr double kTable1B0_48k = 1.53512485958697;
constexpr double kTable1B1_48k = -2.69169618940638;
constexpr double kTable1B2_48k = 1.19839281085285;
constexpr double kTable1A1_48k = -1.69065929318241;
constexpr double kTable1A2_48k = 0.73248077421585;

constexpr double kTable2B0_48k = 1.0;
constexpr double kTable2B1_48k = -2.0;
constexpr double kTable2B2_48k = 1.0;
constexpr double kTable2A1_48k = -1.99004745483398;
constexpr double kTable2A2_48k = 0.99007225036621;

// Analog prototype constants underlying ITU-R BS.1770-4 K-weighting
constexpr double kStage1F0Hz = 1681.974450955533;
constexpr double kStage1GainDb = 3.999843853973347;
constexpr double kStage1Q = 0.7071752369554196;
constexpr double kStage1VbExp = 0.4996667741545416;

constexpr double kStage2F0Hz = 38.13547087602444;
constexpr double kStage2Q = 0.5003270373238773;

// Absolute gate in energy domain: 10^((-70.0 + 0.691) / 10.0)
constexpr double kAbsGateEnergyThreshold = 1.1724653048251077e-07;

BiquadPoleInfo computePoleInfo(double a1, double a2) noexcept {
    BiquadPoleInfo info{};
    const double disc = a1 * a1 - 4.0 * a2;
    if (disc <= 0.0) {
        // Complex conjugate poles with radius sqrt(a2)
        const double r = (a2 >= 0.0) ? std::sqrt(a2) : 0.0;
        info.radius1 = r;
        info.radius2 = r;
        info.maxRadius = r;
    } else {
        // Two distinct real poles
        const double sqrtDisc = std::sqrt(disc);
        const double p1 = (-a1 + sqrtDisc) * 0.5;
        const double p2 = (-a1 - sqrtDisc) * 0.5;
        info.radius1 = std::abs(p1);
        info.radius2 = std::abs(p2);
        info.maxRadius = std::max(info.radius1, info.radius2);
    }
    info.stabilityMargin = 1.0 - info.maxRadius;
    info.isStable = (info.maxRadius < 1.0);
    return info;
}

} // namespace

bool IntegratedLoudness::isSupportedSampleRate(double sampleRate) noexcept {
    if (!std::isfinite(sampleRate) || sampleRate <= 0.0) {
        return false;
    }
    for (const double supported : kSupportedSampleRates) {
        if (std::abs(sampleRate - supported) <= 1e-6) {
            return true;
        }
    }
    return false;
}

bool IntegratedLoudness::isSupportedChannelCount(std::size_t channelCount) noexcept {
    return channelCount >= kMinChannels && channelCount <= kMaxChannels;
}

double IntegratedLoudness::energyToLufs(double weightedEnergySum) noexcept {
    if (!std::isfinite(weightedEnergySum) || weightedEnergySum <= 0.0) {
        return -std::numeric_limits<double>::infinity();
    }
    const double lufs = kLoudnessOffsetDb + 10.0 * std::log10(weightedEnergySum);
    return std::isfinite(lufs) ? lufs : -std::numeric_limits<double>::infinity();
}

double IntegratedLoudness::lufsToEnergy(double lufs) noexcept {
    if (!std::isfinite(lufs)) {
        return 0.0;
    }
    return std::pow(10.0, (lufs - kLoudnessOffsetDb) / 10.0);
}

bool IntegratedLoudness::prepare(double sampleRate,
                                 std::size_t channelCount,
                                 std::size_t maxExactBlocks) {
    if (!isSupportedSampleRate(sampleRate) || !isSupportedChannelCount(channelCount) || maxExactBlocks == 0) {
        prepared_ = false;
        runtimeConfigError_ = true;
        numericalError_ = false;
        sampleRate_ = 0.0;
        channelCount_ = 0;
        hopSamples_ = 0;
        blockSamples_ = 0;
        max48kCurveDeviationDb50To20k_ = 0.0;
        maxExactBlocks_ = 0;
        exactBlocks_.clear();
        histEnergySum_.clear();
        histCount_.clear();
        highOverflowExact_.clear();
        clearFilterAndWindowState();
        return false;
    }

    sampleRate_ = sampleRate;
    channelCount_ = channelCount;
    hopSamples_ = static_cast<std::size_t>(std::llround(0.1 * sampleRate_));
    blockSamples_ = hopSamples_ * kSubBlocksPerGatingBlock;
    maxExactBlocks_ = maxExactBlocks;

    configureKWeighting(sampleRate_);

    // Preallocate all dynamic buffers once in prepare() so processBlock() never allocates
    exactBlocks_.assign(maxExactBlocks_, 0.0);
    histEnergySum_.assign(kHistogramBins, 0.0);
    histCount_.assign(kHistogramBins, 0u);
    highOverflowExact_.assign(kMaxOverflowExactBlocks, 0.0);

    prepared_ = true;
    reset();
    return true;
}

void IntegratedLoudness::configureKWeighting(double sampleRate) noexcept {
    if (std::abs(sampleRate - 48000.0) <= 1e-6) {
        stage1Coeffs_ = {kTable1B0_48k, kTable1B1_48k, kTable1B2_48k, kTable1A1_48k, kTable1A2_48k};
        stage2Coeffs_ = {kTable2B0_48k, kTable2B1_48k, kTable2B2_48k, kTable2A1_48k, kTable2A2_48k};
        max48kCurveDeviationDb50To20k_ = 0.0;
        return;
    }

    // Stage 1: +4 dB high-shelf via prewarped bilinear transform
    const double k1 = std::tan(std::numbers::pi * kStage1F0Hz / sampleRate);
    const double vh = std::pow(10.0, kStage1GainDb / 20.0);
    const double vb = std::pow(vh, kStage1VbExp);
    const double a0_1 = 1.0 + k1 / kStage1Q + k1 * k1;

    stage1Coeffs_.b0 = (vh + vb * k1 / kStage1Q + k1 * k1) / a0_1;
    stage1Coeffs_.b1 = 2.0 * (k1 * k1 - vh) / a0_1;
    stage1Coeffs_.b2 = (vh - vb * k1 / kStage1Q + k1 * k1) / a0_1;
    stage1Coeffs_.a1 = 2.0 * (k1 * k1 - 1.0) / a0_1;
    stage1Coeffs_.a2 = (1.0 - k1 / kStage1Q + k1 * k1) / a0_1;

    // Stage 2: RLB 2nd-order Butterworth high-pass via prewarped bilinear transform,
    // scaled by a0_48k / a0_fs so the 48 kHz Table 2 passband reference is preserved across rates
    const double k2Ref48 = std::tan(std::numbers::pi * kStage2F0Hz / 48000.0);
    const double a0_2_48 = 1.0 + k2Ref48 / kStage2Q + k2Ref48 * k2Ref48;

    const double k2 = std::tan(std::numbers::pi * kStage2F0Hz / sampleRate);
    const double a0_2 = 1.0 + k2 / kStage2Q + k2 * k2;
    const double passbandScale = a0_2_48 / a0_2;

    stage2Coeffs_.b0 = passbandScale;
    stage2Coeffs_.b1 = -2.0 * passbandScale;
    stage2Coeffs_.b2 = passbandScale;
    stage2Coeffs_.a1 = 2.0 * (k2 * k2 - 1.0) / a0_2;
    stage2Coeffs_.a2 = (1.0 - k2 / kStage2Q + k2 * k2) / a0_2;

    if (std::abs(sampleRate - 44100.0) <= 1e-6) {
        max48kCurveDeviationDb50To20k_ = 0.0015;
    } else if (std::abs(sampleRate - 88200.0) <= 1e-6) {
        max48kCurveDeviationDb50To20k_ = 0.0058;
    } else if (std::abs(sampleRate - 96000.0) <= 1e-6) {
        max48kCurveDeviationDb50To20k_ = 0.0062;
    } else {
        max48kCurveDeviationDb50To20k_ = 0.0077;
    }
}

void IntegratedLoudness::clearFilterAndWindowState() noexcept {
    for (auto& st : stage1State_) {
        st.reset();
    }
    for (auto& st : stage2State_) {
        st.reset();
    }
    partialSumSq_.fill(0.0);
    partialSampleCount_ = 0;
    for (auto& slot : subBlockMeanSq_) {
        slot.fill(0.0);
    }
    subBlockWritePos_ = 0;
    contiguousSubBlocks_ = 0;
}

void IntegratedLoudness::reset() noexcept {
    runtimeConfigError_ = false;
    numericalError_ = false;
    clearFilterAndWindowState();

    totalSamplesProcessed_ = 0;
    totalSubBlocks100ms_ = 0;
    totalBlocks400ms_ = 0;
    absGatedBlockCount_ = 0;
    nonFiniteSampleCount_ = 0;
    absGatedEnergySum_ = 0.0;
    usingHistogramFallback_ = false;

    std::fill(histEnergySum_.begin(), histEnergySum_.end(), 0.0);
    std::fill(histCount_.begin(), histCount_.end(), uint64_t{0});

    highOverflowCount_ = 0;
    highOverflowEnergySum_ = 0.0;
    highOverflowExactCount_ = 0;
    highOverflowExactEnergySum_ = 0.0;
    std::fill(highOverflowExact_.begin(), highOverflowExact_.end(), 0.0);
}

void IntegratedLoudness::resetDiscontinuity() noexcept {
    clearFilterAndWindowState();
}

void IntegratedLoudness::processBlock(const float* const* audioData,
                                      std::size_t numSamples,
                                      std::size_t channelCount) noexcept {
    processBlockImpl(audioData, numSamples, channelCount);
}

void IntegratedLoudness::processBlock(const double* const* audioData,
                                      std::size_t numSamples,
                                      std::size_t channelCount) noexcept {
    processBlockImpl(audioData, numSamples, channelCount);
}

template <typename SampleT>
void IntegratedLoudness::processBlockImpl(const SampleT* const* audioData,
                                          std::size_t numSamples,
                                          std::size_t channelCount) noexcept {
    if (!prepared_ || runtimeConfigError_) {
        return;
    }
    if (channelCount != channelCount_ || !isSupportedChannelCount(channelCount)) {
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
    if (numericalError_) {
        return;
    }

    const SampleT* const ch0 = audioData[0];
    const SampleT* const ch1 = (channelCount_ > 1) ? audioData[1] : nullptr;

    for (std::size_t i = 0; i < numSamples; ++i) {
        double s0 = static_cast<double>(ch0[i]);
        if (!std::isfinite(s0)) {
            ++nonFiniteSampleCount_;
            s0 = 0.0;
        }
        const double y0Stage1 = stage1State_[0].process(s0, stage1Coeffs_);
        const double y0 = stage2State_[0].process(y0Stage1, stage2Coeffs_);
        const double y0Sq = y0 * y0;

        if (!std::isfinite(y0) || !std::isfinite(y0Sq)) {
            numericalError_ = true;
            clearFilterAndWindowState();
            return;
        }
        partialSumSq_[0] += y0Sq;
        if (!std::isfinite(partialSumSq_[0])) {
            numericalError_ = true;
            clearFilterAndWindowState();
            return;
        }

        if (ch1 != nullptr) {
            double s1 = static_cast<double>(ch1[i]);
            if (!std::isfinite(s1)) {
                ++nonFiniteSampleCount_;
                s1 = 0.0;
            }
            const double y1Stage1 = stage1State_[1].process(s1, stage1Coeffs_);
            const double y1 = stage2State_[1].process(y1Stage1, stage2Coeffs_);
            const double y1Sq = y1 * y1;

            if (!std::isfinite(y1) || !std::isfinite(y1Sq)) {
                numericalError_ = true;
                clearFilterAndWindowState();
                return;
            }
            partialSumSq_[1] += y1Sq;
            if (!std::isfinite(partialSumSq_[1])) {
                numericalError_ = true;
                clearFilterAndWindowState();
                return;
            }
        }

        ++totalSamplesProcessed_;
        ++partialSampleCount_;
        if (partialSampleCount_ == hopSamples_) {
            commitCompletedSubBlock();
            if (numericalError_) {
                return;
            }
        }
    }
}

void IntegratedLoudness::commitCompletedSubBlock() noexcept {
    const double invHop = 1.0 / static_cast<double>(hopSamples_);
    for (std::size_t ch = 0; ch < channelCount_; ++ch) {
        subBlockMeanSq_[subBlockWritePos_][ch] = partialSumSq_[ch] * invHop;
    }
    partialSumSq_.fill(0.0);
    partialSampleCount_ = 0;

    subBlockWritePos_ = (subBlockWritePos_ + 1u) % kSubBlocksPerGatingBlock;
    ++contiguousSubBlocks_;
    ++totalSubBlocks100ms_;

    if (contiguousSubBlocks_ >= kSubBlocksPerGatingBlock) {
        double weightedEnergySum = 0.0;
        constexpr double invBlocks = 1.0 / static_cast<double>(kSubBlocksPerGatingBlock);
        for (std::size_t ch = 0; ch < channelCount_; ++ch) {
            // BS.1770-4 weighting for Mono/Stereo (L, R): G_c = 1.0
            double chMeanSq400ms = 0.0;
            for (std::size_t slot = 0; slot < kSubBlocksPerGatingBlock; ++slot) {
                chMeanSq400ms += subBlockMeanSq_[slot][ch];
            }
            chMeanSq400ms *= invBlocks;
            weightedEnergySum += chMeanSq400ms;
        }

        if (!std::isfinite(weightedEnergySum)) {
            numericalError_ = true;
            clearFilterAndWindowState();
            return;
        }

        ++totalBlocks400ms_;
        if (weightedEnergySum > kAbsGateEnergyThreshold) {
            recordAbsoluteGatedBlock(weightedEnergySum);
        }
    }
}

void IntegratedLoudness::recordAbsoluteGatedBlock(double weightedBlockEnergy) noexcept {
    const double nextSum = absGatedEnergySum_ + weightedBlockEnergy;
    if (!std::isfinite(nextSum)) {
        numericalError_ = true;
        clearFilterAndWindowState();
        return;
    }
    absGatedEnergySum_ = nextSum;

    const double blockLufs = energyToLufs(weightedBlockEnergy);
    if (blockLufs >= kHistogramMaxLufs) {
        // High overflow (>= +80.0 LUFS): route to isolated overflow storage
        highOverflowEnergySum_ += weightedBlockEnergy;
        ++highOverflowCount_;
        if (highOverflowExactCount_ < highOverflowExact_.size()) {
            highOverflowExact_[highOverflowExactCount_] = weightedBlockEnergy;
            highOverflowExactEnergySum_ += weightedBlockEnergy;
            ++highOverflowExactCount_;
        }
    } else if (blockLufs > kHistogramMinLufs) {
        // In-range blocks [-70.0, +80.0) LUFS: 15,000 bins @ 0.01 LU
        const double scaled = (blockLufs - kHistogramMinLufs) / kHistogramBinWidthLu;
        std::size_t binIndex = static_cast<std::size_t>(std::floor(scaled));
        if (binIndex >= kHistogramBins) {
            binIndex = kHistogramBins - 1u;
        }
        histEnergySum_[binIndex] += weightedBlockEnergy;
        ++histCount_[binIndex];
    }

    if (absGatedBlockCount_ < maxExactBlocks_) {
        exactBlocks_[absGatedBlockCount_] = weightedBlockEnergy;
    } else {
        usingHistogramFallback_ = true;
    }
    ++absGatedBlockCount_;
}

MeasurementStatus IntegratedLoudness::getMeasurementStatus() const noexcept {
    if (!prepared_ || runtimeConfigError_) {
        return MeasurementStatus::InvalidConfiguration;
    }
    if (numericalError_) {
        return MeasurementStatus::NumericalError;
    }
    if (totalBlocks400ms_ == 0) {
        return MeasurementStatus::NoMeasurementYet;
    }
    if (absGatedBlockCount_ == 0) {
        return MeasurementStatus::SilenceOrBelowGate;
    }
    return getResult().status;
}

double IntegratedLoudness::getIntegratedLoudness() const noexcept {
    return getResult().integratedLufs;
}

IntegratedLoudnessResult IntegratedLoudness::getResult() const noexcept {
    IntegratedLoudnessResult res{};
    res.totalSamplesProcessed = totalSamplesProcessed_;
    res.totalSubBlocks100ms = totalSubBlocks100ms_;
    res.totalBlocks400ms = totalBlocks400ms_;
    res.absGatedBlockCount = absGatedBlockCount_;
    res.nonFiniteSampleCount = nonFiniteSampleCount_;
    res.usingHistogramFallback = usingHistogramFallback_;
    res.highFrequencyExtendedCalibrated = false;

    if (!prepared_ || runtimeConfigError_) {
        res.status = MeasurementStatus::InvalidConfiguration;
        return res;
    }
    if (numericalError_) {
        res.status = MeasurementStatus::NumericalError;
        return res;
    }
    if (totalBlocks400ms_ == 0) {
        res.status = MeasurementStatus::NoMeasurementYet;
        return res;
    }
    if (absGatedBlockCount_ == 0) {
        res.status = MeasurementStatus::SilenceOrBelowGate;
        return res;
    }

    const double ungatedEnergy = absGatedEnergySum_ / static_cast<double>(absGatedBlockCount_);
    const double ungatedLufs = energyToLufs(ungatedEnergy);
    if (!std::isfinite(ungatedLufs)) {
        res.status = MeasurementStatus::NumericalError;
        return res;
    }

    // Relative threshold: L_ungated - 10.0 LU  <=>  0.1 * ungatedEnergy in energy domain
    const double relThresholdLufs = ungatedLufs + kRelativeGateOffsetLu;
    const double relEnergyThreshold = 0.1 * ungatedEnergy;

    res.ungatedLufs = ungatedLufs;
    res.relativeThresholdLufs = relThresholdLufs;

    double relEnergySum = 0.0;
    double relCountFractional = 0.0;

    if (!usingHistogramFallback_) {
        uint64_t exactCount = 0;
        for (uint64_t i = 0; i < absGatedBlockCount_; ++i) {
            const double z = exactBlocks_[static_cast<std::size_t>(i)];
            if (z > relEnergyThreshold) {
                relEnergySum += z;
                ++exactCount;
            }
        }
        res.relGatedBlockCount = exactCount;
        relCountFractional = static_cast<double>(exactCount);
    } else {
        // Fallback mode: evaluate histogram with sub-bin boundary interpolation
        std::size_t thresholdBin = 0;
        double subBinFraction = 1.0;
        bool thresholdInHistogram = false;

        if (relThresholdLufs >= kHistogramMaxLufs) {
            thresholdBin = kHistogramBins;
        } else if (relThresholdLufs < kHistogramMinLufs) {
            thresholdBin = 0;
            subBinFraction = 1.0;
            thresholdInHistogram = false;
        } else {
            const double scaled = (relThresholdLufs - kHistogramMinLufs) / kHistogramBinWidthLu;
            thresholdBin = static_cast<std::size_t>(std::floor(scaled));
            if (thresholdBin >= kHistogramBins) {
                thresholdBin = kHistogramBins - 1u;
            }
            const double binLowLufs = kHistogramMinLufs + static_cast<double>(thresholdBin) * kHistogramBinWidthLu;
            const double binHighLufs = binLowLufs + kHistogramBinWidthLu;
            subBinFraction = (binHighLufs - relThresholdLufs) / kHistogramBinWidthLu;
            subBinFraction = std::clamp(subBinFraction, 0.0, 1.0);
            thresholdInHistogram = true;
        }

        // Bins strictly above thresholdBin survive 100%
        const std::size_t startAboveBin = thresholdInHistogram ? (thresholdBin + 1u) : thresholdBin;
        for (std::size_t bin = startAboveBin; bin < kHistogramBins; ++bin) {
            const uint64_t cnt = histCount_[bin];
            if (cnt > 0) {
                relEnergySum += histEnergySum_[bin];
                relCountFractional += static_cast<double>(cnt);
            }
        }

        // Boundary threshold bin: linearly interpolated sub-bin contribution
        if (thresholdInHistogram && thresholdBin < kHistogramBins) {
            const uint64_t cnt = histCount_[thresholdBin];
            if (cnt > 0 && subBinFraction > 0.0) {
                relEnergySum += histEnergySum_[thresholdBin] * subBinFraction;
                relCountFractional += static_cast<double>(cnt) * subBinFraction;
            }
        }

        // Process high overflow blocks (>= +80.0 LUFS)
        for (std::size_t i = 0; i < highOverflowExactCount_; ++i) {
            const double z = highOverflowExact_[i];
            if (z > relEnergyThreshold) {
                relEnergySum += z;
                relCountFractional += 1.0;
            }
        }
        if (highOverflowCount_ > highOverflowExactCount_) {
            const uint64_t unbufferedOverflow = highOverflowCount_ - highOverflowExactCount_;
            const double unbufferedEnergy = highOverflowEnergySum_ - highOverflowExactEnergySum_;
            if (unbufferedEnergy > 0.0) {
                relEnergySum += unbufferedEnergy;
                relCountFractional += static_cast<double>(unbufferedOverflow);
            }
        }

        res.relGatedBlockCount = static_cast<uint64_t>(std::llround(relCountFractional));
    }

    if (relCountFractional <= 0.0 || res.relGatedBlockCount == 0) {
        res.status = MeasurementStatus::SilenceOrBelowGate;
        res.integratedLufs = -std::numeric_limits<double>::infinity();
        return res;
    }

    const double meanRelEnergy = relEnergySum / relCountFractional;
    const double integratedLufs = energyToLufs(meanRelEnergy);
    if (!std::isfinite(integratedLufs)) {
        res.status = MeasurementStatus::NumericalError;
        res.integratedLufs = -std::numeric_limits<double>::infinity();
        return res;
    }

    res.status = MeasurementStatus::Valid;
    res.integratedLufs = integratedLufs;
    return res;
}

double IntegratedLoudness::evaluateKWeightMagnitudeDb(double freqHz) const noexcept {
    if (!prepared_ || freqHz <= 0.0 || freqHz >= 0.5 * sampleRate_) {
        return 0.0;
    }
    const double w = 2.0 * std::numbers::pi * freqHz / sampleRate_;
    const double cosW = std::cos(w);
    const double sinW = std::sin(w);
    const double cos2W = std::cos(2.0 * w);
    const double sin2W = std::sin(2.0 * w);

    auto evalStageMag2 = [&](const BiquadCoeffs& c) noexcept {
        const double numRe = c.b0 + c.b1 * cosW + c.b2 * cos2W;
        const double numIm = -c.b1 * sinW - c.b2 * sin2W;
        const double denRe = 1.0 + c.a1 * cosW + c.a2 * cos2W;
        const double denIm = -c.a1 * sinW - c.a2 * sin2W;
        const double numMag2 = numRe * numRe + numIm * numIm;
        const double denMag2 = denRe * denRe + denIm * denIm;
        return (denMag2 > 0.0) ? (numMag2 / denMag2) : 0.0;
    };

    const double mag2Stage1 = evalStageMag2(stage1Coeffs_);
    const double mag2Stage2 = evalStageMag2(stage2Coeffs_);
    const double totalMag2 = mag2Stage1 * mag2Stage2;
    if (totalMag2 <= 0.0) {
        return -std::numeric_limits<double>::infinity();
    }
    return 10.0 * std::log10(totalMag2);
}

BiquadPoleInfo IntegratedLoudness::getStage1PoleInfo() const noexcept {
    return computePoleInfo(stage1Coeffs_.a1, stage1Coeffs_.a2);
}

BiquadPoleInfo IntegratedLoudness::getStage2PoleInfo() const noexcept {
    return computePoleInfo(stage2Coeffs_.a1, stage2Coeffs_.a2);
}

LoudnessCalibrationInfo IntegratedLoudness::getCalibrationInfo() const noexcept {
    LoudnessCalibrationInfo info{};
    info.sampleRate = sampleRate_;
    info.channelCount = channelCount_;
    info.hopSamples = hopSamples_;
    info.blockSamples = blockSamples_;
    info.validatedBandMaxHz = prepared_ ? std::min(20000.0, 0.5 * sampleRate_) : 0.0;
    info.hasExtendedHighFrequencyRange = prepared_ && (sampleRate_ > 48000.0);
    info.highFrequencyExtendedCalibrated = false;
    info.max48kCurveDeviationDb50To20k = max48kCurveDeviationDb50To20k_;
    info.maxExactBlocks = maxExactBlocks_;
    info.memoryFootprintBytes = memoryFootprintBytes();
    info.histogramMinLufs = kHistogramMinLufs;
    info.histogramMaxLufs = kHistogramMaxLufs;
    info.histogramBinWidthLu = kHistogramBinWidthLu;
    info.maxOverflowExactBlocks = kMaxOverflowExactBlocks;
    return info;
}

std::size_t IntegratedLoudness::memoryFootprintBytes() const noexcept {
    return sizeof(*this) +
           exactBlocks_.capacity() * sizeof(double) +
           histEnergySum_.capacity() * sizeof(double) +
           histCount_.capacity() * sizeof(uint64_t) +
           highOverflowExact_.capacity() * sizeof(double);
}

} // namespace md::dsp
