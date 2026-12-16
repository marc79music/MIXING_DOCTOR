#define MD_ENABLE_ALLOC_HOOK
#include "dsp/TruePeak.hpp"
#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string makeTempDir(const char* tag) {
    const std::string p = "/tmp/md_step3_" + std::to_string(static_cast<unsigned long>(::getpid())) +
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
                        double phaseRad,
                        std::size_t totalFrames,
                        std::size_t startFrame,
                        std::vector<float>& outL,
                        std::vector<float>& outR) {
    outL.resize(totalFrames);
    outR.resize(totalFrames);
    const double twoPiOverSr = 2.0 * std::numbers::pi / sampleRate;
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double ph = twoPiOverSr * freqHz * static_cast<double>(startFrame + i) + phaseRad;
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
        std::vector<float> refL, refR;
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
void testTruePeakStatusesAndDoublePrecision() {
    // 1. Unprepared -> InvalidConfiguration
    {
        RuntimeT rt;
        const auto s = rt.snapshot();
        MD_EXPECT_TRUE(s.truePeak.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!s.truePeak.formatSupported);
        MD_EXPECT_TRUE(std::isinf(s.truePeak.maxTruePeakDbtp));
    }

    // 2. Unsupported rate / channel counts -> InvalidConfiguration
    {
        RuntimeT rt;
        rt.prepare(22050.0, 2, 512);
        MD_EXPECT_TRUE(rt.snapshot().truePeak.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        rt.prepare(48000.0, 6, 512);
        MD_EXPECT_TRUE(rt.snapshot().truePeak.status == md::dsp::MeasurementStatus::InvalidConfiguration);
        rt.release();
    }

    // 3. NoMeasurementYet -> SilenceOrBelowGate (NO SIGNAL) -> Valid (with ISP) -> float32 vs double parity
    {
        RuntimeT rt;
        rt.prepare(48000.0, 2, 512);
        MD_EXPECT_TRUE(rt.snapshot().truePeak.status == md::dsp::MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_TRUE(rt.snapshot().truePeak.formatSupported);

        // Digital silence -> SilenceOrBelowGate (UI shows NO SIGNAL)
        std::vector<float> sil(4096, 0.0f);
        feedPlayingFloatBlocks(rt, 48000.0, sil, sil, 2, 512, 0.0);
        auto snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.truePeak.status == md::dsp::MeasurementStatus::SilenceOrBelowGate);
        MD_EXPECT_EQ(snap.truePeak.maxTruePeakLinear, 0.0);

        // Fs/4 @ +pi/4 on L, quiet 1 kHz on R, plus 100 ms of 997 Hz @ 0.2 to verify LUFS-I independence on reset
        rt.resetTruePeakMeasurement();
        std::vector<float> l, r;
        generateStereoSine(48000.0, 12000.0, 1.0, 0.25, std::numbers::pi / 4.0, 28800, 0, l, r);
        feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.0);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.truePeak.status == md::dsp::MeasurementStatus::Valid);
        MD_EXPECT_TRUE(snap.truePeak.maxTruePeakDbtp > 0.0 && snap.truePeak.maxTruePeakDbtp < 0.15);
        MD_EXPECT_TRUE(snap.truePeak.channelMaxTruePeakLinear[0] >
                       snap.truePeak.channelMaxTruePeakLinear[1] * 3.5);
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);

        // Compare directly against md::dsp::TruePeak in double
        std::vector<double> dl(l.size()), dr(r.size());
        for (std::size_t i = 0; i < l.size(); ++i) {
            dl[i] = std::sin(2.0 * std::numbers::pi * 12000.0 * static_cast<double>(i) / 48000.0 +
                             std::numbers::pi / 4.0);
            dr[i] = 0.25 * std::sin(2.0 * std::numbers::pi * 12000.0 * static_cast<double>(i) / 48000.0 +
                                    std::numbers::pi / 4.0);
        }
        md::dsp::TruePeak oracle;
        MD_EXPECT_TRUE(oracle.prepare(48000.0, 2));
        const double* dPtrs[2] = {dl.data(), dr.data()};
        oracle.processBlock(dPtrs, dl.size(), 2);
        MD_EXPECT_NEAR(snap.truePeak.maxTruePeakDbtp, oracle.getMaxTruePeakDbtp(), 1e-5);

        // Non-finite samples sanitized without poisoning True Peak or LUFS-I
        std::vector<float> badL(1024, 0.1f), badR(1024, 0.1f);
        badL[3] = std::numeric_limits<float>::quiet_NaN();
        badR[9] = std::numeric_limits<float>::infinity();
        feedPlayingFloatBlocks(rt, 48000.0, badL, badR, 2, 512, 0.6);
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.truePeak.nonFiniteSampleCount >= 2u);
        MD_EXPECT_TRUE(std::isfinite(snap.truePeak.maxTruePeakDbtp));
        MD_EXPECT_TRUE(std::isfinite(snap.loudness.integratedLufs));

        // 64-bit double callback path zero-alloc & bit-exact
        std::vector<double> dBufL(1024, 0.5), dBufR(1024, -0.5);
        const auto dRefL = dBufL;
        const auto dRefR = dBufR;
        const double* dcPtrs[2] = {dBufL.data(), dBufR.data()};
        md::PlayheadSnapshot ph{};
        ph.isPlaying = true;
        ph.dawTimeValid = true;
        ph.dawTimeSec = 0.7;
        {
            md::test::AllocationGuard guard;
            rt.tapAudioDouble(dcPtrs, 2, 1024, ph, false);
            MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
            MD_EXPECT_TRUE(buffersBitIdentical(dRefL, dBufL));
            MD_EXPECT_TRUE(buffersBitIdentical(dRefR, dBufR));
        }

        // Verify independent Reset: resetting True Peak does NOT reset LUFS-I;
        // resetting LUFS-I does NOT reset True Peak!
        const double lufsBefore = rt.snapshot().loudness.integratedLufs;
        MD_EXPECT_TRUE(std::isfinite(lufsBefore));
        rt.resetTruePeakMeasurement();
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.truePeak.status == md::dsp::MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_TRUE(std::isinf(snap.truePeak.maxTruePeakDbtp));
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::Valid);
        MD_EXPECT_NEAR(snap.loudness.integratedLufs, lufsBefore, 1e-12);

        // Feed fresh peak to True Peak, then reset LUFS-I only -> True Peak preserved!
        std::vector<float> burstL(24000, 0.0f), burstR(24000, 0.0f);
        burstL[100] = 0.6f;
        feedPlayingFloatBlocks(rt, 48000.0, burstL, burstR, 2, 512, 1.0);
        const double tpBefore = rt.snapshot().truePeak.maxTruePeakDbtp;
        MD_EXPECT_TRUE(std::isfinite(tpBefore));

        rt.resetLoudnessMeasurement();
        snap = rt.snapshot();
        MD_EXPECT_TRUE(snap.loudness.status == md::dsp::MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_TRUE(snap.truePeak.status == md::dsp::MeasurementStatus::Valid);
        MD_EXPECT_NEAR(snap.truePeak.maxTruePeakDbtp, tpBefore, 1e-12);

        rt.release();
    }
}

