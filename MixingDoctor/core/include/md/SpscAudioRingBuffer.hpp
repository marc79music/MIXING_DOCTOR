#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace md {

struct PlayheadSeqlockTestAccess;

struct PlayheadSnapshot {
    double dawTimeSec = 0.0;
    double bpm = 120.0;
    uint64_t steadyTimestampNs = 0;
    bool isPlaying = false;
    bool dawTimeValid = false;
};

struct AudioBlockDescriptor {
    static constexpr uint8_t kFlagIsPlaying = 1u << 0;
    static constexpr uint8_t kFlagDawTimeValid = 1u << 1;
    static constexpr uint8_t kFlagIsBypassed = 1u << 2;
    static constexpr uint8_t kFlagDiscontinuityBefore = 1u << 3;
    static constexpr uint8_t kFlagFormatMismatch = 1u << 4;

    uint32_t numFrames = 0;
    uint16_t sourceChannels = 0;
    uint8_t flags = 0;
    uint8_t reserved = 0;
    double dawTimeSec = 0.0;

    [[nodiscard]] bool isPlaying() const noexcept { return (flags & kFlagIsPlaying) != 0u; }
    [[nodiscard]] bool dawTimeValid() const noexcept { return (flags & kFlagDawTimeValid) != 0u; }
    [[nodiscard]] bool isBypassed() const noexcept { return (flags & kFlagIsBypassed) != 0u; }
    [[nodiscard]] bool discontinuityBefore() const noexcept {
        return (flags & kFlagDiscontinuityBefore) != 0u;
    }
    [[nodiscard]] bool formatMismatch() const noexcept { return (flags & kFlagFormatMismatch) != 0u; }
};

/**
 * Lock-free planar Single-Producer Single-Consumer (SPSC) audio ring buffer.
 *
 * Threading contract:
 *  - allocate() / reset() must ONLY be called when neither producer nor consumer is active
 *    (e.g., prepareToPlay before audio callbacks start or after worker is stopped).
 *  - pushBlock() / pushFramedBlock() are strictly lock-free atomic and allocation-free for
 *    the real-time audio thread. If fewer input channels than configured ring channels are
 *    provided (or any input pointer is null), unused/null configured channels are explicitly
 *    zero-filled so stale samples from prior blocks are never exposed.
 *  - popBlock() / popFramedBlock() / tryReadLatestPlayhead() are called solely by the single
 *    consumer worker thread (or serialized under the runtime consumer mutex when idle).
 */
class SpscAudioRingBuffer {
public:
    static constexpr std::size_t kMaxChannels = 2;
    static constexpr std::size_t kMinCapacityFrames = 256;
    static constexpr std::size_t kMaxCapacityFrames = (1u << 22); // 4,194,304 frames (~87 s @ 48 kHz)
    static constexpr std::size_t kMinDescriptorCapacity = 1024;
    static constexpr std::size_t kMaxDescriptorCapacity = 8192;

