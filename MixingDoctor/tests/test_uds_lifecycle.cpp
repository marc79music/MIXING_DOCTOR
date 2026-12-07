#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"
#include "md/UdsTransport.hpp"
#include "TestHarness.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string makeUniqueDir(const char* tag) {
    const std::string p = "/tmp/md_udslc_" + std::to_string(static_cast<unsigned long>(::getpid())) +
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
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

} // namespace

int main() {
    using namespace md;

    const std::string dir = makeUniqueDir("main");

    // L1 & L2 & L10 & L11: Normal client & server start/stop, fd/socket cleanup, no joinable worker
    {
        UdsServer server;
        MD_EXPECT_TRUE(server.isWorkerJoined());
        MD_EXPECT_TRUE(!server.hasActiveWorker());

        MD_EXPECT_EQ(server.start(1, dir), TransportBindStatus::Ok);
        MD_EXPECT_TRUE(server.hasActiveWorker());
        MD_EXPECT_TRUE(!server.isWorkerJoined());
        const std::string sockPath = server.resolvedSocketPath();
        MD_EXPECT_TRUE(std::filesystem::exists(sockPath));

        UdsClient client;
        client.setReconnectBackoffMs(30);
        std::atomic<bool> connected{false};
        client.setCallbacks(
            [](const RawPacket&) {},
            [&](ClientConnectionState st) {
                if (st == ClientConnectionState::Connected) {
                    connected.store(true, std::memory_order_release);
                }
            });
        client.start(1, dir);
        MD_EXPECT_TRUE(client.hasActiveWorker());
        MD_EXPECT_TRUE(!client.isWorkerJoined());
        MD_EXPECT_TRUE(waitUntil([&] { return connected.load(std::memory_order_acquire); }));

        client.stop();
        MD_EXPECT_TRUE(!client.hasActiveWorker());
        MD_EXPECT_TRUE(client.isWorkerJoined());
        MD_EXPECT_EQ(client.connectionState(), ClientConnectionState::Disconnected);

        server.stop();
        MD_EXPECT_TRUE(!server.hasActiveWorker());
        MD_EXPECT_TRUE(server.isWorkerJoined());
        MD_EXPECT_TRUE(!std::filesystem::exists(sockPath));

        // Socket lock & file were cleaned up cleanly: another server binds immediately
        UdsServer rebound;
        MD_EXPECT_EQ(rebound.start(1, dir), TransportBindStatus::Ok);
        rebound.stop();
        MD_EXPECT_TRUE(rebound.isWorkerJoined());
    }

    // L3: Repeated sequential and concurrent external stop() calls
    {
        UdsServer server;
        UdsClient client;
        MD_EXPECT_EQ(server.start(1, dir), TransportBindStatus::Ok);
        client.setReconnectBackoffMs(30);
        client.start(1, dir);
        MD_EXPECT_TRUE(waitUntil([&] { return server.activeConnectionCount() == 1u; }));

        std::vector<std::thread> stoppers;
        for (int i = 0; i < 4; ++i) {
            stoppers.emplace_back([&] {
                client.stop();
                server.stop();
            });
        }
        for (auto& th : stoppers) {
            th.join();
        }
        client.stop();
        client.stop();
        server.stop();
        server.stop();

        MD_EXPECT_TRUE(client.isWorkerJoined());
        MD_EXPECT_TRUE(server.isWorkerJoined());
        MD_EXPECT_TRUE(!client.hasActiveWorker());
        MD_EXPECT_TRUE(!server.hasActiveWorker());
    }

    // L4 & L10: Start -> stop -> restart cycles across groups & socket cleanup
    {
        UdsServer server;
        UdsClient client;
        client.setReconnectBackoffMs(25);

        for (int cycle = 0; cycle < 15; ++cycle) {
            const uint16_t grp = static_cast<uint16_t>((cycle % 4) + 1);
            std::atomic<int> rxCount{0};
            server.setCallbacks(
                [&](uint64_t, const RawPacket&) { rxCount.fetch_add(1, std::memory_order_relaxed); },
                [](uint64_t) {});
            MD_EXPECT_EQ(server.start(grp, dir), TransportBindStatus::Ok);

            std::atomic<bool> conn{false};
            client.setCallbacks(
                [](const RawPacket&) {},
                [&](ClientConnectionState st) {
                    if (st == ClientConnectionState::Connected) {
                        conn.store(true, std::memory_order_release);
                    }
                });
            client.start(grp, dir);
            MD_EXPECT_TRUE(waitUntil([&] { return conn.load(std::memory_order_acquire); }));

            const Uuid id = Uuid::generateV4();
            protocol::HeartbeatPayloadV1 hb{};
            id.copyTo(hb.runtimeInstanceId);
            MD_EXPECT_TRUE(client.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb)));
            MD_EXPECT_TRUE(waitUntil([&] { return rxCount.load(std::memory_order_relaxed) == 1; }));

            client.stop();
            server.stop();
            MD_EXPECT_TRUE(client.isWorkerJoined());
            MD_EXPECT_TRUE(server.isWorkerJoined());
        }
    }

    // L5: Shutdown while client worker is blocked in long reconnect poll & server blocked in poll
    {
        UdsClient client;
        client.setReconnectBackoffMs(5000); // 5 seconds without wakePipe_
        std::atomic<bool> enteredConnecting{false};
        client.setCallbacks(
            [](const RawPacket&) {},
            [&](ClientConnectionState st) {
                if (st == ClientConnectionState::Connecting) {
                    enteredConnecting.store(true, std::memory_order_release);
                }
            });
        client.start(2, dir);
        MD_EXPECT_TRUE(waitUntil([&] { return enteredConnecting.load(std::memory_order_acquire); }));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));

        const auto t0 = std::chrono::steady_clock::now();
        client.stop();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        MD_EXPECT_TRUE(ms < 500);
        MD_EXPECT_TRUE(client.isWorkerJoined());

        UdsServer idleServer;
        MD_EXPECT_EQ(idleServer.start(2, dir), TransportBindStatus::Ok);
        const auto s0 = std::chrono::steady_clock::now();
        idleServer.stop();
        const auto sms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - s0)
                             .count();
        MD_EXPECT_TRUE(sms < 500);
        MD_EXPECT_TRUE(idleServer.isWorkerJoined());
    }

    // L6 & L9: Shutdown and object destruction block until in-flight worker callback completes
    {
        UdsServer server;
        MD_EXPECT_EQ(server.start(1, dir), TransportBindStatus::Ok);

        std::mutex cbMu;
        std::condition_variable cbCv;
        bool inCallback = false;
        bool allowReturn = false;

        auto clientPtr = std::make_unique<UdsClient>();
        clientPtr->setReconnectBackoffMs(25);
        std::atomic<int> sentinelAlive{1};

        clientPtr->setCallbacks(
            [&](const RawPacket&) {
                {
                    std::lock_guard<std::mutex> lock(cbMu);
                    inCallback = true;
                }
                cbCv.notify_all();

                std::unique_lock<std::mutex> lock(cbMu);
                cbCv.wait(lock, [&] { return allowReturn; });
                MD_EXPECT_EQ(sentinelAlive.load(std::memory_order_acquire), 1);
            },
            [](ClientConnectionState) {});

        std::atomic<uint64_t> connId{0};
        server.setCallbacks(
            [&](uint64_t cid, const RawPacket&) { connId.store(cid, std::memory_order_release); },
            [](uint64_t) {});

        clientPtr->start(1, dir);
        MD_EXPECT_TRUE(waitUntil([&] {
            return clientPtr->connectionState() == ClientConnectionState::Connected;
        }));

        const Uuid id = Uuid::generateV4();
        protocol::HeartbeatPayloadV1 hb{};
        id.copyTo(hb.runtimeInstanceId);
        MD_EXPECT_TRUE(clientPtr->sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb)));
        MD_EXPECT_TRUE(waitUntil([&] { return connId.load(std::memory_order_acquire) != 0u; }));

        MD_EXPECT_TRUE(server.sendToConnection(
            connId.load(std::memory_order_acquire), protocol::MessageType::Heartbeat, &hb, sizeof(hb)));

        {
            std::unique_lock<std::mutex> lock(cbMu);
            cbCv.wait(lock, [&] { return inCallback; });
        }

        // Launch owner destruction while worker is still inside onPacket_
        std::atomic<bool> destroyFinished{false};
        std::thread destroyer([&] {
            clientPtr.reset();
            sentinelAlive.store(0, std::memory_order_release);
            destroyFinished.store(true, std::memory_order_release);
        });

        // Give destroyer time to block on worker_.join()
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        MD_EXPECT_TRUE(!destroyFinished.load(std::memory_order_acquire));
        MD_EXPECT_EQ(sentinelAlive.load(std::memory_order_acquire), 1);

        {
            std::lock_guard<std::mutex> lock(cbMu);
            allowReturn = true;
        }
        cbCv.notify_all();
        destroyer.join();

        MD_EXPECT_TRUE(destroyFinished.load(std::memory_order_acquire));
        server.stop();
    }

    // L7a & L7b: Client worker callback invokes requestStop(), self stop(), and self start() safely
    {
        UdsServer server;
        std::atomic<uint64_t> serverConn{0};
        server.setCallbacks(
            [&](uint64_t cid, const RawPacket&) { serverConn.store(cid, std::memory_order_release); },
            [](uint64_t) {});
        MD_EXPECT_EQ(server.start(1, dir), TransportBindStatus::Ok);

        // L7a: requestStop() from client onPacket_
        {
            UdsClient client;
            client.setReconnectBackoffMs(25);
            std::atomic<bool> pktSeen{false};
            client.setCallbacks(
                [&](const RawPacket&) {
                    pktSeen.store(true, std::memory_order_release);
                    client.requestStop();
                },
                [](ClientConnectionState) {});
            client.start(1, dir);
            MD_EXPECT_TRUE(waitUntil([&] {
                return client.connectionState() == ClientConnectionState::Connected;
            }));

            protocol::HeartbeatPayloadV1 hb{};
            Uuid::generateV4().copyTo(hb.runtimeInstanceId);
            MD_EXPECT_TRUE(client.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb)));
            MD_EXPECT_TRUE(waitUntil([&] { return serverConn.load() != 0u; }));
            MD_EXPECT_TRUE(server.sendToConnection(
                serverConn.load(), protocol::MessageType::Heartbeat, &hb, sizeof(hb)));

            MD_EXPECT_TRUE(waitUntil([&] { return pktSeen.load(std::memory_order_acquire); }));
            MD_EXPECT_TRUE(waitUntil([&] { return !client.hasActiveWorker(); }));
            client.stop();
            MD_EXPECT_TRUE(client.isWorkerJoined());
        }

        // L7b: Direct stop() and start() from client onPacket_ must degrade safely (no terminate/UAF/deadlock)
        {
            serverConn.store(0, std::memory_order_release);
            UdsClient client;
            client.setReconnectBackoffMs(25);
            std::atomic<bool> selfActionsRan{false};
            client.setCallbacks(
                [&](const RawPacket&) {
                    client.stop();
                    client.start(2, dir);
                    selfActionsRan.store(true, std::memory_order_release);
                },
                [](ClientConnectionState) {});
            client.start(1, dir);
            MD_EXPECT_TRUE(waitUntil([&] {
                return client.connectionState() == ClientConnectionState::Connected;
            }));

            protocol::HeartbeatPayloadV1 hb{};
            Uuid::generateV4().copyTo(hb.runtimeInstanceId);
            MD_EXPECT_TRUE(client.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb)));
            MD_EXPECT_TRUE(waitUntil([&] { return serverConn.load() != 0u; }));
            MD_EXPECT_TRUE(server.sendToConnection(
                serverConn.load(), protocol::MessageType::Heartbeat, &hb, sizeof(hb)));

            MD_EXPECT_TRUE(waitUntil([&] { return selfActionsRan.load(std::memory_order_acquire); }));
            MD_EXPECT_TRUE(waitUntil([&] { return !client.hasActiveWorker(); }));
            MD_EXPECT_EQ(client.selfStopAttemptCount(), 2u);

            client.stop();
            MD_EXPECT_TRUE(client.isWorkerJoined());
        }

        server.stop();
    }

    // L7c: Server worker callbacks invoke requestStop() and self stop() safely
    {
        UdsServer server;
        std::atomic<bool> serverSelfStopped{false};
        server.setCallbacks(
            [&](uint64_t, const RawPacket&) {
                server.stop();
                const auto st = server.start(3, dir);
                MD_EXPECT_EQ(st, TransportBindStatus::SocketError);
                serverSelfStopped.store(true, std::memory_order_release);
            },
            [](uint64_t) {});
        MD_EXPECT_EQ(server.start(1, dir), TransportBindStatus::Ok);

        UdsClient client;
        client.setReconnectBackoffMs(25);
        client.start(1, dir);
        MD_EXPECT_TRUE(waitUntil([&] {
            return client.connectionState() == ClientConnectionState::Connected;
        }));

        protocol::HeartbeatPayloadV1 hb{};
        Uuid::generateV4().copyTo(hb.runtimeInstanceId);
        MD_EXPECT_TRUE(client.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb)));

        MD_EXPECT_TRUE(waitUntil([&] { return serverSelfStopped.load(std::memory_order_acquire); }));
        MD_EXPECT_TRUE(waitUntil([&] { return !server.hasActiveWorker(); }));
        MD_EXPECT_EQ(server.selfStopAttemptCount(), 2u);

        client.stop();
        server.stop();
        MD_EXPECT_TRUE(server.isWorkerJoined());
    }

    // L7d: MasterRuntime & TrackRuntime requestStop(), stop(), restart & no self-detach
    {
        MasterRuntime master;
        MD_EXPECT_EQ(master.start(1, dir), TransportBindStatus::Ok);
        MD_EXPECT_TRUE(!master.isWorkerJoined());
        master.requestStop();
        master.stop();
        MD_EXPECT_TRUE(master.isWorkerJoined());

        MD_EXPECT_EQ(master.start(2, dir), TransportBindStatus::Ok);
        TrackRuntime track;
        track.prepare(48000.0, 2, 512);
        track.start(2, dir);
        MD_EXPECT_TRUE(!track.isWorkerJoined());
        MD_EXPECT_TRUE(waitUntil([&] {
            return track.snapshot().connectionState == ClientConnectionState::Connected;
        }));

        track.requestStop();
        track.stop();
        MD_EXPECT_TRUE(track.isWorkerJoined());
        track.release();

        master.stop();
        MD_EXPECT_TRUE(master.isWorkerJoined());
    }

    // L12: Multi-threaded start / stop / requestStop / send stress under sanitizers
    {
        UdsServer server;
        UdsClient client;
        client.setReconnectBackoffMs(20);

        std::atomic<bool> stopHammer{false};
        std::thread serverLifecycle([&] {
            for (int i = 0; i < 20 && !stopHammer.load(std::memory_order_relaxed); ++i) {
                (void)server.start(1, dir);
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                if ((i & 1) != 0) {
                    server.requestStop();
                }
                server.stop();
            }
        });
        std::thread clientLifecycle([&] {
            for (int i = 0; i < 25 && !stopHammer.load(std::memory_order_relaxed); ++i) {
                client.start(1, dir);
                std::this_thread::sleep_for(std::chrono::milliseconds(6));
                if ((i & 1) != 0) {
                    client.requestStop();
                }
                client.stop();
            }
        });
        std::thread sender([&] {
            protocol::HeartbeatPayloadV1 hb{};
            Uuid::generateV4().copyTo(hb.runtimeInstanceId);
            for (int i = 0; i < 200 && !stopHammer.load(std::memory_order_relaxed); ++i) {
                (void)client.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb));
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });

        serverLifecycle.join();
        clientLifecycle.join();
        stopHammer.store(true, std::memory_order_relaxed);
        sender.join();

        client.stop();
        server.stop();
        MD_EXPECT_TRUE(client.isWorkerJoined());
        MD_EXPECT_TRUE(server.isWorkerJoined());
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_uds_lifecycle\n";
        return 0;
    }
    return 1;
}
