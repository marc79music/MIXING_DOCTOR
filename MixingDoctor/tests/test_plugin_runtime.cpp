#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string makeTempSocketDir() {
    const std::string p = "/tmp/md_rt_test_" + std::to_string(::getpid());
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    return p;
}

template <typename Pred>
bool waitUntil(Pred&& pred, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return pred();
}

void feedSineBlocks(md::TrackRuntime& rt, double freqHz, std::size_t blocks) {
    constexpr std::size_t kBlk = 512;
    std::vector<float> bufL(kBlk);
    std::vector<float> bufR(kBlk);
    const float* ptrs[2] = {bufL.data(), bufR.data()};
    for (std::size_t b = 0; b < blocks; ++b) {
        for (std::size_t i = 0; i < kBlk; ++i) {
            const double ph =
                2.0 * std::numbers::pi * freqHz * static_cast<double>(b * kBlk + i) / 48000.0;
            const float s = 0.25f * static_cast<float>(std::sin(ph));
            bufL[i] = s;
            bufR[i] = s;
        }
        md::PlayheadSnapshot phSnap{};
        phSnap.dawTimeSec = static_cast<double>((b + 1) * kBlk) / 48000.0;
        phSnap.isPlaying = true;
        phSnap.dawTimeValid = true;
        rt.tapAudioFloat(ptrs, 2, kBlk, phSnap, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

} // namespace

int main() {
    const std::string sockDir = makeTempSocketDir();

    // 1. TRACK stays operational when MASTER is absent
    md::TrackRuntime trackA;
    trackA.prepare(48000.0, 2, 512);
    trackA.start(1, sockDir);
    feedSineBlocks(trackA, 440.0, 10);
    MD_EXPECT_TRUE(waitUntil([&] {
        return trackA.snapshot().peakDb[0] > -20.0f;
    }, 500));
    {
        const auto snap = trackA.snapshot();
        MD_EXPECT_TRUE(snap.connectionState != md::ClientConnectionState::Connected);
        MD_EXPECT_EQ(snap.droppedAudioSamples, static_cast<uint64_t>(0));
        MD_EXPECT_NEAR(snap.peakDb[0], -12.04, 1.0);
    }

    // 2. Start MASTER and verify TRACK auto-connects & transmits telemetry
    md::MasterRuntime master1;
    MD_EXPECT_EQ(master1.start(1, sockDir), md::TransportBindStatus::Ok);
    master1.prepare(48000.0, 2, 512);

    // Second MASTER on Group 1 must report GroupConflict
    {
        md::MasterRuntime masterConflict;
        MD_EXPECT_EQ(masterConflict.start(1, sockDir), md::TransportBindStatus::GroupConflict);
        // Switching duplicate MASTER to Group 2 must succeed
        MD_EXPECT_EQ(masterConflict.setSessionGroup(2), md::TransportBindStatus::Ok);
        masterConflict.stop();
    }

    MD_EXPECT_TRUE(waitUntil([&] {
        return trackA.snapshot().connectionState == md::ClientConnectionState::Connected &&
               master1.snapshot().session.tracks.size() == 1;
    }, 3000));

    // Update metadata and stream live audio
    trackA.setTrackMetadata("Lead Vocal", true, 0xFF3388FFu, true);
    feedSineBlocks(trackA, 1000.0, 12);

    MD_EXPECT_TRUE(waitUntil([&] {
        const auto mSnap = master1.snapshot();
        if (mSnap.session.tracks.size() != 1) {
            return false;
        }
        const auto& tr = mSnap.session.tracks[0];
        return tr.displayName == "Lead Vocal" && tr.hasFeatureFrame && tr.frameCount > 0 &&
               tr.rmsDb[0] > -20.0f && tr.droppedAudioSamples == 0;
    }, 2500));

    // 3. Duplicate persistentTrackUid across two TrackRuntime instances -> reassignment & disambiguation
    const md::Uuid sharedUid = trackA.persistentTrackUid();
    md::TrackRuntime trackB;
    trackB.setPersistentTrackUid(sharedUid);
    trackB.setTrackMetadata("Lead Vocal", true, 0xFFFF8833u, true);
    trackB.prepare(48000.0, 2, 512);
    trackB.start(1, sockDir);

    MD_EXPECT_TRUE(waitUntil([&] {
        const auto mSnap = master1.snapshot();
        return mSnap.session.tracks.size() == 2 &&
               trackB.snapshot().uidReassignedCount == 1;
    }, 3000));

    MD_EXPECT_TRUE(trackB.consumeUidReassignedFlag());
    MD_EXPECT_TRUE(trackA.persistentTrackUid() != trackB.persistentTrackUid());

    {
        const auto mSnap = master1.snapshot();
        MD_EXPECT_EQ(mSnap.session.tracks.size(), static_cast<std::size_t>(2));
        bool saw1 = false;
        bool saw2 = false;
        for (const auto& tr : mSnap.session.tracks) {
            if (tr.disambiguatedName == "Lead Vocal #1") saw1 = true;
            if (tr.disambiguatedName == "Lead Vocal #2") saw2 = true;
        }
        MD_EXPECT_TRUE(saw1 && saw2);
    }

    // 4. Stopping MASTER triggers reconnect state, restarting MASTER recovers connection
    master1.stop();
    MD_EXPECT_TRUE(waitUntil([&] {
        return trackA.snapshot().connectionState != md::ClientConnectionState::Connected;
    }, 2500));

    MD_EXPECT_EQ(master1.start(1, sockDir), md::TransportBindStatus::Ok);
    MD_EXPECT_TRUE(waitUntil([&] {
        return master1.snapshot().session.tracks.size() == 2;
    }, 3500));

    // 5. Stopping trackB cleanly removes it from MASTER
    trackB.stop();
    MD_EXPECT_TRUE(waitUntil([&] {
        return master1.snapshot().session.tracks.size() == 1;
    }, 2500));

    trackA.stop();
    master1.stop();

    std::error_code ec;
    std::filesystem::remove_all(sockDir, ec);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] TrackRuntime <-> MasterRuntime integration tests passed\n";
    }
    return (md::test::gFailures == 0) ? 0 : 1;
}
