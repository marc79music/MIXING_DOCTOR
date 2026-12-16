#define MD_ENABLE_ALLOC_HOOK
#include "dsp/IntegratedLoudness.hpp"
#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <numbers>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string makeTempDir(const char* tag) {
    const std::string p = "/tmp/md_step2_" + std::to_string(static_cast<unsigned long>(::getpid())) +
                          "_" + tag;
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    return p;
}

template <typename Pred>
bool waitUntil(Pred&& pred, int timeoutMs = 4000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return pred();
}

void generateStereoSine(double sampleRate,
                        double freqHz,
                        double ampL,
                        double ampR,
                        std::size_t totalFrames,
                        std::size_t startFrame,
                        std::vector<float>& outL,
                        std::vector<float>& outR) {
    outL.resize(totalFrames);
    outR.resize(totalFrames);
    const double twoPiOverSr = 2.0 * std::numbers::pi / sampleRate;
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double ph = twoPiOverSr * freqHz * static_cast<double>(startFrame + i);
        const double s = std::sin(ph);
        outL[i] = static_cast<float>(ampL * s);
        outR[i] = static_cast<float>(ampR * s);
    }
}

template <typename SampleT>
bool buffersBitIdentical(const std::vector<SampleT>& ref,
                         const std::vector<SampleT>& actual) noexcept {
    if (ref.size() != actual.size()) {
        return false;
    }
    return ref.empty() || std::memcmp(ref.data(), actual.data(), ref.size() * sizeof(SampleT)) == 0;
}

template <typename RuntimeT>
void feedPlayingFloatBlocks(RuntimeT& rt,
                            double sampleRate,
                            const std::vector<float>& l,
                            const std::vector<float>& r,
                            std::size_t numChannels,
                            std::size_t blockSize,
                            double startDawSec = 0.0,
                            bool isBypassed = false,
                            bool verifyNoAllocAndBitExact = true) {
    const std::size_t total = l.size();
    std::size_t pos = 0;
    while (pos < total) {
        const std::size_t n = std::min(blockSize, total - pos);
        std::vector<float> bufL(l.begin() + static_cast<std::ptrdiff_t>(pos),
                                l.begin() + static_cast<std::ptrdiff_t>(pos + n));
        std::vector<float> bufR(r.begin() + static_cast<std::ptrdiff_t>(pos),
                                r.begin() + static_cast<std::ptrdiff_t>(pos + n));
        std::vector<float> refL;
        std::vector<float> refR;
        if (verifyNoAllocAndBitExact) {
            refL = bufL;
            refR = bufR;
        }
        const float* ptrs[2] = {bufL.data(), (numChannels > 1) ? bufR.data() : nullptr};
        md::PlayheadSnapshot ph{};
        ph.isPlaying = true;
        ph.dawTimeValid = true;
        ph.dawTimeSec = startDawSec + static_cast<double>(pos) / sampleRate;
        ph.bpm = 120.0;

        if (verifyNoAllocAndBitExact) {
            md::test::AllocationGuard guard;
            rt.tapAudioFloat(ptrs, numChannels, n, ph, isBypassed);
            MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
            MD_EXPECT_TRUE(buffersBitIdentical(refL, bufL));
            MD_EXPECT_TRUE(buffersBitIdentical(refR, bufR));
        } else {
            rt.tapAudioFloat(ptrs, numChannels, n, ph, isBypassed);
        }
        pos += n;
    }
}

