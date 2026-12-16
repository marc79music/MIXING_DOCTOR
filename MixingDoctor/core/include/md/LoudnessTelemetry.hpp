#pragma once

#include "dsp/IntegratedLoudness.hpp"
#include "md/SpscAudioRingBuffer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace md {

struct LoudnessTelemetrySnapshot {
    dsp::MeasurementStatus status = dsp::MeasurementStatus::InvalidConfiguration;
    double integratedLufs = -std::numeric_limits<double>::infinity();
    double ungatedLufs = -std::numeric_limits<double>::infinity();
    double relativeThresholdLufs = -std::numeric_limits<double>::infinity();
    uint64_t totalSamplesProcessed = 0;
    uint64_t totalBlocks400ms = 0;
    uint64_t absGatedBlockCount = 0;
    uint64_t relGatedBlockCount = 0;
    uint64_t nonFiniteSampleCount = 0;
    std::size_t maxExactBlocks = dsp::IntegratedLoudness::kDefaultMaxExactBlocks;
    uint64_t measurementGeneration = 0;
    uint64_t discontinuityCount = 0;
    uint64_t queueDroppedSamples = 0;
    uint64_t activeQueueDroppedSamples = 0;
    std::size_t queueMaxOccupancyFrames = 0;
    bool formatSupported = false;
    bool analysisGapDetected = false;
    bool capacityExceeded = false;
    double configuredSampleRate = 0.0;
    std::size_t configuredChannels = 0;
};

/**
 * Worker-thread / dspMutex_-serialized host adapter for md::dsp::IntegratedLoudness.
 * Never accessed from the real-time audio thread.
 */
class LoudnessAnalysisHost {
public:
    void setMaxExactBlocks(std::size_t maxExactBlocks) noexcept {
        configuredMaxExactBlocks_ = maxExactBlocks;
    }

    [[nodiscard]] std::size_t maxExactBlocks() const noexcept {
        return configuredMaxExactBlocks_;
    }

    void configure(double rawSampleRate,
                   std::size_t rawChannelCount,
                   uint64_t currentDroppedSamples = 0,
                   uint64_t currentActiveDroppedSamples = 0) {
        rawSampleRate_ = rawSampleRate;
        rawChannelCount_ = rawChannelCount;
        ++measurementGeneration_;
        baselineDroppedSamples_ = currentDroppedSamples;
        baselineActiveDroppedSamples_ = currentActiveDroppedSamples;

        const bool valid =
            dsp::IntegratedLoudness::isSupportedSampleRate(rawSampleRate) &&
            dsp::IntegratedLoudness::isSupportedChannelCount(rawChannelCount) &&
            configuredMaxExactBlocks_ > 0u;

        if (valid) {
            formatSupported_ =
                engine_.prepare(rawSampleRate, rawChannelCount, configuredMaxExactBlocks_);
        } else {
            (void)engine_.prepare(0.0, 0u, configuredMaxExactBlocks_);
            formatSupported_ = false;
        }

        clearTrackingState();
        invalidateResultCache();
    }

    void resetForRelease(uint64_t currentDroppedSamples = 0,
                         uint64_t currentActiveDroppedSamples = 0) noexcept {
        baselineDroppedSamples_ = currentDroppedSamples;
        baselineActiveDroppedSamples_ = currentActiveDroppedSamples;
        engine_.reset();
        clearTrackingState();
        invalidateResultCache();
    }

    void resetMeasurementSession(uint64_t currentDroppedSamples = 0,
                                 uint64_t currentActiveDroppedSamples = 0) noexcept {
        ++measurementGeneration_;
        baselineDroppedSamples_ = currentDroppedSamples;
        baselineActiveDroppedSamples_ = currentActiveDroppedSamples;
        formatErrorObserved_ = false;
        if (dsp::IntegratedLoudness::isSupportedSampleRate(rawSampleRate_) &&
            dsp::IntegratedLoudness::isSupportedChannelCount(rawChannelCount_) &&
            configuredMaxExactBlocks_ > 0u &&
            engine_.isPrepared()) {
            engine_.reset();
            formatSupported_ = true;
        } else {
            formatSupported_ = false;
        }
        clearTrackingState();
        invalidateResultCache();
    }

