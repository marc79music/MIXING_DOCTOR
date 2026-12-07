#define MD_ENABLE_ALLOC_HOOK
#include "md/SpscAudioRingBuffer.hpp"
#include "TestHarness.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <thread>

namespace md {

struct PlayheadSeqlockTestAccess {
    static void setSequence(SpscAudioRingBuffer& ring, uint64_t seq) noexcept {
        ring.playheadSeq_.store(seq, std::memory_order_relaxed);
    }

    static uint64_t sequence(const SpscAudioRingBuffer& ring) noexcept {
        return ring.playheadSeq_.load(std::memory_order_acquire);
    }
};

} // namespace md

namespace {

md::PlayheadSnapshot makeCorrelatedSnapshot(uint64_t gen) noexcept {
    md::PlayheadSnapshot ph{};
    ph.dawTimeSec = static_cast<double>(gen) * 0.00025;
    ph.bpm = 60.0 + static_cast<double>(gen % 180u);
    ph.steadyTimestampNs = (gen * 0x9E3779B97F4A7C15ULL) ^ 0xA5A5A5A55A5A5A5AULL;
    ph.isPlaying = (gen & 1u) != 0u;
    ph.dawTimeValid = (gen & 2u) != 0u;
    return ph;
}

bool verifyCorrelatedSnapshot(const md::PlayheadSnapshot& snap, uint64_t& outGen) noexcept {
    const double rawGen = snap.dawTimeSec / 0.00025;
    if (!std::isfinite(rawGen) || rawGen < 0.0) {
        return false;
    }
    const uint64_t gen = static_cast<uint64_t>(std::llround(rawGen));
    const md::PlayheadSnapshot expected = makeCorrelatedSnapshot(gen);
    if (snap.dawTimeSec != expected.dawTimeSec ||
        snap.bpm != expected.bpm ||
        snap.steadyTimestampNs != expected.steadyTimestampNs ||
        snap.isPlaying != expected.isPlaying ||
        snap.dawTimeValid != expected.dawTimeValid) {
        return false;
    }
    outGen = gen;
    return true;
}

} // namespace