template <typename RuntimeT>
void testEngineWiringAndStatuses() {
    // 1. Unprepared defaults -> InvalidConfiguration
    {
        RuntimeT rt;
        const auto s0 = rt.snapshot();
        MD_EXPECT_TRUE(s0.loudness.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!s0.loudness.formatSupported);
        MD_EXPECT_TRUE(std::isinf(s0.loudness.integratedLufs) && s0.loudness.integratedLufs < 0.0);
    }

    // 2. Unsupported sample rates and channel counts -> InvalidConfiguration
    {
        RuntimeT rt;
        rt.prepare(22050.0, 2, 512);
        MD_EXPECT_TRUE(rt.snapshot().loudness.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!rt.snapshot().loudness.formatSupported);

        rt.prepare(48000.0, 0, 512);
        MD_EXPECT_TRUE(rt.snapshot().loudness.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!rt.snapshot().loudness.formatSupported);

        rt.prepare(48000.0, 6, 512);
        MD_EXPECT_TRUE(rt.snapshot().loudness.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!rt.snapshot().loudness.formatSupported);
        rt.release();
    }

    // 3. NoMeasurementYet -> SilenceOrBelowGate -> Valid -> NonFinite sanitization -> CapacityExceeded
    {
        RuntimeT rt;
        rt.prepare(48000.0, 2, 512);

        // Freshly prepared: NoMeasurementYet
        MD_EXPECT_TRUE(rt.snapshot().loudness.status == md::dsp::MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_TRUE(rt.snapshot().loudness.formatSupported);

        // Less than 400 ms (0.25 s): still NoMeasurementYet
        std::vector<float> l, r;
        generateStereoSine(48000.0, 997.0, 0.1, 0.1, 12000, 0, l, r);
        feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.0);
        MD_EXPECT_TRUE(rt.snapshot().loudness.status == md::dsp::MeasurementStatus::NoMeasurementYet);

        // Reset, feed 0.6 s of silence -> SilenceOrBelowGate
        rt.resetLoudnessMeasurement();
        std::vector<float> silL(28800, 0.0f);
        std::vector<float> silR(28800, 0.0f);
        feedPlayingFloatBlocks(rt, 48000.0, silL, silR, 2, 512, 0.0);
        auto snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::SilenceOrBelowGate);
        MD_EXPECT_TRUE(std::isinf(snap.loudness.integratedLufs));

        // Reset, feed 1.2 s of 997 Hz @ 0.1 amplitude -> Valid
        rt.resetLoudnessMeasurement();
        generateStereoSine(48000.0, 997.0, 0.1, 0.1, 57600, 0, l, r);
        feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.0);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);
        MD_EXPECT_TRUE(std::isfinite(snap.loudness.integratedLufs));
        MD_EXPECT_TRUE(snap.loudness.absGatedBlockCount > 0u);
        MD_EXPECT_TRUE(snap.loudness.relGatedBlockCount > 0u);

        // Non-finite samples injected -> safely sanitized, finite result maintained
        std::vector<float> badL(4096, 0.1f);
        std::vector<float> badR(4096, 0.1f);
        badL[10] = std::numeric_limits<float>::quiet_NaN();
        badR[20] = std::numeric_limits<float>::infinity();
        feedPlayingFloatBlocks(rt, 48000.0, badL, badR, 2, 512, 1.2);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.nonFiniteSampleCount >= 2u);
        MD_EXPECT_TRUE(std::isfinite(snap.loudness.integratedLufs));

        // CapacityExceeded test via tight block cap
        rt.release();
        rt.setLoudnessMaxExactBlocks(8u);
        rt.prepare(48000.0, 2, 512);
        generateStereoSine(48000.0, 997.0, 0.15, 0.15, 72000, 0, l, r); // 1.5 s -> > 8 blocks
        feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.0);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.capacityExceeded);
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::CapacityExceeded);
        rt.release();
    }
}

