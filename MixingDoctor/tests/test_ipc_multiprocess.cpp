#include "md/SessionRegistry.hpp"
#include "md/UdsTransport.hpp"
#include "md/Uuid.hpp"
#include "TestHarness.hpp"

#include <chrono>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string resolveSimClientPath(const char* argv0) {
#ifdef MD_SIM_CLIENT_PATH
    if (std::filesystem::exists(MD_SIM_CLIENT_PATH)) {
        return MD_SIM_CLIENT_PATH;
    }
#endif
    if (argv0 != nullptr) {
        const auto sibling = std::filesystem::path(argv0).parent_path() / "sim_track_client";
        if (std::filesystem::exists(sibling)) {
            return sibling.string();
        }
    }
    return "./sim_track_client";
}

pid_t spawnTrackClient(const std::string& exePath,
                       const std::string& socketDir,
                       uint16_t groupId,
                       const std::string& persistentUid,
                       const std::string& trackName,
                       double freqHz,
                       int durationMs) {
    const pid_t pid = ::fork();
    if (pid == 0) {
        const std::string grpStr = std::to_string(groupId);
        const std::string freqStr = std::to_string(freqHz);
        const std::string durStr = std::to_string(durationMs);

        char* const args[] = {
            const_cast<char*>(exePath.c_str()),
            const_cast<char*>(socketDir.c_str()),
            const_cast<char*>(grpStr.c_str()),
            const_cast<char*>(persistentUid.c_str()),
            const_cast<char*>(trackName.c_str()),
            const_cast<char*>(freqStr.c_str()),
            const_cast<char*>(durStr.c_str()),
            nullptr};
        ::execv(exePath.c_str(), args);
        _exit(127);
    }
    return pid;
}

void reapChildren(std::vector<pid_t>& pids, bool sendSigTerm) {
    for (pid_t pid : pids) {
        if (pid > 0 && sendSigTerm) {
            (void)::kill(pid, SIGTERM);
        }
    }
    for (pid_t pid : pids) {
        if (pid > 0) {
            int status = 0;
            (void)::waitpid(pid, &status, 0);
        }
    }
    pids.clear();
}

template <typename Pred>
bool waitUntil(Pred&& pred, int timeoutMs = 4000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return pred();
}

double cpuSeconds(const rusage& r) noexcept {
    const double u = static_cast<double>(r.ru_utime.tv_sec) +
                     static_cast<double>(r.ru_utime.tv_usec) * 1e-6;
    const double s = static_cast<double>(r.ru_stime.tv_sec) +
                     static_cast<double>(r.ru_stime.tv_usec) * 1e-6;
    return u + s;
}

} // namespace

