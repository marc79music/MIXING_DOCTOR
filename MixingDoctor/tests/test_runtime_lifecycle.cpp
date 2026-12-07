#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"
#include "md/UdsTransport.hpp"
#include "TestHarness.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <numbers>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string makeTempDir(const char* tag) {
    const std::string p = "/tmp/md_lc_" + std::to_string(static_cast<unsigned long>(::getpid())) +
                          "_" + tag;
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    return p;
}

template <typename Pred>
bool waitUntil(Pred&& pred, int timeoutMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return pred();
}

template <typename RuntimeT>
void runLifecycleSequences(const std::string& sockDir, bool isMaster) {
    // 1. prepare -> release -> prepare
    {
        RuntimeT rt;
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Released);
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Stopped);

        rt.prepare(48000.0, 2, 512);
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Prepared);

        rt.release();
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Released);

        rt.prepare(96000.0, 1, 256);
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Prepared);
        rt.release();
    }

    // 2. start -> stop -> start (repeated stop)
    {
        RuntimeT rt;
        if constexpr (std::is_same_v<RuntimeT, md::MasterRuntime>) {
            MD_EXPECT_EQ(rt.start(1, sockDir), md::TransportBindStatus::Ok);
        } else {
            rt.start(1, sockDir);
        }
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Running);
        rt.stop();
        rt.stop(); // Repeated stop must be safe no-op
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Stopped);

        if constexpr (std::is_same_v<RuntimeT, md::MasterRuntime>) {
            MD_EXPECT_EQ(rt.start(1, sockDir), md::TransportBindStatus::Ok);
        } else {
            rt.start(1, sockDir);
        }
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Running);
        rt.stop();
    }

    // 3. prepare -> start -> release -> stop (release preserves IPC; stop preserves nothing unintended)
    {
        RuntimeT rt;
        rt.prepare(48000.0, 2, 512);
        if constexpr (std::is_same_v<RuntimeT, md::MasterRuntime>) {
            MD_EXPECT_EQ(rt.start(1, sockDir), md::TransportBindStatus::Ok);
        } else {
            rt.start(1, sockDir);
        }
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Prepared);
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Running);

        rt.release();
        rt.release(); // Repeated release safe
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Released);
        // Independent lifecycles (A3): release() must NOT stop IPC
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Running);

        rt.stop();
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Stopped);
    }

    // 4. start -> prepare -> stop -> release (stop MUST NOT clear audio preparation!)
    {
        RuntimeT rt;
        if constexpr (std::is_same_v<RuntimeT, md::MasterRuntime>) {
            MD_EXPECT_EQ(rt.start(1, sockDir), md::TransportBindStatus::Ok);
        } else {
            rt.start(1, sockDir);
        }
        rt.prepare(48000.0, 2, 512);
        rt.stop();
        MD_EXPECT_TRUE(rt.ipcState() == md::IpcLifecycleState::Stopped);
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Prepared);
        rt.release();
        MD_EXPECT_TRUE(rt.audioState() == md::AudioLifecycleState::Released);
    }

    // 5. Destruction while worker & audio are active
    {
        auto rt = std::make_unique<RuntimeT>();
        rt->prepare(48000.0, 2, 512);
        if constexpr (std::is_same_v<RuntimeT, md::MasterRuntime>) {
            MD_EXPECT_EQ(rt->start(1, sockDir), md::TransportBindStatus::Ok);
        } else {
            rt->start(1, sockDir);
        }
        std::vector<float> bufL(512, 0.25f);
        std::vector<float> bufR(512, -0.25f);
        const float* ptrs[2] = {bufL.data(), bufR.data()};
        md::PlayheadSnapshot ph{};
        ph.isPlaying = true;
        rt->tapAudioFloat(ptrs, 2, 512, ph, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        rt.reset(); // Must cleanly quiesce audio gate & join worker without UAF/hang
    }

    (void)isMaster;
}

} // namespace