template <typename RuntimeT>
void testMathematicalParityFloatAndDouble() {
    // Compare runtime LUFS-I bit-for-bit against standalone Step 1 IntegratedLoudness
    // across irregular buffer sizes, mono & stereo, float & double, bypass & pause exclusions.
    const std::array<std::size_t, 8> irregularSizes{1, 17, 64, 128, 193, 512, 1024, 2048};

    for (std::size_t ch : {std::size_t{1}, std::size_t{2}}) {
        // Float test
        {
            const double sr = 48000.0;
            const std::size_t totalFrames = 96000; // 2.0 s
            std::vector<float> l, r;
            generateStereoSine(sr, 997.0, 0.18, 0.12, totalFrames, 0, l, r);
            // Add second section (-30 dB lower) to exercise relative gating & partial hops
            for (std::size_t i = totalFrames / 2; i < totalFrames; ++i) {
                l[i] *= 0.0316227766f;
                r[i] *= 0.0316227766f;
            }

            md::dsp::IntegratedLoudness refEngine;
            MD_EXPECT_TRUE(refEngine.prepare(sr, ch));

            RuntimeT rt;
            rt.prepare(sr, ch, 2048);

            std::size_t pos = 0;
            std::size_t idx = 0;
            double dawSec = 0.0;
            while (pos < totalFrames) {
                const std::size_t blk = std::min(irregularSizes[idx % irregularSizes.size()],
                                                 totalFrames - pos);
                ++idx;

                std::vector<float> bL(l.begin() + static_cast<std::ptrdiff_t>(pos),
                                      l.begin() + static_cast<std::ptrdiff_t>(pos + blk));
                std::vector<float> bR(r.begin() + static_cast<std::ptrdiff_t>(pos),
                                      r.begin() + static_cast<std::ptrdiff_t>(pos + blk));
                const float* ptrs[2] = {bL.data(), (ch > 1) ? bR.data() : nullptr};
                md::PlayheadSnapshot ph{};
                ph.isPlaying = true;
                ph.dawTimeValid = true;
                ph.dawTimeSec = dawSec;

                {
                    md::test::AllocationGuard guard;
                    rt.tapAudioFloat(ptrs, ch, blk, ph, false);
                    MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
                }
                refEngine.processBlock(ptrs, blk, ch);

                pos += blk;
                dawSec += static_cast<double>(blk) / sr;
            }

            // Inject bypassed & paused blocks containing loud audio; MUST NOT change LUFS-I!
            std::vector<float> loudL(48000, 0.9f);
            std::vector<float> loudR(48000, 0.9f);
            feedPlayingFloatBlocks(rt, sr, loudL, loudR, ch, 512, dawSec, /*isBypassed=*/true);
            {
                const float* ptrs[2] = {loudL.data(), (ch > 1) ? loudR.data() : nullptr};
                md::PlayheadSnapshot phPaused{};
                phPaused.isPlaying = false;
                phPaused.dawTimeValid = true;
                phPaused.dawTimeSec = dawSec + 1.0;
                md::test::AllocationGuard guard;
                rt.tapAudioFloat(ptrs, ch, 2048, phPaused, false);
                MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
            }

            const auto rtSnap = rt.snapshot().loudness;
            const auto refRes = refEngine.getResult();
            MD_EXPECT_TRUE(rtSnap.status == md::dsp::MeasurementStatus::Valid);
            MD_EXPECT_TRUE(refRes.status == md::dsp::MeasurementStatus::Valid);
            MD_EXPECT_NEAR(rtSnap.integratedLufs, refRes.integratedLufs, 1e-6);
            MD_EXPECT_EQ(rtSnap.totalBlocks400ms, refRes.totalBlocks400ms);
            MD_EXPECT_EQ(rtSnap.absGatedBlockCount, refRes.absGatedBlockCount);
            MD_EXPECT_EQ(rtSnap.relGatedBlockCount, refRes.relGatedBlockCount);
            rt.release();
        }

        // Double precision callback parity (including >512 chunked callbacks!)
        {
            const double sr = 48000.0;
            const std::size_t totalFrames = 72000; // 1.5 s
            std::vector<double> dL(totalFrames);
            std::vector<double> dR(totalFrames);
            for (std::size_t i = 0; i < totalFrames; ++i) {
                const double ph = 2.0 * std::numbers::pi * 1000.0 * static_cast<double>(i) / sr;
                dL[i] = 0.2 * std::sin(ph);
                dR[i] = 0.2 * std::sin(ph);
            }

            md::dsp::IntegratedLoudness refEngine;
            MD_EXPECT_TRUE(refEngine.prepare(sr, ch));

            RuntimeT rt;
            rt.prepare(sr, ch, 2048);

            const std::array<std::size_t, 5> dblSizes{123, 512, 777, 1500, 2048};
            std::size_t pos = 0;
            std::size_t idx = 0;
            while (pos < totalFrames) {
                const std::size_t blk = std::min(dblSizes[idx % dblSizes.size()],
                                                 totalFrames - pos);
                ++idx;
                std::vector<double> bL(dL.begin() + static_cast<std::ptrdiff_t>(pos),
                                       dL.begin() + static_cast<std::ptrdiff_t>(pos + blk));
                std::vector<double> bR(dR.begin() + static_cast<std::ptrdiff_t>(pos),
                                       dR.begin() + static_cast<std::ptrdiff_t>(pos + blk));
                std::vector<double> refL = bL;
                std::vector<double> refR = bR;

                const double* ptrs[2] = {bL.data(), (ch > 1) ? bR.data() : nullptr};
                md::PlayheadSnapshot ph{};
                ph.isPlaying = true;
                ph.dawTimeValid = true;
                ph.dawTimeSec = static_cast<double>(pos) / sr;

                {
                    md::test::AllocationGuard guard;
                    rt.tapAudioDouble(ptrs, ch, blk, ph, false);
                    MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
                }
                MD_EXPECT_TRUE(buffersBitIdentical(refL, bL));
                MD_EXPECT_TRUE(buffersBitIdentical(refR, bR));
                refEngine.processBlock(ptrs, blk, ch);
                pos += blk;
            }

            const auto rtSnap = rt.snapshot().loudness;
            const auto refRes = refEngine.getResult();
            MD_EXPECT_TRUE(rtSnap.status == md::dsp::MeasurementStatus::Valid);
            MD_EXPECT_NEAR(rtSnap.integratedLufs, refRes.integratedLufs, 1e-4);
            rt.release();
        }
    }
}

