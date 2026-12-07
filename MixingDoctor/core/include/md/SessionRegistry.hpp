#pragma once

#include "md/ITelemetryTransport.hpp"
#include "md/Protocol.hpp"
#include "md/Uuid.hpp"

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace md {

struct TrackEntry {
    Uuid runtimeInstanceId{};
    Uuid persistentTrackUid{};
    uint64_t connectionId = 0;

    std::string displayName;
    std::string disambiguatedName;
    uint32_t colourArgb = 0xFF808080u;
    bool hasHostName = false;
    bool hasHostColour = false;

    uint32_t sampleRate = 48000;
    uint32_t hostPid = 0;
    uint16_t numChannels = 2;
    uint16_t sessionGroupId = 1;
    uint16_t manualRole = 0;
    bool isMasterBus = false;

    uint64_t registeredAtNs = 0;
    uint64_t lastSeenNs = 0;
    uint64_t frameCount = 0;
    uint64_t droppedAudioSamples = 0;

    bool hasFeatureFrame = false;
    double dawTimeSec = 0.0;
    uint16_t featureFlags = 0;
    std::array<float, 2> rmsDb{-120.0f, -120.0f};
    std::array<float, 2> peakDb{-120.0f, -120.0f};
    std::array<float, protocol::kNumBasicBands> bandEnergyDb{
        -120.0f, -120.0f, -120.0f, -120.0f, -120.0f, -120.0f, -120.0f, -120.0f};
};

struct SessionSnapshot {
    uint64_t generatedAtNs = 0;
    uint32_t serverPid = 0;
    std::vector<TrackEntry> tracks;
};

/**
 * Thread-safe central session registry managing 3-tier track identity,
 * strict per-connection ownership, duplicate runtime/persistent UID rules,
 * strict packet validation prior to state mutation, metadata fallback,
 * feature aggregation, and stale heartbeat pruning.
 *
 * Pre-Mutation Validation & Ownership Rules:
 *  - Every packet validates connectionId != 0, magic, version, exact payload size,
 *    and rejects client->server MasterControlAck or unknown message types.
 *  - Register strictly requires non-null runtimeInstanceId, non-null persistentTrackUid,
 *    sessionGroupId in [1..4] (zero clamping), sampleRate in [8000..384000],
 *    numChannels in {1, 2}, valid registration flags, and sanitized trackName.
 *  - FeatureFrame strictly requires finite values, valid audio dB ranges,
 *    sampleRate in [8000..384000], numChannels in {1, 2}, and valid feature flags.
 *  - While a runtimeInstanceId is actively bound to connectionId C1, any
 *    Register attempt for that same runtimeInstanceId from a different
 *    connectionId C2 != C1 is rejected without disturbing C1 or mutating state.
 *  - MetadataUpdate, FeatureFrame, Heartbeat, and Disconnect are accepted ONLY
 *    when the target runtimeInstanceId is registered AND its stored
 *    connectionId equals the incoming packet's connectionId (and for
 *    MetadataUpdate/FeatureFrame, persistentTrackUid also matches).
 */
class SessionRegistry {
public:
    static constexpr uint64_t kDefaultStaleTimeoutNs = 2'500'000'000ULL; // 2.5 seconds

    explicit SessionRegistry(uint32_t serverPid = 0) noexcept;

    void setServerPid(uint32_t pid) noexcept;

    /**
     * Validates and processes an incoming decoded packet from `connectionId`.
     * Returns true if the packet was valid and accepted (or no-op Ack), false if
     * malformed, unauthorized, or rejected due to connection-ownership rules.
     * Optionally emits a MasterControlAckPayloadV1 response via `replyOut`.
     */
    bool handlePacket(uint64_t connectionId,
                      const RawPacket& packet,
                      uint64_t nowNs,
                      std::optional<protocol::MasterControlAckPayloadV1>& replyOut);

    void onConnectionClosed(uint64_t connectionId);
    std::size_t pruneStale(uint64_t nowNs, uint64_t timeoutNs = kDefaultStaleTimeoutNs);
    void clear();

    [[nodiscard]] std::size_t trackCount() const;
    [[nodiscard]] std::optional<TrackEntry> findByRuntimeId(const Uuid& runtimeId) const;
    [[nodiscard]] SessionSnapshot snapshot(uint64_t nowNs) const;

    [[nodiscard]] static uint64_t steadyNowNs() noexcept;

private:
    struct UuidHash {
        std::size_t operator()(const Uuid& id) const noexcept;
    };

    bool handleRegistration(uint64_t connectionId,
                            const protocol::TrackRegistrationPayloadV1& msg,
                            uint64_t nowNs,
                            std::optional<protocol::MasterControlAckPayloadV1>& ackOut);
    bool handleMetadataUpdate(uint64_t connectionId,
                              const protocol::TrackMetadataUpdatePayloadV1& msg,
                              uint64_t nowNs);
    bool handleFeatureFrame(uint64_t connectionId,
                            const protocol::TrackFeaturePayloadV1& msg,
                            uint64_t nowNs);
    bool handleHeartbeat(uint64_t connectionId,
                         const protocol::HeartbeatPayloadV1& msg,
                         uint64_t nowNs,
                         std::optional<protocol::MasterControlAckPayloadV1>& ackOut);
    bool handleDisconnect(uint64_t connectionId,
                          const protocol::HeartbeatPayloadV1& msg);

    void removeTrackLocked(const Uuid& runtimeId);
    static std::string sanitizeTrackName(const char (&raw)[protocol::kTrackNameMaxBytes],
                                         const Uuid& persistentUid);

    mutable std::mutex mutex_;
    uint32_t serverPid_ = 0;
    std::unordered_map<Uuid, TrackEntry, UuidHash> tracks_;
    std::unordered_map<Uuid, Uuid, UuidHash> persistentToRuntime_;
};

} // namespace md