    void noteQueueOverflow() noexcept {
        analysisGapDetected_ = true;
    }

    void processFramedAudioChunk(const float* const* planarPtrs,
                                 std::size_t numFrames,
                                 const AudioBlockDescriptor& desc,
                                 bool isBlockStart,
                                 bool isBlockEnd) noexcept {
        if (numFrames == 0 || planarPtrs == nullptr) {
            return;
        }

        if (!formatSupported_ || formatErrorObserved_ || desc.formatMismatch() ||
            desc.sourceChannels != rawChannelCount_ ||
            !dsp::IntegratedLoudness::isSupportedChannelCount(desc.sourceChannels)) {
            formatErrorObserved_ = true;
            formatSupported_ = false;
            prevHadEligibleAudio_ = false;
            hasPrevDawTime_ = false;
            if (engine_.isPrepared()) {
                engine_.processBlock(planarPtrs, 1u, 0u);
            }
            invalidateResultCache();
            return;
        }

        if (!desc.isPlaying() || desc.isBypassed()) {
            prevHadEligibleAudio_ = false;
            return;
        }

        if (isBlockStart) {
            bool triggerDiscontinuity = false;
            if (desc.discontinuityBefore() || !prevHadEligibleAudio_) {
                triggerDiscontinuity = true;
            } else if (desc.dawTimeValid() && hasPrevDawTime_) {
                const double deltaSec = desc.dawTimeSec - prevDawTimeSec_;
                const double prevDurSec =
                    static_cast<double>(prevFrames_) / rawSampleRate_;
                const double currDurSec =
                    static_cast<double>(desc.numFrames) / rawSampleRate_;
                const double forwardToleranceSec =
                    std::max(0.050, 2.5 * std::max(prevDurSec, currDurSec));
                if (deltaSec < -1e-4 || deltaSec > forwardToleranceSec) {
                    triggerDiscontinuity = true;
                }
            }

            if (triggerDiscontinuity && hasCommittedEligibleAudio_) {
                engine_.resetDiscontinuity();
                ++discontinuityCount_;
            }
        }

        engine_.processBlock(planarPtrs, numFrames, rawChannelCount_);
        prevHadEligibleAudio_ = true;
        hasCommittedEligibleAudio_ = true;
        eligibleSamplesFed_ += static_cast<uint64_t>(numFrames);

        if (isBlockEnd) {
            hasPrevDawTime_ = desc.dawTimeValid();
            prevDawTimeSec_ = desc.dawTimeSec;
            prevFrames_ = desc.numFrames;
        }
    }

    [[nodiscard]] LoudnessTelemetrySnapshot buildSnapshot(uint64_t currentDroppedSamples,
                                                          uint64_t currentActiveDroppedSamples,
                                                          std::size_t queueMaxOccupancyFrames,
                                                          bool audioFormatError) const noexcept {
        const uint64_t sessionDropped =
            (currentDroppedSamples >= baselineDroppedSamples_)
                ? (currentDroppedSamples - baselineDroppedSamples_)
                : currentDroppedSamples;
        const uint64_t sessionActiveDropped =
            (currentActiveDroppedSamples >= baselineActiveDroppedSamples_)
                ? (currentActiveDroppedSamples - baselineActiveDroppedSamples_)
                : currentActiveDroppedSamples;

        if (sessionDropped > 0u) {
            analysisGapDetected_ = true;
        }

        const bool effectiveFormatValid =
            formatSupported_ && !formatErrorObserved_ && !audioFormatError && engine_.isPrepared();

        const dsp::IntegratedLoudnessResult rawRes = queryCachedResult();

        LoudnessTelemetrySnapshot snap{};
        snap.status = effectiveFormatValid ? rawRes.status
                                           : dsp::MeasurementStatus::InvalidConfiguration;
        snap.integratedLufs = effectiveFormatValid
                                  ? rawRes.integratedLufs
                                  : -std::numeric_limits<double>::infinity();
        snap.ungatedLufs = effectiveFormatValid
                               ? rawRes.ungatedLufs
                               : -std::numeric_limits<double>::infinity();
        snap.relativeThresholdLufs = effectiveFormatValid
                                         ? rawRes.relativeThresholdLufs
                                         : -std::numeric_limits<double>::infinity();
        snap.totalSamplesProcessed = rawRes.totalSamplesProcessed;
        snap.totalBlocks400ms = rawRes.totalBlocks400ms;
        snap.absGatedBlockCount = rawRes.absGatedBlockCount;
        snap.relGatedBlockCount = rawRes.relGatedBlockCount;
        snap.nonFiniteSampleCount = rawRes.nonFiniteSampleCount;
        snap.maxExactBlocks =
            rawRes.maxExactBlocks > 0u ? rawRes.maxExactBlocks : configuredMaxExactBlocks_;
        snap.measurementGeneration = measurementGeneration_;
        snap.discontinuityCount = discontinuityCount_;
        snap.queueDroppedSamples = sessionDropped;
        snap.activeQueueDroppedSamples = sessionActiveDropped;
        snap.queueMaxOccupancyFrames = queueMaxOccupancyFrames;
        snap.formatSupported = effectiveFormatValid;
        snap.analysisGapDetected = analysisGapDetected_ || (sessionDropped > 0u);
        snap.capacityExceeded = rawRes.capacityExceeded;
        snap.configuredSampleRate = rawSampleRate_;
        snap.configuredChannels = rawChannelCount_;
        return snap;
    }