void testTrackMultiInstanceIsolationAndMasterIndependence() {
    const std::string sockDir = makeTempDir("iso");

    md::MasterRuntime master;
    MD_EXPECT_EQ(master.start(1, sockDir), md::TransportBindStatus::Ok);
    master.prepare(48000.0, 2, 512);

    // 1. MASTER with 0 TRACKs connected still measures its own bus independently
    {
        std::vector<float> mL, mR;
        generateStereoSine(48000.0, 997.0, 0.08, 0.08, 57600, 0, mL, mR);
        feedPlayingFloatBlocks(master, 48000.0, mL, mR, 2, 512, 0.0);

        md::dsp::IntegratedLoudness masterRef;
        MD_EXPECT_TRUE(masterRef.prepare(48000.0, 2));
        const float* mPtrs[2] = {mL.data(), mR.data()};
        masterRef.processBlock(mPtrs, mL.size(), 2);

        MD_EXPECT_TRUE(waitUntil([&] {
            const auto s = master.snapshot().loudness;
            return s.status == md::dsp::MeasurementStatus::Valid &&
                   s.totalSamplesProcessed >= 57600u;
        }));
        MD_EXPECT_NEAR(master.snapshot().loudness.integratedLufs,
                       masterRef.getIntegratedLoudness(),
                       1e-4);
    }

    // 2. 16 simultaneous TRACK instances with varying levels/rates/resets
    constexpr std::size_t kNumTracks = 16;
    std::vector<std::unique_ptr<md::TrackRuntime>> tracks(kNumTracks);
    std::vector<double> expectedLufs(kNumTracks, 0.0);
    const std::array<double, 3> rates{44100.0, 48000.0, 96000.0};

    for (std::size_t i = 0; i < kNumTracks; ++i) {
        tracks[i] = std::make_unique<md::TrackRuntime>();
        const double sr = rates[i % rates.size()];
        const double amp = 0.03 * std::pow(1.22, static_cast<double>(i));
        const std::size_t frames = static_cast<std::size_t>(std::llround(sr * 1.2));

        tracks[i]->setTrackMetadata("Track_" + std::to_string(i), true, 0xFF336699u, true);
        tracks[i]->prepare(sr, 2, 512);
        tracks[i]->start(1, sockDir);

        std::vector<float> tL, tR;
        generateStereoSine(sr, 997.0, amp, amp, frames, 0, tL, tR);
        md::dsp::IntegratedLoudness ref;
        MD_EXPECT_TRUE(ref.prepare(sr, 2));
        const float* ptrs[2] = {tL.data(), tR.data()};
        ref.processBlock(ptrs, frames, 2);
        expectedLufs[i] = ref.getIntegratedLoudness();

        feedPlayingFloatBlocks(*tracks[i], sr, tL, tR, 2, 512, 0.0);
    }

    // Master bus now reset to silent input while 16 loud TRACKs are connected!
    master.resetLoudnessMeasurement();
    {
        std::vector<float> sil(48000, 0.0f);
        feedPlayingFloatBlocks(master, 48000.0, sil, sil, 2, 512, 2.0);
    }

    for (std::size_t i = 0; i < kNumTracks; ++i) {
        const double sr = rates[i % rates.size()];
        const uint64_t expectedFrames = static_cast<uint64_t>(std::llround(sr * 1.2));
        MD_EXPECT_TRUE(waitUntil([&] {
            const auto snap = tracks[i]->snapshot();
            return snap.connectionState == md::ClientConnectionState::Connected &&
                   snap.loudness.status == md::dsp::MeasurementStatus::Valid &&
                   snap.loudness.totalSamplesProcessed >= expectedFrames;
        }));
        const auto snap = tracks[i]->snapshot();
        MD_EXPECT_NEAR(snap.loudness.integratedLufs, expectedLufs[i], 1e-4);
    }

    // Verify Master still sees SILENCE on its own bus despite 16 active loud tracks!
    MD_EXPECT_TRUE(waitUntil([&] {
        const auto ms = master.snapshot();
        return ms.session.tracks.size() == kNumTracks &&
               ms.loudness.status == md::dsp::MeasurementStatus::SilenceOrBelowGate;
    }));
    MD_EXPECT_TRUE(master.snapshot().loudness.status == md::dsp::MeasurementStatus::SilenceOrBelowGate);

    // Staggered reset on even-numbered tracks leaves odd-numbered tracks intact
    for (std::size_t i = 0; i < kNumTracks; i += 2) {
        tracks[i]->resetLoudnessMeasurement();
    }
    for (std::size_t i = 0; i < kNumTracks; ++i) {
        const auto snap = tracks[i]->snapshot();
        if (i % 2 == 0) {
            MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::NoMeasurementYet);
            MD_EXPECT_EQ(snap.loudness.totalSamplesProcessed, static_cast<uint64_t>(0));
        } else {
            MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);
            MD_EXPECT_NEAR(snap.loudness.integratedLufs, expectedLufs[i], 1e-4);
        }
    }

    for (auto& t : tracks) {
        t->release();
        t->stop();
    }
    master.release();
    master.stop();

    // 3. MASTER independence when IPC bind fails (GroupConflict or unwritable dir)
    {
        md::MasterRuntime ownerMaster;
        MD_EXPECT_EQ(ownerMaster.start(2, sockDir), md::TransportBindStatus::Ok);

        md::MasterRuntime standaloneMaster;
        MD_EXPECT_EQ(standaloneMaster.start(2, sockDir), md::TransportBindStatus::GroupConflict);
        standaloneMaster.prepare(48000.0, 2, 512);

        std::vector<float> mL, mR;
        generateStereoSine(48000.0, 997.0, 0.25, 0.25, 57600, 0, mL, mR);
        feedPlayingFloatBlocks(standaloneMaster, 48000.0, mL, mR, 2, 512, 0.0);

        MD_EXPECT_TRUE(waitUntil([&] {
            const auto s = standaloneMaster.snapshot().loudness;
            return s.status == md::dsp::MeasurementStatus::Valid &&
                   s.totalSamplesProcessed >= 57600u;
        }));
        MD_EXPECT_TRUE(std::isfinite(standaloneMaster.snapshot().loudness.integratedLufs));
        MD_EXPECT_TRUE(!standaloneMaster.snapshot().serverStarted);

        standaloneMaster.release();
        standaloneMaster.stop();
        ownerMaster.stop();
    }
}