template <typename RuntimeT>
void testDiscontinuityGatingAndQueueOverflow() {
    RuntimeT rt;
    rt.prepare(48000.0, 2, 512);

    // Phase A: Play -6 dBFS tone -> establishes session max around -6 dBTP
    std::vector<float> l, r;
    generateStereoSine(48000.0, 997.0, 0.5, 0.5, 0.0, 24000, 0, l, r);
    feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.0);
    auto snap = rt.snapshot();
    const double peakAfterA = snap.truePeak.maxTruePeakDbtp;
    MD_EXPECT_TRUE(peakAfterA > -6.2 && peakAfterA < -5.8);

    // Phase B: Paused / Stopped + Bypassed loud 0.99 signals MUST BE IGNORED
    {
        std::vector<float> loud(2048, 0.99f);
        const float* ptrs[2] = {loud.data(), loud.data()};
        md::PlayheadSnapshot phStopped{};
        phStopped.isPlaying = false;
        phStopped.dawTimeValid = true;
        phStopped.dawTimeSec = 0.5;
        rt.tapAudioFloat(ptrs, 2, 2048, phStopped, false);

        md::PlayheadSnapshot phBypassed{};
        phBypassed.isPlaying = true;
        phBypassed.dawTimeValid = true;
        phBypassed.dawTimeSec = 0.6;
        rt.tapAudioFloat(ptrs, 2, 2048, phBypassed, true);
    }
    snap = rt.snapshot();
    MD_EXPECT_NEAR(snap.truePeak.maxTruePeakDbtp, peakAfterA, 1e-12);

    // Phase C: Resuming after pause triggers discontinuity boundary reset (preserves session max!)
    generateStereoSine(48000.0, 997.0, 0.25, 0.25, 0.0, 4096, 0, l, r);
    feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.7);
    snap = rt.snapshot();
    MD_EXPECT_TRUE(snap.truePeak.discontinuityCount >= 1u);
    MD_EXPECT_NEAR(snap.truePeak.maxTruePeakDbtp, peakAfterA, 1e-12);

    // Phase D: Backwards timeline loop / jump triggers discontinuity without crashing or erasing max
    feedPlayingFloatBlocks(rt, 48000.0, l, r, 2, 512, 0.1);
    snap = rt.snapshot();
    MD_EXPECT_TRUE(snap.truePeak.discontinuityCount >= 2u);
    MD_EXPECT_NEAR(snap.truePeak.maxTruePeakDbtp, peakAfterA, 1e-12);

    // Phase E: Forced queue overflow (> 2.0 s @ 48k without draining) sets ANALYSIS GAP while keeping max!
    std::vector<float> flood(4096, 0.125f);
    const float* floodPtrs[2] = {flood.data(), flood.data()};
    md::PlayheadSnapshot phFlood{};
    phFlood.isPlaying = true;
    phFlood.dawTimeValid = true;
    for (int i = 0; i < 40; ++i) { // 163,840 > 96,000 frame ring
        phFlood.dawTimeSec = 2.0 + static_cast<double>(i * 4096) / 48000.0;
        rt.tapAudioFloat(floodPtrs, 2, 4096, phFlood, false);
    }
    snap = rt.snapshot();
    MD_EXPECT_TRUE(snap.truePeak.analysisGapDetected);
    MD_EXPECT_TRUE(snap.truePeak.queueDroppedSamples > 0u);
    MD_EXPECT_NEAR(snap.truePeak.maxTruePeakDbtp, peakAfterA, 1e-12);

    // Explicit Reset clears ANALYSIS GAP and resets True Peak session
    rt.resetTruePeakMeasurement();
    snap = rt.snapshot();
    MD_EXPECT_TRUE(!snap.truePeak.analysisGapDetected);
    MD_EXPECT_EQ(snap.truePeak.queueDroppedSamples, static_cast<uint64_t>(0));
    MD_EXPECT_TRUE(snap.truePeak.status == md::dsp::MeasurementStatus::NoMeasurementYet);
    rt.release();
}