int main() {
    using namespace md;

    const std::string sockDir = makeTempDir("rt");

    // 1. Deterministic lifecycle sequences for both TrackRuntime and MasterRuntime
    runLifecycleSequences<TrackRuntime>(sockDir, false);
    runLifecycleSequences<MasterRuntime>(sockDir, true);

    // 2. Concurrent audio producer + worker consumer + repeated prepare/release/start/stop
    {
        TrackRuntime track;
        MasterRuntime master;
        MD_EXPECT_EQ(master.start(1, sockDir), TransportBindStatus::Ok);
        master.prepare(48000.0, 2, 512);
        track.prepare(48000.0, 2, 512);
        track.start(1, sockDir);

        std::atomic<bool> done{false};

        std::thread audioProducer([&] {
            std::vector<float> l(256, 0.3f);
            std::vector<float> r(256, -0.3f);
            const float* ptrs[2] = {l.data(), r.data()};
            std::vector<double> dl(256, 0.2);
            std::vector<double> dr(256, -0.2);
            const double* dptrs[2] = {dl.data(), dr.data()};
            PlayheadSnapshot ph{};
            ph.isPlaying = true;
            for (int i = 0; i < 400 && !done.load(std::memory_order_acquire); ++i) {
                track.tapAudioFloat(ptrs, 2, 256, ph, false);
                master.tapAudioFloat(ptrs, 2, 256, ph, false);
                if (i % 4 == 0) {
                    track.tapAudioDouble(dptrs, 2, 256, ph, false);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });

        std::thread lifecycleChurn([&] {
            for (int i = 0; i < 20; ++i) {
                track.release();
                master.release();
                track.prepare(i % 2 == 0 ? 48000.0 : 44100.0, i % 2 == 0 ? 2 : 1, 512);
                master.prepare(i % 2 == 0 ? 48000.0 : 96000.0, 2, 512);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });

        std::thread snapshotReader([&] {
            for (int i = 0; i < 60 && !done.load(std::memory_order_acquire); ++i) {
                (void)track.snapshot();
                (void)master.snapshot();
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
        });

        lifecycleChurn.join();
        done.store(true, std::memory_order_release);
        audioProducer.join();
        snapshotReader.join();

        // After final release, verify clean reset state with zero residual drops
        track.release();
        master.release();
        MD_EXPECT_EQ(track.snapshot().droppedAudioSamples, 0u);

        track.stop();
        master.stop();
    }

    // 3. Worker shutdown while IPC client is actively reconnecting to non-existent server
    {
        TrackRuntime offlineTrack;
        offlineTrack.prepare(48000.0, 2, 512);
        offlineTrack.start(3, sockDir);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        const auto t0 = std::chrono::steady_clock::now();
        offlineTrack.stop();
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - t0)
                                   .count();
        MD_EXPECT_TRUE(elapsedMs < 1000);
        MD_EXPECT_TRUE(offlineTrack.ipcState() == IpcLifecycleState::Stopped);
        offlineTrack.release();
    }

    // 4. Transmission reliability: failed send, queue full (>128), and metadata resend on reconnect
    {
        UdsClient rawClient;
        const Uuid dummyId = Uuid::generateV4();
        protocol::HeartbeatPayloadV1 hb{};
        dummyId.copyTo(hb.runtimeInstanceId);

        // 4a. Failed send while disconnected
        MD_EXPECT_TRUE(!rawClient.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb)));

        // 4b. Queue full check (> kMaxClientTxQueue = 128) against a non-draining peer socket
        const auto paths = resolveAndPrepareSocketPaths(2, sockDir);
        MD_EXPECT_TRUE(paths.valid);
        (void)::unlink(paths.socketPath.c_str());

        const int listenFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        MD_EXPECT_TRUE(listenFd >= 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        MD_EXPECT_TRUE(paths.socketPath.size() + 1 <= sizeof(addr.sun_path));
        std::memcpy(addr.sun_path, paths.socketPath.c_str(), paths.socketPath.size() + 1);
        MD_EXPECT_EQ(::bind(listenFd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)), 0);
        MD_EXPECT_EQ(::listen(listenFd, 4), 0);

        rawClient.setReconnectBackoffMs(40);
        std::atomic<bool> connected{false};
        rawClient.setCallbacks(
            [](const RawPacket&) {},
            [&](ClientConnectionState st) {
                if (st == ClientConnectionState::Connected) {
                    connected.store(true, std::memory_order_release);
                }
            });
        rawClient.start(2, sockDir);

        // Accept without reading so the socket buffer fills deterministically even under TSan
        const int acceptedFd = ::accept(listenFd, nullptr, nullptr);
        MD_EXPECT_TRUE(acceptedFd >= 0);
        MD_EXPECT_TRUE(waitUntil([&] { return connected.load(std::memory_order_acquire); }));

        std::array<uint8_t, 4096> bigPayload{};

        int rejectedCount = 0;
        for (int i = 0; i < 1024; ++i) {
            if (!rawClient.sendPacket(protocol::MessageType::Heartbeat,
                                      bigPayload.data(),
                                      static_cast<uint32_t>(bigPayload.size()))) {
                ++rejectedCount;
            }
        }
        MD_EXPECT_TRUE(rejectedCount > 0);
        MD_EXPECT_EQ(rawClient.droppedTxPackets(), static_cast<uint64_t>(rejectedCount));

        rawClient.stop();
        if (acceptedFd >= 0) {
            ::close(acceptedFd);
        }
        if (listenFd >= 0) {
            ::close(listenFd);
        }
        (void)::unlink(paths.socketPath.c_str());
    }

    // 5. Metadata set while disconnected / reconnecting is NOT lost and arrives on MASTER after reconnect
    {
        TrackRuntime track;
        track.prepare(48000.0, 2, 512);
        track.start(4, sockDir);

        // MASTER is not started yet -> metadataDirty_ must remain pending
        track.setTrackMetadata("Delayed Brass", true, 0xFFCC9922u, true);
        MD_EXPECT_TRUE(track.hasPendingMetadata());

        MasterRuntime master;
        MD_EXPECT_EQ(master.start(4, sockDir), TransportBindStatus::Ok);

        MD_EXPECT_TRUE(waitUntil([&] {
            const auto snap = master.snapshot();
            return snap.session.tracks.size() == 1u &&
                   snap.session.tracks[0].displayName == "Delayed Brass" &&
                   snap.session.tracks[0].colourArgb == 0xFFCC9922u;
        }, 3000));
        MD_EXPECT_TRUE(!track.hasPendingMetadata());

        // Disconnect MASTER, update metadata while disconnected, restart MASTER -> updated metadata must arrive!
        master.stop();
        MD_EXPECT_TRUE(waitUntil([&] {
            return track.snapshot().connectionState != ClientConnectionState::Connected;
        }, 2500));

        track.setTrackMetadata("Final Brass Stem", true, 0xFF11EE88u, true);
        MD_EXPECT_TRUE(track.hasPendingMetadata());

        MD_EXPECT_EQ(master.start(4, sockDir), TransportBindStatus::Ok);
        MD_EXPECT_TRUE(waitUntil([&] {
            const auto snap = master.snapshot();
            return snap.session.tracks.size() == 1u &&
                   snap.session.tracks[0].displayName == "Final Brass Stem" &&
                   snap.session.tracks[0].colourArgb == 0xFF11EE88u;
        }, 3500));
        MD_EXPECT_TRUE(!track.hasPendingMetadata());

        track.stop();
        master.stop();
    }

    std::error_code ec;
    std::filesystem::remove_all(sockDir, ec);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_runtime_lifecycle\n";
        return 0;
    }
    return 1;
}