int main() {
    using namespace md;

    // 1. Initialization and reset consistency
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 512);

        PlayheadSnapshot snap{};
        snap.dawTimeSec = 99.0;
        snap.bpm = 140.0;
        snap.steadyTimestampNs = 12345;
        snap.isPlaying = true;
        snap.dawTimeValid = true;

        MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(snap));
        MD_EXPECT_EQ(snap.dawTimeSec, 0.0);
        MD_EXPECT_EQ(snap.bpm, 0.0);
        MD_EXPECT_EQ(snap.steadyTimestampNs, 0u);
        MD_EXPECT_TRUE(!snap.isPlaying);
        MD_EXPECT_TRUE(!snap.dawTimeValid);

        const PlayheadSnapshot gen5 = makeCorrelatedSnapshot(5);
        MD_EXPECT_TRUE(ring.pushBlock(nullptr, 0, 0, gen5));
        MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(snap));
        uint64_t parsedGen = 0;
        MD_EXPECT_TRUE(verifyCorrelatedSnapshot(snap, parsedGen));
        MD_EXPECT_EQ(parsedGen, 5u);

        ring.reset();
        MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(snap));
        MD_EXPECT_EQ(snap.dawTimeSec, 0.0);
        MD_EXPECT_EQ(snap.bpm, 0.0);
        MD_EXPECT_EQ(snap.steadyTimestampNs, 0u);
        MD_EXPECT_TRUE(!snap.isPlaying);
        MD_EXPECT_TRUE(!snap.dawTimeValid);
    }

    // 2. Boundary values (0.0, -0.0, DBL_MAX, UINT64_MAX) and overflow-path playhead updates
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 256);

        PlayheadSnapshot boundary{};
        boundary.dawTimeSec = -0.0;
        boundary.bpm = std::numeric_limits<double>::max();
        boundary.steadyTimestampNs = std::numeric_limits<uint64_t>::max();
        boundary.isPlaying = true;
        boundary.dawTimeValid = false;

        MD_EXPECT_TRUE(ring.pushBlock(nullptr, 0, 0, boundary));
        PlayheadSnapshot out{};
        MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(out));
        MD_EXPECT_TRUE(std::signbit(out.dawTimeSec));
        MD_EXPECT_EQ(out.bpm, std::numeric_limits<double>::max());
        MD_EXPECT_EQ(out.steadyTimestampNs, std::numeric_limits<uint64_t>::max());
        MD_EXPECT_TRUE(out.isPlaying);
        MD_EXPECT_TRUE(!out.dawTimeValid);

        // Ring overflow path must still publish valid playhead snapshot
        std::array<float, 512> overflowL{};
        const float* ptrs[1] = {overflowL.data()};
        const PlayheadSnapshot gen77 = makeCorrelatedSnapshot(77);
        MD_EXPECT_TRUE(!ring.pushBlock(ptrs, 1, 512, gen77));
        MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(out));
        uint64_t parsedGen = 0;
        MD_EXPECT_TRUE(verifyCorrelatedSnapshot(out, parsedGen));
        MD_EXPECT_EQ(parsedGen, 77u);
    }

    // 3. Sequence counter wraparound across UINT64_MAX under concurrent SPSC execution
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 512);

        // Start 2 updates below UINT64_MAX (even -> odd -> even wrap to 0 -> 1 -> 2...)
        const uint64_t nearMaxEven = std::numeric_limits<uint64_t>::max() - 3u;
        MD_EXPECT_TRUE((nearMaxEven & 1u) == 0u);
        PlayheadSeqlockTestAccess::setSequence(ring, nearMaxEven);
        MD_EXPECT_TRUE(ring.pushBlock(nullptr, 0, 0, makeCorrelatedSnapshot(1)));

        constexpr uint64_t kWrapIterations = 100000;
        std::atomic<bool> go{false};
        std::atomic<bool> writerDone{false};
        std::atomic<uint64_t> tornCount{0};
        std::atomic<uint64_t> successCount{0};

        std::thread reader([&] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            uint64_t lastGen = 0;
            for (;;) {
                PlayheadSnapshot snap{};
                if (ring.tryReadLatestPlayhead(snap)) {
                    uint64_t g = 0;
                    if (!verifyCorrelatedSnapshot(snap, g) || g < lastGen) {
                        tornCount.fetch_add(1u, std::memory_order_relaxed);
                    } else {
                        lastGen = g;
                        successCount.fetch_add(1u, std::memory_order_relaxed);
                    }
                    if (writerDone.load(std::memory_order_acquire) && g == kWrapIterations) {
                        break;
                    }
                }
            }
        });

        std::thread writer([&] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (uint64_t gen = 2; gen <= kWrapIterations; ++gen) {
                (void)ring.pushBlock(nullptr, 0, 0, makeCorrelatedSnapshot(gen));
            }
            writerDone.store(true, std::memory_order_release);
        });

        go.store(true, std::memory_order_release);
        writer.join();
        reader.join();

        MD_EXPECT_EQ(tornCount.load(), 0u);
        MD_EXPECT_TRUE(successCount.load() > 0u);
        const uint64_t finalSeq = PlayheadSeqlockTestAccess::sequence(ring);
        MD_EXPECT_TRUE((finalSeq & 1u) == 0u);
    }

    // 4. Genuine high-contention concurrent writer/reader stress test with audio + zero allocations
    {
        SpscAudioRingBuffer ring;
        ring.allocate(2, 4096);
        MD_EXPECT_TRUE(ring.pushBlock(nullptr, 0, 0, makeCorrelatedSnapshot(0)));

        constexpr uint64_t kStressIterations = 400000;
        std::atomic<bool> startFlag{false};
        std::atomic<bool> writerFinished{false};
        std::atomic<uint64_t> tornReads{0};
        std::atomic<uint64_t> nonMonotonicReads{0};
        std::atomic<uint64_t> validReads{0};
        std::atomic<uint64_t> retries{0};
        std::atomic<uint64_t> writerAllocs{0};

        std::thread reader([&] {
            std::array<float, 128> outL{};
            std::array<float, 128> outR{};
            float* outPtrs[2] = {outL.data(), outR.data()};

            while (!startFlag.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }

            uint64_t lastGen = 0;
            for (;;) {
                (void)ring.popBlock(outPtrs, 2, 128);

                PlayheadSnapshot snap{};
                if (!ring.tryReadLatestPlayhead(snap)) {
                    retries.fetch_add(1u, std::memory_order_relaxed);
                    continue;
                }

                uint64_t gen = 0;
                if (!verifyCorrelatedSnapshot(snap, gen)) {
                    tornReads.fetch_add(1u, std::memory_order_relaxed);
                    continue;
                }
                if (gen < lastGen) {
                    nonMonotonicReads.fetch_add(1u, std::memory_order_relaxed);
                }
                lastGen = gen;
                validReads.fetch_add(1u, std::memory_order_relaxed);

                if (writerFinished.load(std::memory_order_acquire) && gen == kStressIterations) {
                    break;
                }
            }
        });

        std::thread writer([&] {
            std::array<float, 32> inL{};
            std::array<float, 32> inR{};
            inL.fill(0.125f);
            inR.fill(-0.125f);
            const float* inPtrs[2] = {inL.data(), inR.data()};

            while (!startFlag.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }

            std::size_t allocCount = 0;
            {
                md::test::AllocationGuard guard;
                for (uint64_t gen = 1; gen <= kStressIterations; ++gen) {
                    const PlayheadSnapshot ph = makeCorrelatedSnapshot(gen);
                    if ((gen & 31u) == 0u) {
                        (void)ring.pushBlock(inPtrs, 2, 32, ph);
                    } else {
                        (void)ring.pushBlock(nullptr, 0, 0, ph);
                    }
                }
                allocCount = guard.count();
            }
            writerAllocs.store(allocCount, std::memory_order_release);
            writerFinished.store(true, std::memory_order_release);
        });

        startFlag.store(true, std::memory_order_release);
        writer.join();
        reader.join();

        MD_EXPECT_EQ(tornReads.load(), 0u);
        MD_EXPECT_EQ(nonMonotonicReads.load(), 0u);
        MD_EXPECT_EQ(writerAllocs.load(), 0u);
        MD_EXPECT_TRUE(validReads.load() > 0u);

        PlayheadSnapshot finalSnap{};
        MD_EXPECT_TRUE(ring.tryReadLatestPlayhead(finalSnap));
        uint64_t finalGen = 0;
        MD_EXPECT_TRUE(verifyCorrelatedSnapshot(finalSnap, finalGen));
        MD_EXPECT_EQ(finalGen, kStressIterations);
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_playhead_snapshot\n";
        return 0;
    }
    return 1;
}