void testTrackIsolationAndMasterIndependence() {
    const std::string sockDir = makeTempDir("iso");

    md::MasterRuntime master;
    MD_EXPECT_TRUE(master.start(1, sockDir) == md::TransportBindStatus::Ok);
    master.prepare(48000.0, 2, 512);

    md::TrackRuntime trA, trB;
    trA.prepare(48000.0, 2, 512);
    trB.prepare(48000.0, 2, 512);
    trA.start(1, sockDir);
    trB.start(1, sockDir);

    MD_EXPECT_TRUE(waitUntil([&] {
        return master.snapshot().session.tracks.size() == 2u &&
               trA.snapshot().connectionState == md::ClientConnectionState::Connected &&
               trB.snapshot().connectionState == md::ClientConnectionState::Connected;
    }));

    // Track A = 0.8 (+pi/4 Fs/4), Track B = 0.1 (1 kHz), Master = 0.0 (digital silence)
    std::vector<float> aL, aR, bL, bR, mZero(28800, 0.0f);
    generateStereoSine(48000.0, 12000.0, 0.8, 0.8, std::numbers::pi / 4.0, 28800, 0, aL, aR);
    generateStereoSine(48000.0, 997.0, 0.1, 0.1, 0.0, 28800, 0, bL, bR);

    feedPlayingFloatBlocks(trA, 48000.0, aL, aR, 2, 512, 0.0, false, false);
    feedPlayingFloatBlocks(trB, 48000.0, bL, bR, 2, 512, 0.0, false, false);
    feedPlayingFloatBlocks(master, 48000.0, mZero, mZero, 2, 512, 0.0, false, false);

    MD_EXPECT_TRUE(waitUntil([&] {
        return trA.snapshot().truePeak.status == md::dsp::MeasurementStatus::Valid &&
               trB.snapshot().truePeak.status == md::dsp::MeasurementStatus::Valid &&
               master.snapshot().truePeak.status == md::dsp::MeasurementStatus::SilenceOrBelowGate;
    }));

    const auto sA = trA.snapshot();
    const auto sB = trB.snapshot();
    const auto sM = master.snapshot();
    MD_EXPECT_TRUE(sA.truePeak.maxTruePeakDbtp > -2.5 && sA.truePeak.maxTruePeakDbtp < -1.5);
    MD_EXPECT_TRUE(sB.truePeak.maxTruePeakDbtp > -20.5 && sB.truePeak.maxTruePeakDbtp < -19.5);
    // Master MUST NOT aggregate Track A or Track B true peak!
    MD_EXPECT_TRUE(sM.truePeak.status == md::dsp::MeasurementStatus::SilenceOrBelowGate);
    MD_EXPECT_EQ(sM.truePeak.maxTruePeakLinear, 0.0);

    // Master feeds its own Stereo Out signal while conflict master (IPC failed) ALSO works independently
    std::vector<float> mL, mR;
    generateStereoSine(48000.0, 12000.0, 0.5, 0.5, std::numbers::pi / 4.0, 28800, 0, mL, mR);
    feedPlayingFloatBlocks(master, 48000.0, mL, mR, 2, 512, 0.6, false, false);

    md::MasterRuntime conflictMaster;
    MD_EXPECT_TRUE(conflictMaster.start(1, sockDir) == md::TransportBindStatus::GroupConflict);
    conflictMaster.prepare(48000.0, 2, 512);
    feedPlayingFloatBlocks(conflictMaster, 48000.0, mL, mR, 2, 512, 0.0, false, false);

    MD_EXPECT_TRUE(waitUntil([&] {
        return master.snapshot().truePeak.status == md::dsp::MeasurementStatus::Valid &&
               conflictMaster.snapshot().truePeak.status == md::dsp::MeasurementStatus::Valid;
    }));
    MD_EXPECT_NEAR(master.snapshot().truePeak.maxTruePeakDbtp,
                   conflictMaster.snapshot().truePeak.maxTruePeakDbtp,
                   1e-5);

    // Resetting trA True Peak must not touch trB or Master
    const double bBefore = trB.snapshot().truePeak.maxTruePeakDbtp;
    const double mBefore = master.snapshot().truePeak.maxTruePeakDbtp;
    trA.resetTruePeakMeasurement();
    MD_EXPECT_TRUE(trA.snapshot().truePeak.status == md::dsp::MeasurementStatus::NoMeasurementYet);
    MD_EXPECT_NEAR(trB.snapshot().truePeak.maxTruePeakDbtp, bBefore, 1e-12);
    MD_EXPECT_NEAR(master.snapshot().truePeak.maxTruePeakDbtp, mBefore, 1e-12);

    conflictMaster.release();
    conflictMaster.stop();
    trA.release();
    trA.stop();
    trB.release();
    trB.stop();
    master.release();
    master.stop();
    std::error_code ec;
    std::filesystem::remove_all(sockDir, ec);
}

