#include "md/SessionRegistry.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unistd.h>
#include <unordered_map>

namespace md {

namespace {

constexpr uint16_t kMinSessionGroupId = 1u;
constexpr uint16_t kMaxSessionGroupId = 4u;
constexpr uint32_t kMinSampleRateHz = 8000u;
constexpr uint32_t kMaxSampleRateHz = 384000u;
constexpr uint16_t kMinChannels = 1u;
constexpr uint16_t kMaxChannels = 2u;
constexpr float kMinValidDb = -200.0f;
constexpr float kMaxValidDb = 120.0f;

constexpr uint16_t kValidRegistrationFlags =
    protocol::RegistrationFlags::kHasName |
    protocol::RegistrationFlags::kHasColour |
    protocol::RegistrationFlags::kIsMasterBus;

constexpr uint16_t kValidFeatureFlags =
    protocol::FeatureFlags::kIsPlaying |
    protocol::FeatureFlags::kIsBypassed |
    protocol::FeatureFlags::kIsSilent |
    protocol::FeatureFlags::kDawTimeValid;

constexpr uint32_t kValidHeartbeatFlags =
    static_cast<uint32_t>(protocol::FeatureFlags::kIsBypassed);

bool isValidDbValue(float v) noexcept {
    return std::isfinite(v) && v >= kMinValidDb && v <= kMaxValidDb;
}

bool isValidSampleRate(uint32_t sr) noexcept {
    return sr >= kMinSampleRateHz && sr <= kMaxSampleRateHz;
}

bool isValidChannelCount(uint16_t ch) noexcept {
    return ch >= kMinChannels && ch <= kMaxChannels;
}

} // namespace

std::size_t SessionRegistry::UuidHash::operator()(const Uuid& id) const noexcept {
    uint64_t h1 = 0;
    uint64_t h2 = 0;
    std::memcpy(&h1, id.bytes.data(), 8);
    std::memcpy(&h2, id.bytes.data() + 8, 8);
    return static_cast<std::size_t>(h1 ^ (h2 * 0x9e3779b97f4a7c15ULL));
}

SessionRegistry::SessionRegistry(uint32_t serverPid) noexcept
    : serverPid_(serverPid != 0 ? serverPid : static_cast<uint32_t>(::getpid())) {}

void SessionRegistry::setServerPid(uint32_t pid) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    serverPid_ = pid;
}

uint64_t SessionRegistry::steadyNowNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