int main(int argc, char** argv) {
    using namespace md;
    (void)argc;

    const std::string simExe = resolveSimClientPath(argv[0]);
    const std::string testDir =
        "/tmp/md_mp_" + std::to_string(static_cast<unsigned long>(::getpid()));
    std::filesystem::remove_all(testDir);

    auto startMaster = [&](UdsServer& server, SessionRegistry& reg, uint16_t groupId) {
        server.setCallbacks(
            [&](uint64_t connId, const RawPacket& pkt) {
                std::optional<protocol::MasterControlAckPayloadV1> ack;
                if (reg.handlePacket(connId, pkt, SessionRegistry::steadyNowNs(), ack) &&
                    ack.has_value()) {
                    (void)server.sendToConnection(
                        connId, protocol::MessageType::MasterControlAck, &*ack, sizeof(*ack));
                }
            },
            [&](uint64_t connId) { reg.onConnectionClosed(connId); });
        return server.start(groupId, testDir);
    };

    // 1. Duplicate persistentTrackUid across two separate OS processes
    {
        UdsServer server;
        SessionRegistry reg;
        MD_EXPECT_EQ(startMaster(server, reg, 1), TransportBindStatus::Ok);

        const std::string sharedUid = Uuid::generateV4().toString();
        std::vector<pid_t> pids;
        pids.push_back(spawnTrackClient(simExe, testDir, 1, sharedUid, "Vocal", 1000.0, 2500));
        pids.push_back(spawnTrackClient(simExe, testDir, 1, sharedUid, "Vocal", 1000.0, 2500));

        MD_EXPECT_TRUE(waitUntil([&] {
            const auto snap = reg.snapshot(SessionRegistry::steadyNowNs());
            if (snap.tracks.size() != 2u) return false;
            return snap.tracks[0].hasFeatureFrame && snap.tracks[1].hasFeatureFrame;
        }));

        const auto snap = reg.snapshot(SessionRegistry::steadyNowNs());
        MD_EXPECT_EQ(snap.tracks.size(), 2u);
        MD_EXPECT_TRUE(snap.tracks[0].runtimeInstanceId != snap.tracks[1].runtimeInstanceId);
        MD_EXPECT_TRUE(snap.tracks[0].persistentTrackUid != snap.tracks[1].persistentTrackUid);
        MD_EXPECT_TRUE(snap.tracks[0].hostPid != snap.tracks[1].hostPid);
        MD_EXPECT_EQ(snap.tracks[0].disambiguatedName, "Vocal #1");
        MD_EXPECT_EQ(snap.tracks[1].disambiguatedName, "Vocal #2");

        reapChildren(pids, true);
        MD_EXPECT_TRUE(waitUntil([&] { return reg.trackCount() == 0u; }));
        server.stop();
    }

    // 2. SIGKILL crash recovery + Master restart & auto-reconnection (8 processes)
    {
        UdsServer server;
        SessionRegistry reg;
        MD_EXPECT_EQ(startMaster(server, reg, 1), TransportBindStatus::Ok);

        std::vector<pid_t> pids;
        for (int i = 0; i < 8; ++i) {
            pids.push_back(spawnTrackClient(
                simExe, testDir, 1, Uuid::generateV4().toString(),
                "Track_" + std::to_string(i + 1), 220.0 + i * 50.0, 6000));
        }

        MD_EXPECT_TRUE(waitUntil([&] { return reg.trackCount() == 8u; }));

        // Crash 4 processes abruptly with SIGKILL
        for (int i = 0; i < 4; ++i) {
            (void)::kill(pids[static_cast<std::size_t>(i)], SIGKILL);
            int st = 0;
            (void)::waitpid(pids[static_cast<std::size_t>(i)], &st, 0);
            pids[static_cast<std::size_t>(i)] = -1;
        }

        MD_EXPECT_TRUE(waitUntil([&] { return reg.trackCount() == 4u; }));

        // Stop Master and restart it; surviving 4 processes must reconnect automatically
        server.stop();
        reg.clear();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));

        MD_EXPECT_EQ(startMaster(server, reg, 1), TransportBindStatus::Ok);
        MD_EXPECT_TRUE(waitUntil([&] {
            const auto snap = reg.snapshot(SessionRegistry::steadyNowNs());
            if (snap.tracks.size() != 4u) return false;
            for (const auto& t : snap.tracks) {
                if (t.frameCount < 2) return false;
            }
            return true;
        }, 5000));

        reapChildren(pids, true);
        server.stop();
    }

    // 3. Scale & performance benchmark: 64 simultaneous real Track OS processes
    {
        UdsServer server;
        SessionRegistry reg;
        MD_EXPECT_EQ(startMaster(server, reg, 1), TransportBindStatus::Ok);

        constexpr int kNumTracks = 64;
        std::vector<pid_t> pids;
        pids.reserve(kNumTracks);

        rusage rStart{};
        ::getrusage(RUSAGE_SELF, &rStart);
        const auto wallStart = std::chrono::steady_clock::now();

        for (int i = 0; i < kNumTracks; ++i) {
            pids.push_back(spawnTrackClient(
                simExe, testDir, 1, Uuid::generateV4().toString(),
                "Stem_" + std::to_string(i + 1), 110.0 + (i % 12) * 110.0, 2200));
        }

        MD_EXPECT_TRUE(waitUntil([&] { return reg.trackCount() == static_cast<std::size_t>(kNumTracks); }, 6000));

        // Let all 64 processes stream at 15 Hz for 1.5 seconds
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));

        const auto snap = reg.snapshot(SessionRegistry::steadyNowNs());
        rusage rEnd{};
        ::getrusage(RUSAGE_SELF, &rEnd);
        const double wallSec = std::chrono::duration<double>(
                                   std::chrono::steady_clock::now() - wallStart)
                                   .count();
        const double masterCpuSec = cpuSeconds(rEnd) - cpuSeconds(rStart);

        uint64_t totalFrames = 0;
        uint64_t totalDropped = 0;
        std::set<uint32_t> uniquePids;
        for (const auto& t : snap.tracks) {
            totalFrames += t.frameCount;
            totalDropped += t.droppedAudioSamples;
            uniquePids.insert(t.hostPid);
        }

        MD_EXPECT_EQ(snap.tracks.size(), static_cast<std::size_t>(kNumTracks));
        MD_EXPECT_EQ(uniquePids.size(), static_cast<std::size_t>(kNumTracks));
        MD_EXPECT_TRUE(totalFrames >= static_cast<uint64_t>(kNumTracks) * 10u);
        MD_EXPECT_EQ(totalDropped, 0u);

        const double wireKbps =
            (static_cast<double>(totalFrames) * 128.0) / wallSec / 1024.0;
        std::cout << "[BENCHMARK 64 TRACK PROCESSES] tracks=" << snap.tracks.size()
                  << " unique_pids=" << uniquePids.size()
                  << " wall_sec=" << wallSec
                  << " total_feature_frames=" << totalFrames
                  << " avg_frames_per_track=" << (static_cast<double>(totalFrames) / kNumTracks)
                  << " measured_rx_KB_per_sec=" << wireKbps
                  << " master_cpu_sec=" << masterCpuSec
                  << " master_cpu_pct=" << (100.0 * masterCpuSec / wallSec)
                  << " dropped_audio_samples=" << totalDropped << "\n";

        reapChildren(pids, true);
        server.stop();
    }

    std::filesystem::remove_all(testDir);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_ipc_multiprocess\n";
        return 0;
    }
    return 1;
}
