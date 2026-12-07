#include "md/SessionRegistry.hpp"
#include "md/UdsTransport.hpp"
#include "TestHarness.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace {

std::string makeUniqueTestDir(const char* suffix) {
    const std::string dir = "/tmp/md_t_" + std::to_string(static_cast<unsigned long>(::getpid())) +
                            "_" + suffix;
    std::filesystem::remove_all(dir);
    return dir;
}

template <typename Pred>
bool waitUntil(Pred&& pred, int timeoutMs = 2000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return pred();
}

} // namespace

int main() {
    using namespace md;

    const std::string dir1 = makeUniqueTestDir("uds1");

    // 1. Client started before server -> auto-connect once server binds + bidirectional Ack + reconnect
    {
        UdsServer server;
        SessionRegistry registry;
        server.setCallbacks(
            [&](uint64_t connId, const RawPacket& pkt) {
                std::optional<protocol::MasterControlAckPayloadV1> ack;
                if (registry.handlePacket(connId, pkt, SessionRegistry::steadyNowNs(), ack) &&
                    ack.has_value()) {
                    (void)server.sendToConnection(
                        connId, protocol::MessageType::MasterControlAck, &*ack, sizeof(*ack));
                }
            },
            [&](uint64_t connId) { registry.onConnectionClosed(connId); });

        UdsClient client1;
        UdsClient client2;
        client1.setReconnectBackoffMs(40);
        client2.setReconnectBackoffMs(40);

        const Uuid r1 = Uuid::generateV4();
        const Uuid r2 = Uuid::generateV4();
        const Uuid sharedUid = Uuid::generateV4();
        std::atomic<int> totalAcks{0};
        std::atomic<int> totalReassigned{0};

        auto makeClientCallbacks = [&](UdsClient& client, const Uuid& runtimeId, const char* name) {
            client.setCallbacks(
                [&](const RawPacket& pkt) {
                    if (pkt.header.messageType ==
                            static_cast<uint16_t>(protocol::MessageType::MasterControlAck) &&
                        pkt.payload.size() == sizeof(protocol::MasterControlAckPayloadV1)) {
                        protocol::MasterControlAckPayloadV1 ack{};
                        std::memcpy(&ack, pkt.payload.data(), sizeof(ack));
                        totalAcks.fetch_add(1, std::memory_order_relaxed);
                        if ((ack.directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid) != 0u) {
                            totalReassigned.fetch_add(1, std::memory_order_relaxed);
                        }
                    }
                },
                [&, runtimeId, name](ClientConnectionState st) {
                    if (st == ClientConnectionState::Connected) {
                        protocol::TrackRegistrationPayloadV1 reg{};
                        runtimeId.copyTo(reg.runtimeInstanceId);
                        sharedUid.copyTo(reg.persistentTrackUid);
                        std::strncpy(reg.trackName, name, sizeof(reg.trackName) - 1);
                        reg.flags = protocol::RegistrationFlags::kHasName;
                        (void)client.sendPacket(protocol::MessageType::Register, &reg, sizeof(reg));
                    }
                });
        };

        makeClientCallbacks(client1, r1, "Kick");
        makeClientCallbacks(client2, r2, "Kick Copy");

        // Start clients BEFORE server exists
        client1.start(1, dir1);
        client2.start(1, dir1);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        MD_EXPECT_TRUE(client1.connectionState() != ClientConnectionState::Connected);

        // Now start Master server
        MD_EXPECT_EQ(server.start(1, dir1), TransportBindStatus::Ok);
        MD_EXPECT_TRUE(waitUntil([&] {
            return registry.trackCount() == 2u && totalAcks.load() >= 2 && totalReassigned.load() == 1;
        }));

        // Duplicate Master on same Group 1 must report GroupConflict
        UdsServer conflictServer;
        MD_EXPECT_EQ(conflictServer.start(1, dir1), TransportBindStatus::GroupConflict);

        // Stop server and restart -> clients must auto-reconnect cleanly
        server.stop();
        registry.clear();
        MD_EXPECT_TRUE(waitUntil([&] {
            return client1.connectionState() != ClientConnectionState::Connected &&
                   client2.connectionState() != ClientConnectionState::Connected;
        }));

        MD_EXPECT_EQ(server.start(1, dir1), TransportBindStatus::Ok);
        MD_EXPECT_TRUE(waitUntil([&] { return registry.trackCount() == 2u; }));

        client1.stop();
        client2.stop();
        MD_EXPECT_TRUE(waitUntil([&] { return registry.trackCount() == 0u; }));
        server.stop();
    }

    // 2. Malformed/oversized header rejection without crashing server
    {
        UdsServer server;
        MD_EXPECT_EQ(server.start(2, dir1), TransportBindStatus::Ok);
        const std::string sockPath = server.resolvedSocketPath();

        const int rawFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        MD_EXPECT_TRUE(rawFd >= 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, sockPath.c_str(), sockPath.size() + 1);
        MD_EXPECT_EQ(::connect(rawFd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)), 0);

        // Send bogus magic
        protocol::PacketHeader badHdr{};
        badHdr.magic = 0xDEADBEEFu;
        badHdr.protocolVersion = 1;
        badHdr.payloadBytes = 16;
        (void)::send(rawFd, &badHdr, sizeof(badHdr), 0);

        MD_EXPECT_TRUE(waitUntil([&] { return server.activeConnectionCount() == 0u; }));
        ::close(rawFd);
        server.stop();
    }

    std::filesystem::remove_all(dir1);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_uds_transport\n";
        return 0;
    }
    return 1;
}