std::string SessionRegistry::sanitizeTrackName(const char (&raw)[protocol::kTrackNameMaxBytes],
                                                 const Uuid& persistentUid) {
    std::string cleaned;
    cleaned.reserve(protocol::kTrackNameMaxBytes);
    for (std::size_t i = 0; i < protocol::kTrackNameMaxBytes && raw[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        // Strip ASCII C0 control characters and DEL (0x7F)
        if (c < 0x20u || c == 0x7Fu) {
            continue;
        }
        cleaned.push_back(static_cast<char>(c));
    }

    const bool onlySpaces = std::all_of(cleaned.begin(), cleaned.end(), [](unsigned char c) {
        return c == ' ';
    });
    if (cleaned.empty() || onlySpaces) {
        return "Track " + persistentUid.toShortHex(4);
    }
    return cleaned;
}

bool SessionRegistry::handlePacket(uint64_t connectionId,
                                   const RawPacket& packet,
                                   uint64_t nowNs,
                                   std::optional<protocol::MasterControlAckPayloadV1>& replyOut) {
    replyOut.reset();

    if (connectionId == 0 ||
        packet.header.magic != protocol::kProtocolMagic ||
        packet.header.protocolVersion != protocol::kProtocolVersion ||
        packet.header.payloadBytes != packet.payload.size() ||
        packet.payload.size() > protocol::kMaxPacketPayloadBytes) {
        return false;
    }

    const auto type = static_cast<protocol::MessageType>(packet.header.messageType);

    switch (type) {
    case protocol::MessageType::Register: {
        if (packet.payload.size() != sizeof(protocol::TrackRegistrationPayloadV1)) {
            return false;
        }
        protocol::TrackRegistrationPayloadV1 msg{};
        std::memcpy(&msg, packet.payload.data(), sizeof(msg));
        return handleRegistration(connectionId, msg, nowNs, replyOut);
    }
    case protocol::MessageType::MetadataUpdate: {
        if (packet.payload.size() != sizeof(protocol::TrackMetadataUpdatePayloadV1)) {
            return false;
        }
        protocol::TrackMetadataUpdatePayloadV1 msg{};
        std::memcpy(&msg, packet.payload.data(), sizeof(msg));
        return handleMetadataUpdate(connectionId, msg, nowNs);
    }
    case protocol::MessageType::FeatureFrame: {
        if (packet.payload.size() != sizeof(protocol::TrackFeaturePayloadV1)) {
            return false;
        }
        protocol::TrackFeaturePayloadV1 msg{};
        std::memcpy(&msg, packet.payload.data(), sizeof(msg));
        return handleFeatureFrame(connectionId, msg, nowNs);
    }
    case protocol::MessageType::Heartbeat: {
        if (packet.payload.size() != sizeof(protocol::HeartbeatPayloadV1)) {
            return false;
        }
        protocol::HeartbeatPayloadV1 msg{};
        std::memcpy(&msg, packet.payload.data(), sizeof(msg));
        return handleHeartbeat(connectionId, msg, nowNs, replyOut);
    }
    case protocol::MessageType::Disconnect: {
        if (packet.payload.size() != sizeof(protocol::HeartbeatPayloadV1)) {
            return false;
        }
        protocol::HeartbeatPayloadV1 msg{};
        std::memcpy(&msg, packet.payload.data(), sizeof(msg));
        return handleDisconnect(connectionId, msg);
    }
    case protocol::MessageType::MasterControlAck:
        // MasterControlAck is server->client only; reject if sent client->server
        return false;
    }
    return false;
}

bool SessionRegistry::handleRegistration(
    uint64_t connectionId,
    const protocol::TrackRegistrationPayloadV1& msg,
    uint64_t nowNs,
    std::optional<protocol::MasterControlAckPayloadV1>& ackOut) {
    ackOut.reset();
    const Uuid runtimeId = Uuid::fromBytes(msg.runtimeInstanceId);
    Uuid persistentUid = Uuid::fromBytes(msg.persistentTrackUid);

    if (connectionId == 0 ||
        runtimeId.isNull() ||
        persistentUid.isNull() ||
        msg.sessionGroupId < kMinSessionGroupId ||
        msg.sessionGroupId > kMaxSessionGroupId ||
        !isValidSampleRate(msg.sampleRate) ||
        !isValidChannelCount(msg.numChannels) ||
        (msg.flags & static_cast<uint16_t>(~kValidRegistrationFlags)) != 0u) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    // Policy: While a runtimeInstanceId is actively bound to connectionId C1,
    // a duplicate Register for that same runtimeInstanceId from a different
    // connectionId C2 != C1 is rejected deterministically without disturbing C1.
    auto existingIt = tracks_.find(runtimeId);
    if (existingIt != tracks_.end() && existingIt->second.connectionId != connectionId) {
        return false;
    }

    bool reassigned = false;
    {
        auto claimIt = persistentToRuntime_.find(persistentUid);
        if (claimIt != persistentToRuntime_.end() && claimIt->second != runtimeId) {
            // Another live runtimeInstanceId currently owns this persistentTrackUid -> duplicated track!
            do {
                persistentUid = Uuid::generateV4();
            } while (persistentToRuntime_.contains(persistentUid));
            reassigned = true;
        }
    }

    if (existingIt != tracks_.end() && existingIt->second.persistentTrackUid != persistentUid) {
        auto oldClaim = persistentToRuntime_.find(existingIt->second.persistentTrackUid);
        if (oldClaim != persistentToRuntime_.end() && oldClaim->second == runtimeId) {
            persistentToRuntime_.erase(oldClaim);
        }
    }

    TrackEntry& entry = tracks_[runtimeId];
    const bool isNew = (entry.registeredAtNs == 0);
    entry.runtimeInstanceId = runtimeId;
    entry.persistentTrackUid = persistentUid;
    entry.connectionId = connectionId;
    entry.hasHostName = (msg.flags & protocol::RegistrationFlags::kHasName) != 0u;
    entry.hasHostColour = (msg.flags & protocol::RegistrationFlags::kHasColour) != 0u;
    entry.isMasterBus = (msg.flags & protocol::RegistrationFlags::kIsMasterBus) != 0u;
    entry.displayName = sanitizeTrackName(msg.trackName, persistentUid);
    entry.colourArgb = entry.hasHostColour ? msg.colourArgb : 0xFF808080u;
    entry.sampleRate = msg.sampleRate;
    entry.hostPid = msg.hostPid;
    entry.numChannels = msg.numChannels;
    entry.sessionGroupId = msg.sessionGroupId;
    entry.manualRole = msg.manualRole;
    if (isNew) {
        entry.registeredAtNs = nowNs;
    }
    entry.lastSeenNs = nowNs;

    persistentToRuntime_[persistentUid] = runtimeId;

    protocol::MasterControlAckPayloadV1 ack{};
    runtimeId.copyTo(ack.targetRuntimeInstanceId);
    persistentUid.copyTo(ack.assignedPersistentUid);
    ack.serverTimestampNs = nowNs;
    ack.serverPid = serverPid_;
    ack.connectedTrackCount = static_cast<uint16_t>(std::min<std::size_t>(tracks_.size(), 65535u));
    ack.directiveFlags = protocol::DirectiveFlags::kHeartbeatAck;
    if (reassigned) {
        ack.directiveFlags = static_cast<uint16_t>(
            ack.directiveFlags | protocol::DirectiveFlags::kReassignPersistentUid);
    }
    ackOut = ack;
    return true;
}

bool SessionRegistry::handleMetadataUpdate(uint64_t connectionId,
                                           const protocol::TrackMetadataUpdatePayloadV1& msg,
                                           uint64_t nowNs) {
    const Uuid runtimeId = Uuid::fromBytes(msg.runtimeInstanceId);
    const Uuid persistentUid = Uuid::fromBytes(msg.persistentTrackUid);
    if (connectionId == 0 ||
        runtimeId.isNull() ||
        persistentUid.isNull() ||
        (msg.flags & static_cast<uint16_t>(~kValidRegistrationFlags)) != 0u) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tracks_.find(runtimeId);
    if (it == tracks_.end()) {
        return false;
    }
    TrackEntry& entry = it->second;
    if (entry.connectionId != connectionId || entry.persistentTrackUid != persistentUid) {
        return false;
    }

    entry.hasHostName = (msg.flags & protocol::RegistrationFlags::kHasName) != 0u;
    entry.hasHostColour = (msg.flags & protocol::RegistrationFlags::kHasColour) != 0u;
    entry.displayName = sanitizeTrackName(msg.trackName, entry.persistentTrackUid);
    if (entry.hasHostColour) {
        entry.colourArgb = msg.colourArgb;
    }
    entry.manualRole = msg.manualRole;
    entry.lastSeenNs = nowNs;
    return true;
}

bool SessionRegistry::handleFeatureFrame(uint64_t connectionId,
                                         const protocol::TrackFeaturePayloadV1& msg,
                                         uint64_t nowNs) {
    const Uuid runtimeId = Uuid::fromBytes(msg.runtimeInstanceId);
    const Uuid persistentUid = Uuid::fromBytes(msg.persistentTrackUid);
    if (connectionId == 0 ||
        runtimeId.isNull() ||
        persistentUid.isNull() ||
        !isValidSampleRate(msg.sampleRate) ||
        !isValidChannelCount(msg.numChannels) ||
        (msg.flags & static_cast<uint16_t>(~kValidFeatureFlags)) != 0u) {
        return false;
    }

    if (!std::isfinite(msg.dawTimeSec) ||
        !isValidDbValue(msg.rmsDb[0]) || !isValidDbValue(msg.rmsDb[1]) ||
        !isValidDbValue(msg.peakDb[0]) || !isValidDbValue(msg.peakDb[1])) {
        return false;
    }
    for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
        if (!isValidDbValue(msg.bandEnergyDb[b])) {
            return false;
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tracks_.find(runtimeId);
    if (it == tracks_.end()) {
        return false;
    }
    TrackEntry& entry = it->second;
    if (entry.connectionId != connectionId || entry.persistentTrackUid != persistentUid) {
        return false;
    }

    entry.hasFeatureFrame = true;
    entry.lastSeenNs = nowNs;
    entry.frameCount += 1;
    entry.droppedAudioSamples = msg.droppedAudioSamples;
    entry.dawTimeSec = msg.dawTimeSec;
    entry.sampleRate = msg.sampleRate;
    entry.numChannels = msg.numChannels;
    entry.featureFlags = msg.flags;
    entry.rmsDb = {msg.rmsDb[0], msg.rmsDb[1]};
    entry.peakDb = {msg.peakDb[0], msg.peakDb[1]};
    for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
        entry.bandEnergyDb[b] = msg.bandEnergyDb[b];
    }
    return true;
}

bool SessionRegistry::handleHeartbeat(
    uint64_t connectionId,
    const protocol::HeartbeatPayloadV1& msg,
    uint64_t nowNs,
    std::optional<protocol::MasterControlAckPayloadV1>& ackOut) {
    ackOut.reset();
    const Uuid runtimeId = Uuid::fromBytes(msg.runtimeInstanceId);
    if (connectionId == 0 ||
        runtimeId.isNull() ||
        (msg.flags & ~kValidHeartbeatFlags) != 0u) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tracks_.find(runtimeId);
    if (it == tracks_.end() || it->second.connectionId != connectionId) {
        return false;
    }

    it->second.lastSeenNs = nowNs;

    protocol::MasterControlAckPayloadV1 ack{};
    runtimeId.copyTo(ack.targetRuntimeInstanceId);
    it->second.persistentTrackUid.copyTo(ack.assignedPersistentUid);
    ack.serverTimestampNs = nowNs;
    ack.serverPid = serverPid_;
    ack.connectedTrackCount = static_cast<uint16_t>(std::min<std::size_t>(tracks_.size(), 65535u));
    ack.directiveFlags = protocol::DirectiveFlags::kHeartbeatAck;
    ackOut = ack;
    return true;
}

bool SessionRegistry::handleDisconnect(uint64_t connectionId,
                                       const protocol::HeartbeatPayloadV1& msg) {
    const Uuid runtimeId = Uuid::fromBytes(msg.runtimeInstanceId);
    if (connectionId == 0 ||
        runtimeId.isNull() ||
        (msg.flags & ~kValidHeartbeatFlags) != 0u) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tracks_.find(runtimeId);
    if (it == tracks_.end() || it->second.connectionId != connectionId) {
        return false;
    }
    removeTrackLocked(runtimeId);
    return true;
}

void SessionRegistry::onConnectionClosed(uint64_t connectionId) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Uuid> toRemove;
    for (const auto& [runtimeId, entry] : tracks_) {
        if (entry.connectionId == connectionId) {
            toRemove.push_back(runtimeId);
        }
    }
    for (const auto& id : toRemove) {
        removeTrackLocked(id);
    }
}

