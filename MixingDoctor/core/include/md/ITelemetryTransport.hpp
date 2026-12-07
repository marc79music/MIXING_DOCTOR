#pragma once

#include "md/Protocol.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace md {

enum class TransportBindStatus {
    Ok = 0,
    GroupConflict,
    PermissionError,
    PathTooLong,
    SocketError
};

enum class ClientConnectionState {
    Disconnected = 0,
    Connecting,
    Connected,
    Reconnecting
};

struct RawPacket {
    protocol::PacketHeader header{};
    std::vector<uint8_t> payload;
};

using ServerPacketCallback = std::function<void(uint64_t connectionId, const RawPacket& packet)>;
using ServerDisconnectCallback = std::function<void(uint64_t connectionId)>;
using ClientPacketCallback = std::function<void(const RawPacket& packet)>;
using ClientStateCallback = std::function<void(ClientConnectionState newState)>;

/**
 * Abstract server-side telemetry transport (allows swapping AF_UNIX AUv2 for AUv3 App Group IPC later).
 */
class ITelemetryServerTransport {
public:
    virtual ~ITelemetryServerTransport() = default;

    [[nodiscard]] virtual TransportBindStatus start(uint16_t sessionGroupId,
                                                    const std::string& overrideDir = {}) = 0;
    virtual void requestStop() noexcept {}
    virtual void stop() noexcept = 0;

    [[nodiscard]] virtual bool sendToConnection(uint64_t connectionId,
                                                protocol::MessageType type,
                                                const void* payload,
                                                uint32_t payloadBytes) = 0;

    [[nodiscard]] virtual std::string resolvedSocketPath() const = 0;
    [[nodiscard]] virtual TransportBindStatus lastBindStatus() const noexcept = 0;
};

/**
 * Abstract client-side telemetry transport (non-realtime background worker thread only).
 */
class ITelemetryClientTransport {
public:
    virtual ~ITelemetryClientTransport() = default;

    virtual void setCallbacks(ClientPacketCallback onPacket, ClientStateCallback onStateChange) = 0;
    virtual void setReconnectBackoffMs(int ms) noexcept { (void)ms; }

    virtual void start(uint16_t sessionGroupId, const std::string& overrideDir = {}) = 0;
    virtual void requestStop() noexcept {}
    virtual void stop() noexcept = 0;

    [[nodiscard]] virtual bool sendPacket(protocol::MessageType type,
                                          const void* payload,
                                          uint32_t payloadBytes) = 0;
    virtual bool waitUntilTxDrained(int timeoutMs) noexcept {
        (void)timeoutMs;
        return true;
    }

    [[nodiscard]] virtual ClientConnectionState connectionState() const noexcept = 0;
    [[nodiscard]] virtual std::string resolvedSocketPath() const = 0;
    [[nodiscard]] virtual uint64_t droppedTxPackets() const noexcept { return 0; }
};

} // namespace md