    [[nodiscard]] bool isFormatSupported() const noexcept {
        return formatSupported_ && !formatErrorObserved_;
    }

    [[nodiscard]] double rawSampleRate() const noexcept { return rawSampleRate_; }
    [[nodiscard]] std::size_t rawChannelCount() const noexcept { return rawChannelCount_; }

private:
    void clearTrackingState() noexcept {
        prevHadEligibleAudio_ = false;
        hasCommittedEligibleAudio_ = false;
        hasPrevDawTime_ = false;
        prevDawTimeSec_ = 0.0;
        prevFrames_ = 0;
        discontinuityCount_ = 0;
        analysisGapDetected_ = false;
        formatErrorObserved_ = false;
        eligibleSamplesFed_ = 0;
        ++stateEpoch_;
    }

    void invalidateResultCache() const noexcept {
        resultCacheValid_ = false;
    }

    [[nodiscard]] dsp::IntegratedLoudnessResult queryCachedResult() const noexcept {
        if (!resultCacheValid_ || cachedStateEpoch_ != stateEpoch_ ||
            cachedSamplesFed_ != eligibleSamplesFed_) {
            cachedResult_ = engine_.getResult();
            cachedStateEpoch_ = stateEpoch_;
            cachedSamplesFed_ = eligibleSamplesFed_;
            resultCacheValid_ = true;
        }
        dsp::IntegratedLoudnessResult out = cachedResult_;
        out.totalSamplesProcessed = eligibleSamplesFed_;
        return out;
    }

    dsp::IntegratedLoudness engine_;
    std::size_t configuredMaxExactBlocks_ = dsp::IntegratedLoudness::kDefaultMaxExactBlocks;
    double rawSampleRate_ = 0.0;
    std::size_t rawChannelCount_ = 0;
    bool formatSupported_ = false;
    bool formatErrorObserved_ = false;

    uint64_t measurementGeneration_ = 0;
    uint64_t discontinuityCount_ = 0;
    uint64_t baselineDroppedSamples_ = 0;
    uint64_t baselineActiveDroppedSamples_ = 0;
    mutable bool analysisGapDetected_ = false;

    bool prevHadEligibleAudio_ = false;
    bool hasCommittedEligibleAudio_ = false;
    bool hasPrevDawTime_ = false;
    double prevDawTimeSec_ = 0.0;
    std::size_t prevFrames_ = 0;

    uint64_t eligibleSamplesFed_ = 0;
    uint64_t stateEpoch_ = 0;

    mutable bool resultCacheValid_ = false;
    mutable uint64_t cachedStateEpoch_ = 0;
    mutable uint64_t cachedSamplesFed_ = 0;
    mutable dsp::IntegratedLoudnessResult cachedResult_{};
};

} // namespace md