std::size_t SessionRegistry::pruneStale(uint64_t nowNs, uint64_t timeoutNs) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Uuid> stale;
    for (const auto& [runtimeId, entry] : tracks_) {
        if (nowNs >= entry.lastSeenNs && (nowNs - entry.lastSeenNs) > timeoutNs) {
            stale.push_back(runtimeId);
        }
    }
    for (const auto& id : stale) {
        removeTrackLocked(id);
    }
    return stale.size();
}

void SessionRegistry::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    tracks_.clear();
    persistentToRuntime_.clear();
}

void SessionRegistry::removeTrackLocked(const Uuid& runtimeId) {
    auto it = tracks_.find(runtimeId);
    if (it == tracks_.end()) {
        return;
    }
    auto claimIt = persistentToRuntime_.find(it->second.persistentTrackUid);
    if (claimIt != persistentToRuntime_.end() && claimIt->second == runtimeId) {
        persistentToRuntime_.erase(claimIt);
    }
    tracks_.erase(it);
}

std::size_t SessionRegistry::trackCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return tracks_.size();
}

std::optional<TrackEntry> SessionRegistry::findByRuntimeId(const Uuid& runtimeId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tracks_.find(runtimeId);
    if (it == tracks_.end()) {
        return std::nullopt;
    }
    return it->second;
}

