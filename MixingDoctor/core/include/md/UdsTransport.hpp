#pragma once

#include "md/ITelemetryTransport.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace md {

struct SocketPathResolution {
    std::string directory;
    std::string socketPath;
    std::string lockPath;
    bool valid = false;
    std::string diagnostic;
};

/**
 * Resolves and validates a private (0700) user-owned directory for AF_UNIX sockets,
 * respecting macOS sun_path (104-byte) limits and symlink/ownership checks.
 */
[[nodiscard]] SocketPathResolution resolveAndPrepareSocketPaths(
    uint16_t sessionGroupId,
    const std::string& overrideDir = {});

/**
 * Non-realtime AF_UNIX SOCK_STREAM server with flock() lock-file arbitration,
 * peer UID verification (getpeereid on macOS / SO_PEERCRED on Linux),
 * bounded poll() timeouts, and cooperative shutdown.
 */
class UdsServer final : public ITelemetryServerTransport {
public:
    UdsServer() = default;
    ~UdsServer() override;

    UdsServer(const UdsServer&) = delete;
    UdsServer& operator=(const UdsServer&) = delete;

    void setCallbacks(ServerPacketCallback onPacket, ServerDisconnectCallback onDisconnect);

    [[nodiscard]] TransportBindStatus start(uint16_t sessionGroupId,
                                            const std::string& overrideDir = {}) override;
    void stop() noexcept override;

    [[nodiscard]] bool sendToConnection(uint64_t connectionId,
                                        protocol::MessageType type,
                                        const void* payload,
                                        uint32_t payloadBytes) override;

    [[nodiscard]] std::string resolvedSocketPath() const override;
    [[nodiscard]] TransportBindStatus lastBindStatus() const noexcept override;
    [[nodiscard]] std::size_t activeConnectionCount() const noexcept;
    [[nodiscard]] std::string diagnosticLog() const;

private:
    struct ClientConn {
        uint64_t id = 0;
        int fd = -1;
        std::vector<uint8_t> rxBuffer;
        std::deque<std::vector<uint8_t>> txQueue;
        std::size_t txHeadOffset = 0;
        bool closing = false;
    };

    void runLoop();
    void acceptPendingClients();
    void handleClientReadable(ClientConn& conn);
    void handleClientWritable(ClientConn& conn);
    void drainOutboundQueueIntoClients();
    void cleanupSocketAndLock() noexcept;

    ServerPacketCallback onPacket_;
    ServerDisconnectCallback onDisconnect_;

    int listenFd_ = -1;
    int lockFd_ = -1;
    bool ownsSocketAndLock_ = false;
    uint32_t txSeq_ = 1;
    uint64_t nextConnId_ = 1;
    std::string socketPath_;
    std::string lockPath_;
    std::string diagnostic_;
    std::atomic<TransportBindStatus> bindStatus_{TransportBindStatus::Ok};

    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> running_{false};
    std::atomic<std::size_t> activeConnCount_{0};
    std::thread worker_;

    mutable std::mutex stateMutex_;
    std::unordered_map<uint64_t, ClientConn> clients_;
    struct OutboundItem {
        uint64_t connId = 0;
        std::vector<uint8_t> bytes;
    };
    std::mutex outboundMutex_;
    std::deque<OutboundItem> outboundQueue_;
};

/**
 * Non-realtime AF_UNIX SOCK_STREAM auto-reconnecting client.
 * Never blocks indefinitely; uses bounded poll() + wake pipe + cooperative join().
 *
 * Producer safety:
 *  - sendPacket() is multi-producer thread-safe (MPSC): callers acquire txMutex_,
 *    re-check connection/stop state under txMutex_ (eliminating TOCTOU races with
 *    disconnect/stop), serialize sequence assignment & enqueueing, and signal wakePipe_.
 *  - Single I/O worker thread flushes txQueue_ under txMutex_.
 */
class UdsClient final : public ITelemetryClientTransport {
public:
    UdsClient() = default;
    ~UdsClient() override;

    UdsClient(const UdsClient&) = delete;
    UdsClient& operator=(const UdsClient&) = delete;

    void setCallbacks(ClientPacketCallback onPacket, ClientStateCallback onStateChange) override;
    void setReconnectBackoffMs(int ms) noexcept override;

    void start(uint16_t sessionGroupId, const std::string& overrideDir = {}) override;
    void stop() noexcept override;

    [[nodiscard]] bool sendPacket(protocol::MessageType type,
                                  const void* payload,
                                  uint32_t payloadBytes) override;
    bool waitUntilTxDrained(int timeoutMs) noexcept override;

    [[nodiscard]] ClientConnectionState connectionState() const noexcept override;
    [[nodiscard]] std::string resolvedSocketPath() const override;
    [[nodiscard]] uint64_t droppedTxPackets() const noexcept override;

private:
    void runLoop();
    void setState(ClientConnectionState next);
    bool tryConnectOnce();
    void closeFd() noexcept;
    void openWakePipe() noexcept;
    void closeWakePipe() noexcept;
    void signalWakePipe() noexcept;
    void drainWakePipe() noexcept;
    bool flushTx();
    bool readRx();

    ClientPacketCallback onPacket_;
    ClientStateCallback onStateChange_;

    uint16_t sessionGroupId_ = 1;
    std::string overrideDir_;
    std::string socketPath_;

    int fd_ = -1;
    int wakePipe_[2]{-1, -1};
    int reconnectBackoffMs_ = 1000;
    std::atomic<ClientConnectionState> state_{ClientConnectionState::Disconnected};
    std::atomic<bool> stopRequested_{false};
    std::atomic<uint64_t> droppedTxPackets_{0};
    std::thread worker_;

    mutable std::mutex txMutex_;
    std::condition_variable txDrainedCv_;
    uint32_t txSeq_ = 1;
    std::deque<std::vector<uint8_t>> txQueue_;
    std::size_t txHeadOffset_ = 0;
    std::vector<uint8_t> rxBuffer_;
};

} // namespace md