    static_assert(std::atomic<std::size_t>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<std::size_t>");
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<uint64_t>");
    static_assert(std::atomic<uint8_t>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<uint8_t>");
    static_assert(std::atomic<bool>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<bool>");
    static_assert(sizeof(double) == sizeof(uint64_t),
                  "Playhead handoff requires 64-bit IEEE-754 double");

    SpscAudioRingBuffer() = default;

    void allocate(std::size_t numChannels, std::size_t minFrames) {
        numChannels_ = std::clamp<std::size_t>(numChannels, 1, kMaxChannels);
        const std::size_t clampedFrames =
            std::clamp<std::size_t>(minFrames, kMinCapacityFrames, kMaxCapacityFrames);

        std::size_t pow2 = kMinCapacityFrames;
        while (pow2 < clampedFrames && pow2 < kMaxCapacityFrames) {
            pow2 <<= 1;
        }
        capacity_ = pow2;
        capacityMask_ = pow2 - 1;

        for (std::size_t ch = 0; ch < kMaxChannels; ++ch) {
            if (ch < numChannels_) {
                buffers_[ch].assign(capacity_, 0.0f);
            } else {
                buffers_[ch].clear();
            }
        }

        const std::size_t desiredDescs = std::clamp<std::size_t>(
            capacity_ / 8u, kMinDescriptorCapacity, kMaxDescriptorCapacity);
        std::size_t descPow2 = kMinDescriptorCapacity;
        while (descPow2 < desiredDescs && descPow2 < kMaxDescriptorCapacity) {
            descPow2 <<= 1;
        }
        descCapacity_ = descPow2;
        descCapacityMask_ = descPow2 - 1;
        descBuffers_.assign(descCapacity_, AudioBlockDescriptor{});

        reset();
    }

    void reset() noexcept {
        writePos_.store(0, std::memory_order_relaxed);
        readPos_.store(0, std::memory_order_relaxed);
        descWritePos_.store(0, std::memory_order_relaxed);
        descReadPos_.store(0, std::memory_order_relaxed);
        consumerDescOffset_ = 0;
        droppedSamples_.store(0, std::memory_order_relaxed);
        activeDroppedSamples_.store(0, std::memory_order_relaxed);
        overflowOccurred_.store(false, std::memory_order_relaxed);
        producerOverflowDiscontinuity_ = false;
        playheadSeq_.store(0, std::memory_order_relaxed);
        playheadDawTimeBits_.store(0, std::memory_order_relaxed);
        playheadBpmBits_.store(0, std::memory_order_relaxed);
        playheadSteadyNs_.store(0, std::memory_order_relaxed);
        playheadFlags_.store(0, std::memory_order_relaxed);

        for (std::size_t ch = 0; ch < kMaxChannels; ++ch) {
            if (ch < numChannels_) {
                std::fill(buffers_[ch].begin(), buffers_[ch].end(), 0.0f);
            }
        }
        if (!descBuffers_.empty()) {
            std::fill(descBuffers_.begin(), descBuffers_.end(), AudioBlockDescriptor{});
        }
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::size_t descriptorCapacity() const noexcept { return descCapacity_; }
    [[nodiscard]] std::size_t numChannels() const noexcept { return numChannels_; }

    [[nodiscard]] std::size_t availableToRead() const noexcept {
        const std::size_t w = writePos_.load(std::memory_order_acquire);
        const std::size_t r = readPos_.load(std::memory_order_relaxed);
        return w - r;
    }

    [[nodiscard]] std::size_t availableToWrite() const noexcept {
        const std::size_t w = writePos_.load(std::memory_order_relaxed);
        const std::size_t r = readPos_.load(std::memory_order_acquire);
        return capacity_ - (w - r);
    }

    [[nodiscard]] std::size_t availableDescriptorsToWrite() const noexcept {
        const std::size_t dw = descWritePos_.load(std::memory_order_relaxed);
        const std::size_t dr = descReadPos_.load(std::memory_order_acquire);
        return descCapacity_ - (dw - dr);
    }

    [[nodiscard]] uint64_t droppedSamples() const noexcept {
        return droppedSamples_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] uint64_t activeDroppedSamples() const noexcept {
        return activeDroppedSamples_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool overflowOccurred() const noexcept {
        return overflowOccurred_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool canAcceptFramedBlocks(std::size_t totalFrames,
                                             std::size_t numDescriptors) const noexcept {
        if (capacity_ == 0 || descCapacity_ == 0) {
            return false;
        }
        return availableToWrite() >= totalFrames &&
               availableDescriptorsToWrite() >= numDescriptors;
    }

    // Audio thread ONLY: atomically records a dropped block and latches discontinuity for the next admitted block.
    void recordDroppedFramedBlock(std::size_t numSamples,
                                  const PlayheadSnapshot& playhead,
                                  bool isBypassed) noexcept {
        if (numSamples > 0) {
            droppedSamples_.fetch_add(static_cast<uint64_t>(numSamples), std::memory_order_relaxed);
            if (playhead.isPlaying && !isBypassed) {
                activeDroppedSamples_.fetch_add(static_cast<uint64_t>(numSamples),
                                                std::memory_order_relaxed);
            }
            overflowOccurred_.store(true, std::memory_order_relaxed);
            producerOverflowDiscontinuity_ = true;
        }
        updatePlayheadLockFree(playhead);
    }

    // Audio thread ONLY (lock-free atomic, zero heap allocations, zero syscalls, drop-newest on overflow)
    bool pushBlock(const float* const* channelPtrs,
                   std::size_t numChannels,
                   std::size_t numSamples,
                   const PlayheadSnapshot& playhead) noexcept {
        if (numSamples == 0) {
            updatePlayheadLockFree(playhead);
            return true;
        }
        if (capacity_ == 0 || channelPtrs == nullptr || numChannels == 0) {
            return false;
        }

        const std::size_t w = writePos_.load(std::memory_order_relaxed);
        const std::size_t r = readPos_.load(std::memory_order_acquire);
        const std::size_t freeSpace = capacity_ - (w - r);

        if (numSamples > freeSpace) {
            droppedSamples_.fetch_add(static_cast<uint64_t>(numSamples), std::memory_order_relaxed);
            updatePlayheadLockFree(playhead);
            return false;
        }

        writePlanarAudio(channelPtrs, numChannels, numSamples, w);
        updatePlayheadLockFree(playhead);
        writePos_.store(w + numSamples, std::memory_order_release);
        return true;
    }

    // Audio thread ONLY: pushes planar audio together with a sample-aligned AudioBlockDescriptor.
    bool pushFramedBlock(const float* const* channelPtrs,
                         std::size_t numChannels,
                         std::size_t numSamples,
                         const PlayheadSnapshot& playhead,
                         bool isBypassed,
                         bool formatMismatch = false,
                         bool discontinuityHint = false) noexcept {
        if (numSamples == 0) {
            updatePlayheadLockFree(playhead);
            return true;
        }
        if (capacity_ == 0 || descCapacity_ == 0 || channelPtrs == nullptr || numChannels == 0) {
            return false;
        }

        const std::size_t w = writePos_.load(std::memory_order_relaxed);
        const std::size_t r = readPos_.load(std::memory_order_acquire);
        const std::size_t freeFrames = capacity_ - (w - r);

        const std::size_t dw = descWritePos_.load(std::memory_order_relaxed);
        const std::size_t dr = descReadPos_.load(std::memory_order_acquire);
        const std::size_t freeDescs = descCapacity_ - (dw - dr);

        if (numSamples > freeFrames || freeDescs == 0) {
            recordDroppedFramedBlock(numSamples, playhead, isBypassed);
            return false;
        }

        writePlanarAudio(channelPtrs, numChannels, numSamples, w);

        AudioBlockDescriptor desc{};
        desc.numFrames = static_cast<uint32_t>(numSamples);
        desc.sourceChannels = static_cast<uint16_t>(std::min<std::size_t>(numChannels, 65535u));
        const bool disc = discontinuityHint || producerOverflowDiscontinuity_;
        desc.flags = static_cast<uint8_t>(
            (playhead.isPlaying ? AudioBlockDescriptor::kFlagIsPlaying : 0u) |
            (playhead.dawTimeValid ? AudioBlockDescriptor::kFlagDawTimeValid : 0u) |
            (isBypassed ? AudioBlockDescriptor::kFlagIsBypassed : 0u) |
            (disc ? AudioBlockDescriptor::kFlagDiscontinuityBefore : 0u) |
            (formatMismatch ? AudioBlockDescriptor::kFlagFormatMismatch : 0u));
        desc.dawTimeSec = playhead.dawTimeSec;

        producerOverflowDiscontinuity_ = false;
        descBuffers_[dw & descCapacityMask_] = desc;

        updatePlayheadLockFree(playhead);
        writePos_.store(w + numSamples, std::memory_order_release);
        descWritePos_.store(dw + 1u, std::memory_order_release);
        return true;
    }

    // Worker thread ONLY
    std::size_t popBlock(float* const* destChannelPtrs,
                         std::size_t destChannels,
                         std::size_t maxSamples) noexcept {
        if (capacity_ == 0 || destChannelPtrs == nullptr || destChannels == 0 || maxSamples == 0) {
            return 0;
        }

        const std::size_t w = writePos_.load(std::memory_order_acquire);
        const std::size_t r = readPos_.load(std::memory_order_relaxed);
        const std::size_t ready = w - r;
        const std::size_t toRead = std::min(ready, maxSamples);

        if (toRead == 0) {
            return 0;
        }

        readPlanarAudio(destChannelPtrs, destChannels, toRead, r);
        readPos_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

    // Worker thread ONLY: pops up to maxSamples within the head framed descriptor.
    // Guarantees outIsBlockStart / outIsBlockEnd so large blocks drain cleanly across chunks
    // while keeping descriptor framing strictly aligned to every audio sample.
    std::size_t popFramedBlock(float* const* destChannelPtrs,
                               std::size_t destChannels,
                               std::size_t maxSamples,
                               AudioBlockDescriptor& outDesc,
                               bool& outIsBlockStart,
                               bool& outIsBlockEnd) noexcept {
        outDesc = AudioBlockDescriptor{};
        outIsBlockStart = false;
        outIsBlockEnd = false;

        if (capacity_ == 0 || descCapacity_ == 0 || destChannelPtrs == nullptr ||
            destChannels == 0 || maxSamples == 0) {
            return 0;
        }

        const std::size_t dw = descWritePos_.load(std::memory_order_acquire);
        const std::size_t dr = descReadPos_.load(std::memory_order_relaxed);
        if (dr == dw) {
            return 0;
        }

        const AudioBlockDescriptor desc = descBuffers_[dr & descCapacityMask_];
        const std::size_t totalFrames = static_cast<std::size_t>(desc.numFrames);
        if (consumerDescOffset_ >= totalFrames) {
            consumerDescOffset_ = 0;
            descReadPos_.store(dr + 1u, std::memory_order_release);
            return 0;
        }

        const std::size_t remainingInBlock = totalFrames - consumerDescOffset_;
        const std::size_t toRead = std::min(remainingInBlock, maxSamples);
        const std::size_t r = readPos_.load(std::memory_order_relaxed);

        readPlanarAudio(destChannelPtrs, destChannels, toRead, r);
        readPos_.store(r + toRead, std::memory_order_release);

        outDesc = desc;
        outIsBlockStart = (consumerDescOffset_ == 0);
        consumerDescOffset_ += toRead;
        outIsBlockEnd = (consumerDescOffset_ == totalFrames);
        if (outIsBlockEnd) {
            consumerDescOffset_ = 0;
            descReadPos_.store(dr + 1u, std::memory_order_release);
        }
        return toRead;
    }

    /**
     * Worker thread ONLY: lock-free seqlock snapshot read, formally sound on
     * weakly ordered architectures (ARM64) under the C++20 memory model and
     * fully verifiable by ThreadSanitizer without standalone thread fences.
     */
    bool tryReadLatestPlayhead(PlayheadSnapshot& out) const noexcept {
        const uint64_t s1 = playheadSeq_.load(std::memory_order_seq_cst);
        if ((s1 & 1u) != 0u) {
            return false;
        }
        PlayheadSnapshot copy{};
        copy.dawTimeSec = std::bit_cast<double>(playheadDawTimeBits_.load(std::memory_order_seq_cst));
        copy.bpm = std::bit_cast<double>(playheadBpmBits_.load(std::memory_order_seq_cst));
        copy.steadyTimestampNs = playheadSteadyNs_.load(std::memory_order_seq_cst);
        const uint8_t flags = playheadFlags_.load(std::memory_order_seq_cst);
        copy.isPlaying = (flags & 1u) != 0u;
        copy.dawTimeValid = (flags & 2u) != 0u;

        const uint64_t s2 = playheadSeq_.load(std::memory_order_seq_cst);
        if (s1 != s2) {
            return false;
        }
        out = copy;
        return true;
    }

private:
    friend struct PlayheadSeqlockTestAccess;

    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "Playhead seqlock requires lock-free std::atomic<uint64_t>");
    static_assert(std::atomic<uint8_t>::is_always_lock_free,
                  "Playhead seqlock requires lock-free std::atomic<uint8_t>");

    void writePlanarAudio(const float* const* channelPtrs,
                          std::size_t numChannels,
                          std::size_t numSamples,
                          std::size_t writeIndex) noexcept {
        const std::size_t startIdx = writeIndex & capacityMask_;
        const std::size_t firstPart = std::min(numSamples, capacity_ - startIdx);
        const std::size_t secondPart = numSamples - firstPart;
        const std::size_t configuredChannels = std::min(numChannels_, kMaxChannels);

        // Explicitly bounded by kMaxChannels; zero-fill missing or null configured channels
        for (std::size_t ch = 0; ch < kMaxChannels; ++ch) {
            if (ch >= configuredChannels) {
                break;
            }
            const float* src = (ch < numChannels) ? channelPtrs[ch] : nullptr;
            float* dst = buffers_[ch].data();
            if (src == nullptr) {
                std::fill_n(dst + startIdx, firstPart, 0.0f);
                if (secondPart > 0) {
                    std::fill_n(dst, secondPart, 0.0f);
                }
            } else {
                std::memcpy(dst + startIdx, src, firstPart * sizeof(float));
                if (secondPart > 0) {
                    std::memcpy(dst, src + firstPart, secondPart * sizeof(float));
                }
            }
        }
    }

    void readPlanarAudio(float* const* destChannelPtrs,
                         std::size_t destChannels,
                         std::size_t toRead,
                         std::size_t readIndex) noexcept {
        const std::size_t channelsToCopy =
            std::min(destChannels, std::min(numChannels_, kMaxChannels));
        const std::size_t startIdx = readIndex & capacityMask_;
        const std::size_t firstPart = std::min(toRead, capacity_ - startIdx);
        const std::size_t secondPart = toRead - firstPart;

        for (std::size_t ch = 0; ch < kMaxChannels; ++ch) {
            if (ch >= channelsToCopy) {
                break;
            }
            float* dst = destChannelPtrs[ch];
            const float* src = buffers_[ch].data();
            if (dst == nullptr) {
                continue;
            }
            std::memcpy(dst, src + startIdx, firstPart * sizeof(float));
            if (secondPart > 0) {
                std::memcpy(dst + firstPart, src, secondPart * sizeof(float));
            }
        }
    }

    void updatePlayheadLockFree(const PlayheadSnapshot& playhead) noexcept {
        const uint64_t s = playheadSeq_.load(std::memory_order_relaxed);
        playheadSeq_.store(s + 1u, std::memory_order_seq_cst);
        playheadDawTimeBits_.store(std::bit_cast<uint64_t>(playhead.dawTimeSec), std::memory_order_seq_cst);
        playheadBpmBits_.store(std::bit_cast<uint64_t>(playhead.bpm), std::memory_order_seq_cst);
        playheadSteadyNs_.store(playhead.steadyTimestampNs, std::memory_order_seq_cst);
        const uint8_t flags = static_cast<uint8_t>((playhead.isPlaying ? 1u : 0u) |
                                                   (playhead.dawTimeValid ? 2u : 0u));
        playheadFlags_.store(flags, std::memory_order_seq_cst);
        playheadSeq_.store(s + 2u, std::memory_order_seq_cst);
    }

    std::size_t numChannels_ = 0;
    std::size_t capacity_ = 0;
    std::size_t capacityMask_ = 0;
    std::array<std::vector<float>, kMaxChannels> buffers_{};

    std::size_t descCapacity_ = 0;
    std::size_t descCapacityMask_ = 0;
    std::vector<AudioBlockDescriptor> descBuffers_{};
    std::size_t consumerDescOffset_ = 0;
    bool producerOverflowDiscontinuity_ = false;

    alignas(64) std::atomic<std::size_t> writePos_{0};
    alignas(64) std::atomic<std::size_t> readPos_{0};
    alignas(64) std::atomic<std::size_t> descWritePos_{0};
    alignas(64) std::atomic<std::size_t> descReadPos_{0};
    alignas(64) std::atomic<uint64_t> droppedSamples_{0};
    std::atomic<uint64_t> activeDroppedSamples_{0};
    std::atomic<bool> overflowOccurred_{false};

    alignas(64) std::atomic<uint64_t> playheadSeq_{0};
    std::atomic<uint64_t> playheadDawTimeBits_{0};
    std::atomic<uint64_t> playheadBpmBits_{0};
    std::atomic<uint64_t> playheadSteadyNs_{0};
    std::atomic<uint8_t> playheadFlags_{0};
};

} // namespace md
