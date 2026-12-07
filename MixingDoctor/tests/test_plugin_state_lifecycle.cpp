#include "md/MasterRuntime.hpp"
#include "md/PluginStateController.hpp"
#include "md/TrackRuntime.hpp"
#include "TestHarness.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string makeTempDir(const char* tag) {
    const std::string p = "/tmp/md_psl_" + std::to_string(static_cast<unsigned long>(::getpid())) +
                          "_" + tag;
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    return p;
}

} // namespace

int main() {
    using namespace md;

    // TEST D1: Delayed startup (never starts before grace period unless state restored or param != 1)
    {
        const auto t0 = std::chrono::steady_clock::now();
        PluginStateController ctrl(std::chrono::milliseconds(200), t0);

        std::vector<uint16_t> starts;
        std::vector<uint16_t> changes;
        auto startFn = [&](uint16_t g) { starts.push_back(g); };
        auto setFn = [&](uint16_t g) { changes.push_back(g); };

        ctrl.reconcileOnTimer(1, startFn, setFn, t0 + std::chrono::milliseconds(50));
        ctrl.reconcileOnTimer(1, startFn, setFn, t0 + std::chrono::milliseconds(199));
        MD_EXPECT_TRUE(starts.empty());
        MD_EXPECT_TRUE(!ctrl.isRuntimeStarted());

        // Grace period elapsed -> starts Group 1
        ctrl.reconcileOnTimer(1, startFn, setFn, t0 + std::chrono::milliseconds(200));
        MD_EXPECT_EQ(starts.size(), 1u);
        MD_EXPECT_EQ(starts[0], 1u);
        MD_EXPECT_TRUE(ctrl.isRuntimeStarted());

        // Parameter changed to Group 3 -> transitions cleanly
        ctrl.reconcileOnTimer(3, startFn, setFn, t0 + std::chrono::milliseconds(250));
        MD_EXPECT_EQ(changes.size(), 1u);
        MD_EXPECT_EQ(changes[0], 3u);
    }

    // TEST D1b: Host restores Group 3 before grace period -> starts directly on Group 3 (never Group 1)
    {
        const auto t0 = std::chrono::steady_clock::now();
        PluginStateController ctrl(std::chrono::milliseconds(200), t0);

        std::vector<uint16_t> starts;
        std::vector<uint16_t> changes;
        const uint64_t gen = ctrl.onSetStateInformation(3);
        MD_EXPECT_EQ(gen, 1u);
        MD_EXPECT_EQ(ctrl.getStateGroup(1), 3u);

        ctrl.reconcileFromStateLoad(
            [&](uint16_t g) { starts.push_back(g); },
            [&](uint16_t g) { changes.push_back(g); });
        MD_EXPECT_EQ(starts.size(), 1u);
        MD_EXPECT_EQ(starts[0], 3u);
        MD_EXPECT_TRUE(changes.empty());

        // Even before message thread applies param sync, timer tick must NOT revert Group 3 to 1
        ctrl.reconcileOnTimer(1,
                              [&](uint16_t g) { starts.push_back(g); },
                              [&](uint16_t g) { changes.push_back(g); },
                              t0 + std::chrono::milliseconds(250));
        MD_EXPECT_TRUE(changes.empty());
    }

    // TEST D2: Non-blocking stateMutex_ proof — setStateInformation & getStateGroup NEVER block while startFn blocks
    {
        const auto t0 = std::chrono::steady_clock::now();
        PluginStateController ctrl(std::chrono::milliseconds(200), t0);

        std::mutex barrierMutex;
        std::condition_variable barrierCv;
        bool enteredStart = false;
        bool releaseStart = false;
        std::vector<uint16_t> lifecycleLog;

        std::thread timerThread([&] {
            ctrl.reconcileOnTimer(
                1,
                [&](uint16_t g) {
                    {
                        std::lock_guard<std::mutex> lk(barrierMutex);
                        lifecycleLog.push_back(g);
                        enteredStart = true;
                    }
                    barrierCv.notify_all();
                    std::unique_lock<std::mutex> lk(barrierMutex);
                    barrierCv.wait(lk, [&] { return releaseStart; });
                },
                [&](uint16_t g) {
                    std::lock_guard<std::mutex> lk(barrierMutex);
                    lifecycleLog.push_back(g);
                },
                t0 + std::chrono::milliseconds(250));
        });

        {
            std::unique_lock<std::mutex> lk(barrierMutex);
            barrierCv.wait(lk, [&] { return enteredStart; });
        }

        // While startFn(1) is blocked on Thread 1, Thread 2 MUST update & read state without blocking!
        const uint64_t newGen = ctrl.onSetStateInformation(4);
        MD_EXPECT_EQ(ctrl.getStateGroup(1), 4u);
        MD_EXPECT_EQ(ctrl.pendingGroup(), 4u);

        {
            std::lock_guard<std::mutex> lk(barrierMutex);
            releaseStart = true;
        }
        barrierCv.notify_all();
        timerThread.join();

        // Post-call re-check loop inside reconcileOnTimer MUST have automatically applied Group 4!
        MD_EXPECT_EQ(lifecycleLog.size(), 2u);
        MD_EXPECT_EQ(lifecycleLog[0], 1u);
        MD_EXPECT_EQ(lifecycleLog[1], 4u);
        MD_EXPECT_EQ(ctrl.appliedGroup(), 4u);

        const auto sync = ctrl.beginParamSync(newGen);
        MD_EXPECT_TRUE(sync.has_value());
        MD_EXPECT_EQ(sync->group, 4u);
        ctrl.finishParamSync(sync->generation);
        MD_EXPECT_TRUE(!ctrl.hasPendingParamSync());
    }

    // TEST D3: Stale callAsync generation protection
    {
        PluginStateController ctrl;
        const uint64_t gen1 = ctrl.onSetStateInformation(2);
        const uint64_t gen2 = ctrl.onSetStateInformation(4);
        MD_EXPECT_TRUE(gen2 > gen1);

        // Stale async lambda for gen1 must be ignored
        MD_EXPECT_TRUE(!ctrl.beginParamSync(gen1).has_value());
        MD_EXPECT_TRUE(ctrl.hasPendingParamSync());
        MD_EXPECT_EQ(ctrl.pendingGroup(), 4u);

        // Valid async lambda for gen2 applies Group 4
        const auto sync2 = ctrl.beginParamSync(gen2);
        MD_EXPECT_TRUE(sync2.has_value());
        MD_EXPECT_EQ(sync2->group, 4u);
        ctrl.finishParamSync(sync2->generation);
        MD_EXPECT_TRUE(!ctrl.hasPendingParamSync());
    }

    // TEST D4: Concurrent state loads + timer ticks + shutdown safety
    {
        PluginStateController ctrl(std::chrono::milliseconds(10));
        std::atomic<bool> stop{false};
        std::atomic<int> callsAfterShutdown{0};

        std::thread hostLoader([&] {
            for (int i = 0; i < 100; ++i) {
                (void)ctrl.onSetStateInformation(static_cast<uint16_t>((i % 4) + 1));
                (void)ctrl.getStateGroup(1);
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        });

        std::thread timerWorker([&] {
            for (int i = 0; i < 80 && !stop.load(std::memory_order_acquire); ++i) {
                if (const auto s = ctrl.beginParamSync(std::nullopt)) {
                    ctrl.finishParamSync(s->generation);
                }
                ctrl.reconcileOnTimer(
                    static_cast<uint16_t>((i % 4) + 1),
                    [&](uint16_t) {
                        if (ctrl.isShuttingDown()) {
                            callsAfterShutdown.fetch_add(1, std::memory_order_relaxed);
                        }
                    },
                    [&](uint16_t) {
                        if (ctrl.isShuttingDown()) {
                            callsAfterShutdown.fetch_add(1, std::memory_order_relaxed);
                        }
                    });
                std::this_thread::sleep_for(std::chrono::microseconds(250));
            }
        });

        hostLoader.join();
        stop.store(true, std::memory_order_release);
        ctrl.beginShutdown([] {});
        timerWorker.join();

        MD_EXPECT_TRUE(ctrl.isShuttingDown());
        MD_EXPECT_EQ(callsAfterShutdown.load(), 0);
        MD_EXPECT_TRUE(!ctrl.beginParamSync(std::nullopt).has_value());
    }

    // TEST D5: TrackRuntime & MasterRuntime strict group 1..4 validation (no silent clamping)
    {
        const std::string sockDir = makeTempDir("grp");

        TrackRuntime tr;
        tr.start(0, sockDir);
        MD_EXPECT_TRUE(tr.ipcState() == IpcLifecycleState::Stopped);
        tr.start(5, sockDir);
        MD_EXPECT_TRUE(tr.ipcState() == IpcLifecycleState::Stopped);
        tr.start(2, sockDir);
        MD_EXPECT_TRUE(tr.ipcState() == IpcLifecycleState::Running);
        MD_EXPECT_EQ(tr.sessionGroupId(), 2u);
        tr.setSessionGroup(0);
        MD_EXPECT_EQ(tr.sessionGroupId(), 2u);
        tr.setSessionGroup(99);
        MD_EXPECT_EQ(tr.sessionGroupId(), 2u);
        tr.stop();

        MasterRuntime mr;
        MD_EXPECT_EQ(mr.start(0, sockDir), TransportBindStatus::SocketError);
        MD_EXPECT_TRUE(mr.ipcState() == IpcLifecycleState::Stopped);
        MD_EXPECT_EQ(mr.start(5, sockDir), TransportBindStatus::SocketError);
        MD_EXPECT_TRUE(mr.ipcState() == IpcLifecycleState::Stopped);
        MD_EXPECT_EQ(mr.start(3, sockDir), TransportBindStatus::Ok);
        MD_EXPECT_EQ(mr.sessionGroupId(), 3u);
        MD_EXPECT_EQ(mr.setSessionGroup(0), TransportBindStatus::SocketError);
        MD_EXPECT_EQ(mr.sessionGroupId(), 3u);
        MD_EXPECT_EQ(mr.setSessionGroup(7), TransportBindStatus::SocketError);
        MD_EXPECT_EQ(mr.sessionGroupId(), 3u);
        mr.stop();

        std::error_code ec;
        std::filesystem::remove_all(sockDir, ec);
    }

    // TEST D6: AudioGate concurrent tap/prepare/release/start/stop stress
    {
        const std::string sockDir = makeTempDir("gate");
        TrackRuntime tr;
        tr.start(1, sockDir);
        tr.prepare(48000.0, 2, 256);

        std::atomic<bool> running{true};
        std::thread audio([&] {
            std::vector<float> l(128, 0.1f);
            std::vector<float> r(128, -0.1f);
            const float* ptrs[2] = {l.data(), r.data()};
            PlayheadSnapshot ph{};
            while (running.load(std::memory_order_acquire)) {
                tr.tapAudioFloat(ptrs, 2, 128, ph, false);
            }
        });

        for (int i = 0; i < 20; ++i) {
            tr.release();
            tr.prepare(48000.0, 2, 256);
        }

        running.store(false, std::memory_order_release);
        audio.join();
        tr.release();
        tr.stop();

        std::error_code ec;
        std::filesystem::remove_all(sockDir, ec);
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_plugin_state_lifecycle\n";
        return 0;
    }
    return 1;
}