void testOverflowGapAndResetRecovery() {
    md::TrackRuntime rt;
    rt.prepare(48000.0, 2, 512); // ring capacity = 131072 frames

    // Do NOT call snapshot() while pushing 200,000 frames in 512-frame blocks (worker isn't running yet)
    std::vector<float> l, r;
    generateStereoSine(48000.0, 997.0, 0.2, 0.2, 512, 0, l, r);
    const float* ptrs[2] = {l.data(), r.data()};
    double dawSec = 0.0;
    for (int i = 0; i < 400; ++i) { // 400 * 512 = 204,800 frames > 131,072 capacity
        md::PlayheadSnapshot ph{};
        ph.isPlaying = true;
        ph.dawTimeValid = true;
        ph.dawTimeSec = dawSec;
        md::test::AllocationGuard guard;
        rt.tapAudioFloat(ptrs, 2, 512, ph, false);
        MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
        dawSec += 512.0 / 48000.0;
    }

    auto snap = rt.snapshot();
    MD_EXPECT_TRUE(snap.loudness.queueDroppedSamples > 0u);
    MD_EXPECT_TRUE(snap.loudness.activeQueueDroppedSamples > 0u);
    MD_EXPECT_TRUE(snap.loudness.analysisGapDetected);

    // Push post-overflow block; discontinuityAfterOverflow must latch without corrupting DSP
    feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, dawSec);
    snap = rt.snapshot();
    MD_EXPECT_TRUE(snap.loudness.analysisGapDetected);
    MD_EXPECT_TRUE(std::isfinite(snap.loudness.integratedLufs));

    // Reset clears session gap + drop delta and returns clean measurement
    rt.resetLoudnessMeasurement();
    snap = rt.snapshot();
    MD_EXPECT_TRUE(!snap.loudness.analysisGapDetected);
    MD_EXPECT_EQ(snap.loudness.queueDroppedSamples, static_cast<uint64_t>(0));
    MD_EXPECT_EQ(snap.loudness.discontinuityCount, static_cast<uint64_t>(0));
    MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::NoMeasurementYet);

    std::vector<float> cleanL, cleanR;
    generateStereoSine(48000.0, 997.0, 0.2, 0.2, 57600, 0, cleanL, cleanR);
    feedPlayingFloatBlocks(rt, 48000.0, cleanL, cleanR, 2, 512, 0.0);
    snap = rt.snapshot();
    MD_EXPECT_TRUE(!snap.loudness.analysisGapDetected);
    MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);

    rt.release();
}