SessionSnapshot SessionRegistry::snapshot(uint64_t nowNs) const {
    std::lock_guard<std::mutex> lock(mutex_);
    SessionSnapshot snap;
    snap.generatedAtNs = nowNs;
    snap.serverPid = serverPid_;
    snap.tracks.reserve(tracks_.size());

    for (const auto& [id, entry] : tracks_) {
        (void)id;
        snap.tracks.push_back(entry);
    }

    std::sort(snap.tracks.begin(), snap.tracks.end(), [](const TrackEntry& a, const TrackEntry& b) {
        if (a.registeredAtNs != b.registeredAtNs) {
            return a.registeredAtNs < b.registeredAtNs;
        }
        return a.runtimeInstanceId < b.runtimeInstanceId;
    });

    std::unordered_map<std::string, int> nameTotals;
    for (const auto& t : snap.tracks) {
        nameTotals[t.displayName] += 1;
    }
    std::unordered_map<std::string, int> nameSeen;
    for (auto& t : snap.tracks) {
        if (nameTotals[t.displayName] > 1) {
            const int idx = ++nameSeen[t.displayName];
            t.disambiguatedName = t.displayName + " #" + std::to_string(idx);
        } else {
            t.disambiguatedName = t.displayName;
        }
    }

    return snap;
}

} // namespace md
