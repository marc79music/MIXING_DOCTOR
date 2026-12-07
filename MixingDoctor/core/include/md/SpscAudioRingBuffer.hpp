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

/**
 * Lock-free planar Single-Producer Single-Consumer (SPSC) audio ring buffer.
 *
 * Threading contract:
 *  - allocate() / reset() must ONLY be called when neither producer nor consumer is active
 *    (e.g., prepareToPlay before audio callbacks start or after worker is stopped).
 *  - pushBlock() is strictly lock-free atomic and allocation-free for the real-time audio thread.
 *    If fewer input channels than configured ring channels are provided (or any input pointer
 *    is null), unused/null configured channels are explicitly zero-filled so stale samples
 *    from prior blocks are never exposed.
 *  - popBlock() / tryReadLatestPlayhead() are called solely by the single consumer worker thread.
 */
class SpscAudioRingBuffer {
public:
    static constexpr std::size_t kMaxChannels = 2;
    static constexpr std::size_t kMinCapacityFrames = 256;
    static constexpr std::size_t kMaxCapacityFrames = (1u << 22); // 4,194,304 frames (~87 s @ 48 kHz)

    static_assert(std::atomic<std::size_t>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<std::size_t>");
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<uint64_t>");
    static_assert(std::atomic<uint8_t>::is_always_lock_free,
                  "SpscAudioRingBuffer requires lock-free std::atomic<uint8_t>");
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
        reset();
    }

    void reset() noexcept {
        writePos_.store(0, std::memory_order_relaxed);
        readPos_.store(0, std::memory_order_relaxed);
        droppedSamples_.store(0, std::memory_order_relaxed);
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
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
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

    [[nodiscard]] uint64_t droppedSamples() const noexcept {
        return droppedSamples_.load(std::memory_order_relaxed);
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

        const std::size_t startIdx = w & capacityMask_;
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

        updatePlayheadLockFree(playhead);
        writePos_.store(w + numSamples, std::memory_order_release);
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

        const std::size_t channelsToCopy = std::min(destChannels, std::min(numChannels_, kMaxChannels));
        const std::size_t startIdx = r & capacityMask_;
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

        readPos_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

    /**
     * Worker thread ONLY: lock-free seqlock snapshot read, formally sound on
     * weakly ordered architectures (ARM64) under the C++20 memory model and
     * fully verifiable by ThreadSanitizer without standalone thread fences.
     *
     * Formal ordering proof (single writer, seq_cst total order S):
     *  - All writes and reads of playheadSeq_ and the atomic payload fields use
     *    std::memory_order_seq_cst, placing every operation into C++20's single
     *    total modification/coherence-consistent order S ([atomics.order]/4).
     *  - For write cycle m (writing even sequence 2m), the writer executes in
     *    sequenced-before order:
     *      W_m.odd = seq.store(2m - 1, seq_cst)
     *      < W_m.payload[k].store(v_m[k], seq_cst)
     *      < W_m.even = seq.store(2m, seq_cst).
     *  - The reader executes in sequenced-before order:
     *      R.s1 = seq.load(seq_cst)
     *      < R.payload[k].load(seq_cst)
     *      < R.s2 = seq.load(seq_cst).
     *  - If R.s1 reads even 2m (from W_m.even) and R.s2 also reads 2m, then in S:
     *      W_m.payload[k] < W_m.even < R.s1 < R.payload[k] < R.s2 < W_{m+1}.odd < W_{m+1}.payload[k].
     *    By coherence-ordered-before in S, every R.payload[k] MUST read v_m[k]
     *    from cycle m — torn or mixed-generation reads are impossible.
     *  - On ARM64, seq_cst loads/stores map directly to RCsc LDAR/STLR
     *    instructions with zero standalone fences; on TSan, all accesses are
     *    instrumented atomic operations with zero -Wtsan diagnostics.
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

    alignas(64) std::atomic<std::size_t> writePos_{0};
    alignas(64) std::atomic<std::size_t> readPos_{0};
    alignas(64) std::atomic<uint64_t> droppedSamples_{0};

    alignas(64) std::atomic<uint64_t> playheadSeq_{0};
    std::atomic<uint64_t> playheadDawTimeBits_{0};
    std::atomic<uint64_t> playheadBpmBits_{0};
    std::atomic<uint64_t> playheadSteadyNs_{0};
    std::atomic<uint8_t> playheadFlags_{0};
};

} // namespace md
