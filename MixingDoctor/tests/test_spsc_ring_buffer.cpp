#define MD_ENABLE_ALLOC_HOOK
#include "md/SpscAudioRingBuffer.hpp"
#include "TestHarness.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <new>
#include <thread>
#include <vector>

int main() {
    using namespace md;

    // 0. Verify AllocationGuard detects both ordinary and aligned C++ allocations
    {
        static std::atomic<const void*> gEscape1{nullptr};
        static std::atomic<const void*> gEscape2{nullptr};
        std::size_t caught = 0;
        {
            md::test::AllocationGuard guard;
            int* p1 = new int(42);
            gEscape1.store(p1, std::memory_order_release);
#if defined(__cpp_aligned_new)
            struct alignas(64) AlignedTestBlock {
                char bytes[64];
            };
            AlignedTestBlock* p2 = new AlignedTestBlock{};
            gEscape2.store(p2, std::memory_order_release);
            const auto* r2 = static_cast<const AlignedTestBlock*>(gEscape2.load(std::memory_order_acquire));
            MD_EXPECT_TRUE(reinterpret_cast<std::uintptr_t>(r2) % 64 == 0);
            delete p2;
#endif
            const auto* r1 = static_cast<const int*>(gEscape1.load(std::memory_order_acquire));
            MD_EXPECT_EQ(*r1, 42);
            delete p1;
            caught = guard.count();
        }
#if defined(__cpp_aligned_new)
        MD_EXPECT_EQ(caught, 2u);
#else
        MD_EXPECT_EQ(caught, 1u);
#endif
    }

    // 1. Stereo ring receiving stereo blocks + wrap-around + zero allocation check
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 1024);
        MD_EXPECT_EQ(ring.capacity(), 1024u);
        MD_EXPECT_EQ(ring.numChannels(), 2u);

        std::array<float, 300> inL{};
        std::array<float, 300> inR{};
        std::array<float, 300> outL{};
        std::array<float, 300> outR{};

        const float* inPtrs[2] = {inL.data(), inR.data()};
        float* outPtrs[2] = {outL.data(), outR.data()};

        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            for (int iter = 0; iter < 50; ++iter) {
                for (std::size_t i = 0; i < 300; ++i) {
                    inL[i] = static_cast<float>(iter * 300 + static_cast<int>(i));
                    inR[i] = -inL[i];
                }
                PlayheadSnapshot ph{};
                ph.dawTimeSec = static_cast<double>(iter) * 0.01;
                ph.isPlaying = true;
                ph.dawTimeValid = true;

                MD_EXPECT_TRUE(ring.pushBlock(inPtrs, 2, 300, ph));
                const std::size_t popped = ring.popBlock(outPtrs, 2, 300);
                MD_EXPECT_EQ(popped, 300u);

                for (std::size_t i = 0; i < 300; ++i) {
                    MD_EXPECT_EQ(outL[i], inL[i]);
                    MD_EXPECT_EQ(outR[i], inR[i]);
                }

                PlayheadSnapshot readPh{};
                MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(readPh));
                MD_EXPECT_NEAR(readPh.dawTimeSec, ph.dawTimeSec, 1e-9);
            }
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
    }

    // 2. Stereo ring receiving mono blocks & switching stereo -> mono -> stereo (no stale ch1!)
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 512);

        std::array<float, 256> inL{};
        std::array<float, 256> inR{};
        std::array<float, 256> outL{};
        std::array<float, 256> outR{};
        float* outPtrs[2] = {outL.data(), outR.data()};

        // First push stereo with distinct non-zero samples on ch0 and ch1 across full ring
        inL.fill(0.5f);
        inR.fill(0.99f);
        const float* stereoPtrs[2] = {inL.data(), inR.data()};
        MD_EXPECT_TRUE(ring.pushBlock(stereoPtrs, 2, 256, {}));
        MD_EXPECT_EQ(ring.popBlock(outPtrs, 2, 256), 256u);
        MD_EXPECT_TRUE(ring.pushBlock(stereoPtrs, 2, 256, {}));
        MD_EXPECT_EQ(ring.popBlock(outPtrs, 2, 256), 256u);

        // Now push mono block (1 channel) — ch1 must be explicitly zero-filled, NOT 0.99f!
        inL.fill(0.25f);
        const float* monoPtrs[1] = {inL.data()};
        MD_EXPECT_TRUE(ring.pushBlock(monoPtrs, 1, 256, {}));
        outL.fill(-1.0f);
        outR.fill(-1.0f);
        MD_EXPECT_EQ(ring.popBlock(outPtrs, 2, 256), 256u);
        for (std::size_t i = 0; i < 256; ++i) {
            MD_EXPECT_EQ(outL[i], 0.25f);
            MD_EXPECT_EQ(outR[i], 0.0f);
        }

        // Switch back to stereo
        inL.fill(-0.4f);
        inR.fill(0.75f);
        MD_EXPECT_TRUE(ring.pushBlock(stereoPtrs, 2, 256, {}));
        MD_EXPECT_EQ(ring.popBlock(outPtrs, 2, 256), 256u);
        for (std::size_t i = 0; i < 256; ++i) {
            MD_EXPECT_EQ(outL[i], -0.4f);
            MD_EXPECT_EQ(outR[i], 0.75f);
        }
    }

    // 3. Null input channel pointers handling
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 512);

        std::array<float, 128> inL{};
        std::array<float, 128> inR{};
        std::array<float, 128> outL{};
        std::array<float, 128> outR{};
        inL.fill(0.3f);
        inR.fill(0.6f);
        float* outPtrs[2] = {outL.data(), outR.data()};

        // Null outer array or 0 channels returns false safely
        MD_EXPECT_TRUE(!ring.pushBlock(nullptr, 2, 128, {}));
        MD_EXPECT_TRUE(!ring.pushBlock(&outPtrs[0], 0, 128, {}));

        // {valid, nullptr} -> ch0 copied, ch1 zeroed
        const float* partialNull1[2] = {inL.data(), nullptr};
        MD_EXPECT_TRUE(ring.pushBlock(partialNull1, 2, 128, {}));
        outL.fill(-1.0f);
        outR.fill(-1.0f);
        MD_EXPECT_EQ(ring.popBlock(outPtrs, 2, 128), 128u);
        for (std::size_t i = 0; i < 128; ++i) {
            MD_EXPECT_EQ(outL[i], 0.3f);
            MD_EXPECT_EQ(outR[i], 0.0f);
        }

        // {nullptr, valid} -> ch0 zeroed, ch1 copied
        const float* partialNull2[2] = {nullptr, inR.data()};
        MD_EXPECT_TRUE(ring.pushBlock(partialNull2, 2, 128, {}));
        outL.fill(-1.0f);
        outR.fill(-1.0f);
        MD_EXPECT_EQ(ring.popBlock(outPtrs, 2, 128), 128u);
        for (std::size_t i = 0; i < 128; ++i) {
            MD_EXPECT_EQ(outL[i], 0.0f);
            MD_EXPECT_EQ(outR[i], 0.6f);
        }
    }

    // 4. Wrap-around, overflow, and allocate() integer overflow protection
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 1024);
        std::array<float, 300> inL{};
        std::array<float, 300> inR{};
        const float* inPtrs[2] = {inL.data(), inR.data()};

        MD_EXPECT_TRUE(ring.pushBlock(inPtrs, 2, 300, {}));
        MD_EXPECT_TRUE(ring.pushBlock(inPtrs, 2, 300, {}));
        MD_EXPECT_TRUE(ring.pushBlock(inPtrs, 2, 300, {})); // 900 used of 1024
        MD_EXPECT_TRUE(!ring.pushBlock(inPtrs, 2, 300, {})); // 300 > 124 free -> dropped
        MD_EXPECT_EQ(ring.droppedSamples(), 300u);
        MD_EXPECT_EQ(ring.availableToRead(), 900u);

        // Oversized single block > capacity
        MD_EXPECT_TRUE(!ring.pushBlock(inPtrs, 2, 2048, {}));
        MD_EXPECT_EQ(ring.droppedSamples(), 2348u);

        // Capacity clamping protects against size_t overflow
        SpscAudioRingBuffer clamped;
        clamped.allocate(2, std::numeric_limits<std::size_t>::max());
        MD_EXPECT_EQ(clamped.capacity(), SpscAudioRingBuffer::kMaxCapacityFrames);
    }

    // 5. Concurrent multi-threaded SPSC stress + cooperative worker shutdown test
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 16384);

        constexpr std::size_t kTotalSamples = 250000;
        std::atomic<bool> stopRequested{false};
        std::atomic<bool> producerDone{false};
        std::atomic<std::size_t> verifiedSamples{0};
        std::atomic<bool> dataMismatch{false};

        std::thread consumer([&] {
            std::array<float, 512> outL{};
            std::array<float, 512> outR{};
            float* outPtrs[2] = {outL.data(), outR.data()};
            std::size_t expectedIndex = 0;

            while (!stopRequested.load(std::memory_order_acquire)) {
                bool drainedAny = false;
                for (;;) {
                    const std::size_t popped = ring.popBlock(outPtrs, 2, 512);
                    if (popped == 0) {
                        break;
                    }
                    drainedAny = true;
                    for (std::size_t i = 0; i < popped; ++i) {
                        const float expL = static_cast<float>(expectedIndex & 0xFFFFu);
                        const float expR = -expL;
                        if (outL[i] != expL || outR[i] != expR) {
                            dataMismatch.store(true, std::memory_order_relaxed);
                        }
                        ++expectedIndex;
                    }
                }
                verifiedSamples.store(expectedIndex, std::memory_order_release);
                if (producerDone.load(std::memory_order_acquire) && ring.availableToRead() == 0) {
                    break;
                }
                if (!drainedAny) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
        });

        std::thread producer([&] {
            std::size_t allocs = 0;
            {
                md::test::AllocationGuard guard;
                std::array<float, 256> inL{};
                std::array<float, 256> inR{};
                const float* inPtrs[2] = {inL.data(), inR.data()};
                const std::array<std::size_t, 4> chunkSizes = {32, 64, 128, 256};

                std::size_t produced = 0;
                std::size_t step = 0;
                while (produced < kTotalSamples) {
                    const std::size_t n = std::min(chunkSizes[step % chunkSizes.size()], kTotalSamples - produced);
                    for (std::size_t i = 0; i < n; ++i) {
                        const float val = static_cast<float>((produced + i) & 0xFFFFu);
                        inL[i] = val;
                        inR[i] = -val;
                    }
                    PlayheadSnapshot ph{};
                    ph.dawTimeSec = static_cast<double>(produced) / 48000.0;
                    ph.isPlaying = true;
                    ph.dawTimeValid = true;

                    while (ring.availableToWrite() < n) {
                        std::this_thread::yield();
                    }
                    MD_EXPECT_TRUE(ring.pushBlock(inPtrs, 2, n, ph));
                    produced += n;
                    ++step;
                }
                allocs = guard.count();
            }
            MD_EXPECT_EQ(allocs, 0u);
            producerDone.store(true, std::memory_order_release);
        });

        producer.join();
        consumer.join();
        stopRequested.store(true, std::memory_order_release);

        MD_EXPECT_TRUE(!dataMismatch.load());
        MD_EXPECT_EQ(verifiedSamples.load(), kTotalSamples);
        MD_EXPECT_EQ(ring.droppedSamples(), 0u);
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_spsc_ring_buffer\n";
        return 0;
    }
    return 1;
}
