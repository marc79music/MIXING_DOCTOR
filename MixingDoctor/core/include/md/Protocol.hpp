#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace md::protocol {

inline constexpr uint32_t kProtocolMagic = 0x4D444F43u; // 'MDOC'
inline constexpr uint16_t kProtocolVersion = 1u;
inline constexpr uint32_t kMaxPacketPayloadBytes = 4096u;
inline constexpr std::size_t kTrackNameMaxBytes = 64u;
inline constexpr std::size_t kNumBasicBands = 8u;

enum class MessageType : uint16_t {
    Register = 1,
    MetadataUpdate = 2,
    FeatureFrame = 3,
    Heartbeat = 4,
    MasterControlAck = 5,
    Disconnect = 6
};

namespace RegistrationFlags {
inline constexpr uint16_t kHasName = 1u << 0;
inline constexpr uint16_t kHasColour = 1u << 1;
inline constexpr uint16_t kIsMasterBus = 1u << 2;
} // namespace RegistrationFlags

namespace FeatureFlags {
inline constexpr uint16_t kIsPlaying = 1u << 0;
inline constexpr uint16_t kIsBypassed = 1u << 1;
inline constexpr uint16_t kIsSilent = 1u << 2;
inline constexpr uint16_t kDawTimeValid = 1u << 3;
} // namespace FeatureFlags

namespace DirectiveFlags {
inline constexpr uint16_t kReassignPersistentUid = 1u << 0;
inline constexpr uint16_t kHeartbeatAck = 1u << 1;
inline constexpr uint16_t kSessionConflict = 1u << 2;
} // namespace DirectiveFlags

struct alignas(8) PacketHeader {
    uint32_t magic;
    uint16_t protocolVersion;
    uint16_t messageType;
    uint32_t payloadBytes;
    uint32_t sequenceNumber;
};

struct alignas(8) TrackRegistrationPayloadV1 {
    uint8_t runtimeInstanceId[16];
    uint8_t persistentTrackUid[16];
    char trackName[kTrackNameMaxBytes];
    uint32_t colourArgb;
    uint32_t sampleRate;
    uint32_t hostPid;
    uint16_t numChannels;
    uint16_t sessionGroupId;
    uint16_t manualRole;
    uint16_t flags;
    uint8_t reserved[4];
};

struct alignas(8) TrackMetadataUpdatePayloadV1 {
    uint8_t runtimeInstanceId[16];
    uint8_t persistentTrackUid[16];
    char trackName[kTrackNameMaxBytes];
    uint32_t colourArgb;
    uint16_t manualRole;
    uint16_t flags;
};

struct alignas(8) TrackFeaturePayloadV1 {
    uint8_t runtimeInstanceId[16];
    uint8_t persistentTrackUid[16];
    uint64_t steadyTimestampNs;
    double dawTimeSec;
    uint64_t droppedAudioSamples;
    float rmsDb[2];
    float peakDb[2];
    float bandEnergyDb[kNumBasicBands];
    uint32_t sampleRate;
    uint16_t numChannels;
    uint16_t flags;
};

struct alignas(8) MasterControlAckPayloadV1 {
    uint8_t targetRuntimeInstanceId[16];
    uint8_t assignedPersistentUid[16];
    uint64_t serverTimestampNs;
    uint32_t serverPid;
    uint16_t connectedTrackCount;
    uint16_t directiveFlags;
};

struct alignas(8) HeartbeatPayloadV1 {
    uint8_t runtimeInstanceId[16];
    uint64_t steadyTimestampNs;
    uint32_t flags;
    uint32_t reserved;
};

static_assert(sizeof(PacketHeader) == 16, "PacketHeader must be exactly 16 bytes");
static_assert(sizeof(TrackRegistrationPayloadV1) == 120, "TrackRegistrationPayloadV1 must be 120 bytes");
static_assert(sizeof(TrackMetadataUpdatePayloadV1) == 104, "TrackMetadataUpdatePayloadV1 must be 104 bytes");
static_assert(sizeof(TrackFeaturePayloadV1) == 112, "TrackFeaturePayloadV1 must be 112 bytes");
static_assert(sizeof(MasterControlAckPayloadV1) == 48, "MasterControlAckPayloadV1 must be 48 bytes");
static_assert(sizeof(HeartbeatPayloadV1) == 32, "HeartbeatPayloadV1 must be 32 bytes");

static_assert(std::is_trivially_copyable_v<PacketHeader>);
static_assert(std::is_trivially_copyable_v<TrackRegistrationPayloadV1>);
static_assert(std::is_trivially_copyable_v<TrackMetadataUpdatePayloadV1>);
static_assert(std::is_trivially_copyable_v<TrackFeaturePayloadV1>);
static_assert(std::is_trivially_copyable_v<MasterControlAckPayloadV1>);
static_assert(std::is_trivially_copyable_v<HeartbeatPayloadV1>);

} // namespace md::protocol