void testMultiInstance16Tracks() {
    const std::string sockDir = makeTempDir("16tr");
    md::MasterRuntime master;
    MD_EXPECT_TRUE(master.start(2, sockDir) == md::TransportBindStatus::Ok);
    master.prepare(48000.0, 2, 512);

    constexpr std::size_t kTracks = 16;
    std::vector<std::unique_ptr<md::TrackRuntime>> tracks;
    tracks.reserve(kTracks);
    for (std::size_t i = 0; i < kTracks; ++i) {
        auto tr = std::make_unique<md::TrackRuntime>();
        tr->prepare(48000.0, 2, 512);
        tr->start(2, sockDir);
        tracks.push_back(std::move(tr));
    }

    MD_EXPECT_TRUE(waitUntil([&] { return master.snapshot().session.tracks.size() == kTracks; }, 6000));

    for (std::size_t i = 0; i < kTracks; ++i) {
        const double amp = 0.05 + 0.05 * static_cast<double>(i);
        std::vector<float> l, r;
        generateStereoSine(48000.0, 997.0, amp, amp, 0.0, 24000, 0, l, r);
        feedPlayingFloatBlocks(*tracks[i], 48000.0, l, r, 2, 512, 0.0, false, false);
    }

    MD_EXPECT_TRUE(waitUntil([&] {
        for (const auto& tr : tracks) {
            if (tr->snapshot().truePeak.status != md::dsp::MeasurementStatus::Valid) {
                return false;
            }
        }
        return true;
    }, 5000));

    // Strictly monotonic True Peak across tracks matching distinct amplitudes
    for (std::size_t i = 1; i < kTracks; ++i) {
        MD_EXPECT_TRUE(tracks[i]->snapshot().truePeak.maxTruePeakDbtp >
                       tracks[i - 1]->snapshot().truePeak.maxTruePeakDbtp);
    }

    for (auto& tr : tracks) {
        tr->release();
        tr->stop();
    }
    master.release();
    master.stop();
    std::error_code ec;
    std::filesystem::remove_all(sockDir, ec);
}

} // namespace

int main() {
    testTruePeakStatusesAndDoublePrecision<md::TrackRuntime>();
    testTruePeakStatusesAndDoublePrecision<md::MasterRuntime>();
    testDiscontinuityGatingAndQueueOverflow<md::TrackRuntime>();
    testDiscontinuityGatingAndQueueOverflow<md::MasterRuntime>();
    testTrackIsolationAndMasterIndependence();
    testMultiInstance16Tracks();
    if (md::test::gFailures != 0) {
        return 1;
    }
    std::cout << "[PASS] test_step3_true_peak_integration\n";
    return 0;
}