void testLifecycleTransportLoopSeekMismatchAndConcurrency() {
    // 1. Play -> Stop -> Resume & DAW Seek / Loop discontinuity detection
    {
        md::MasterRuntime rt;
        rt.prepare(48000.0, 2, 512);

        std::vector<float> seg;
        std::vector<float> segR;
        generateStereoSine(48000.0, 997.0, 0.15, 0.15, 48000, 0, seg, segR);

        // Segment 1: 0.0s .. 1.0s
        feedPlayingFloatBlocks(rt, 48000.0, seg, segR, 2, 512, 0.0);
        auto snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);
        const uint64_t discBefore = snap.loudness.discontinuityCount;

        // Pause block (isPlaying=false) then Resume at 1.5s -> triggers discontinuity reset
        {
            std::vector<float> zeros(512, 0.0f);
            const float* zPtrs[2] = {zeros.data(), zeros.data()};
            md::PlayheadSnapshot phPause{};
            phPause.isPlaying = false;
            phPause.dawTimeValid = true;
            phPause.dawTimeSec = 1.0;
            rt.tapAudioFloat(zPtrs, 2, 512, phPause, false);
        }
        feedPlayingFloatBlocks(rt, 48000.0, seg, segR, 2, 512, 1.5);
        snap = rt.snapshot();
        MD_EXPECT_EQ(snap.loudness.discontinuityCount, discBefore + 1u);

        // Seek forward (+10.0 s jump) while playing
        feedPlayingFloatBlocks(rt, 48000.0, seg, segR, 2, 512, 12.5);
        snap = rt.snapshot();
        MD_EXPECT_EQ(snap.loudness.discontinuityCount, discBefore + 2u);

        // Loop backward (dawTime jumps from 13.5 s back to 0.0 s)
        feedPlayingFloatBlocks(rt, 48000.0, seg, segR, 2, 512, 0.0);
        snap = rt.snapshot();
        MD_EXPECT_EQ(snap.loudness.discontinuityCount, discBefore + 3u);

        // Sample rate change re-prepares cleanly and matches 48 kHz LUFS
        const double lufs48 = snap.loudness.integratedLufs;
        rt.prepare(96000.0, 2, 512);
        std::vector<float> seg96L, seg96R;
        generateStereoSine(96000.0, 997.0, 0.15, 0.15, 96000, 0, seg96L, seg96R);
        feedPlayingFloatBlocks(rt, 96000.0, seg96L, seg96R, 2, 512, 0.0);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);
        MD_EXPECT_NEAR(snap.loudness.integratedLufs, lufs48, 0.05);

        // Channel mismatch mid-stream -> InvalidConfiguration without crash
        std::vector<float> ch3L(512, 0.1f), ch3R(512, 0.1f), ch3C(512, 0.1f);
        const float* badPtrs[3] = {ch3L.data(), ch3R.data(), ch3C.data()};
        md::PlayheadSnapshot phBad{};
        phBad.isPlaying = true;
        phBad.dawTimeValid = true;
        phBad.dawTimeSec = 1.0;
        rt.tapAudioFloat(badPtrs, 3, 512, phBad, false);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!snap.loudness.formatSupported);

        rt.release();
    }

    // 2. Concurrent audio + worker + UI snapshots + resetLoudnessMeasurement + start/stop stress (TSan!)
    {
        const std::string sockDir = makeTempDir("conc");
        md::MasterRuntime master;
        MD_EXPECT_EQ(master.start(1, sockDir), md::TransportBindStatus::Ok);
        master.prepare(48000.0, 2, 512);

        md::TrackRuntime track;
        track.prepare(48000.0, 2, 512);
        track.start(1, sockDir);

        std::atomic<bool> stopStress{false};
        std::thread audioThread([&] {
            std::vector<float> l, r;
            generateStereoSine(48000.0, 997.0, 0.2, 0.2, 256, 0, l, r);
            const float* ptrs[2] = {l.data(), r.data()};
            double dawSec = 0.0;
            while (!stopStress.load(std::memory_order_acquire)) {
                md::PlayheadSnapshot ph{};
                ph.isPlaying = true;
                ph.dawTimeValid = true;
                ph.dawTimeSec = dawSec;
                track.tapAudioFloat(ptrs, 2, 256, ph, false);
                master.tapAudioFloat(ptrs, 2, 256, ph, false);
                dawSec += 256.0 / 48000.0;
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        });

        std::thread uiAndResetThread([&] {
            for (int i = 0; i < 60 && !stopStress.load(std::memory_order_acquire); ++i) {
                const auto ts = track.snapshot();
                const auto ms = master.snapshot();
                (void)ts.loudness.integratedLufs;
                (void)ms.loudness.integratedLufs;
                if (i % 15 == 10) {
                    track.resetLoudnessMeasurement();
                    master.resetLoudnessMeasurement();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(320));
        stopStress.store(true, std::memory_order_release);
        audioThread.join();
        uiAndResetThread.join();

        track.release();
        track.stop();
        master.release();
        master.stop();
    }
}

} // namespace

int main() {
    std::cout << "[Step 2 Tests] Running Engine Wiring & Status Tests...\n";
    testEngineWiringAndStatuses<md::TrackRuntime>();
    testEngineWiringAndStatuses<md::MasterRuntime>();

    std::cout << "[Step 2 Tests] Running Mathematical Parity & Zero-Alloc Audio Tests...\n";
    testMathematicalParityFloatAndDouble<md::TrackRuntime>();
    testMathematicalParityFloatAndDouble<md::MasterRuntime>();

    std::cout << "[Step 2 Tests] Running TRACK Multi-Instance Isolation & MASTER Independence Tests...\n";
    testTrackMultiInstanceIsolationAndMasterIndependence();

    std::cout << "[Step 2 Tests] Running Queue Saturation / Overflow & Recovery Tests...\n";
    testOverflowGapAndResetRecovery();

    std::cout << "[Step 2 Tests] Running Lifecycle / Loop / Seek / Mismatch / Concurrency Tests...\n";
    testLifecycleTransportLoopSeekMismatchAndConcurrency();

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] All Step 2 LUFS-I integration tests passed.\n";
        return 0;
    }
    std::cerr << "[FAIL] Failures: " << md::test::gFailures << "\n";
    return 1;
}
