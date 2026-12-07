#include "md/SessionRegistry.hpp"
#include "TestHarness.hpp"

#include <cstring>
#include <iostream>
#include <limits>

namespace {

md::RawPacket makeRegPacket(const md::Uuid& runtimeId,
                              const md::Uuid& persistentUid,
                              const char* name,
                              uint32_t colourArgb = 0xFF336699u,
                              bool hasName = true,
                              bool hasColour = true,
                              uint16_t groupId = 1) {
    md::protocol::TrackRegistrationPayloadV1 msg{};
    runtimeId.copyTo(msg.runtimeInstanceId);
    persistentUid.copyTo(msg.persistentTrackUid);
    if (name != nullptr) {
        std::strncpy(msg.trackName, name, md::protocol::kTrackNameMaxBytes - 1);
    }
    msg.colourArgb = colourArgb;
    msg.sampleRate = 48000;
    msg.hostPid = 1234;
    msg.numChannels = 2;
    msg.sessionGroupId = groupId;
    if (hasName) msg.flags |= md::protocol::RegistrationFlags::kHasName;
    if (hasColour) msg.flags |= md::protocol::RegistrationFlags::kHasColour;

    md::RawPacket pkt;
    pkt.header.magic = md::protocol::kProtocolMagic;
    pkt.header.protocolVersion = md::protocol::kProtocolVersion;
    pkt.header.messageType = static_cast<uint16_t>(md::protocol::MessageType::Register);
    pkt.header.payloadBytes = sizeof(msg);
    pkt.payload.resize(sizeof(msg));
    std::memcpy(pkt.payload.data(), &msg, sizeof(msg));
    return pkt;
}

md::RawPacket makeMetadataPacket(const md::Uuid& runtimeId,
                                   const md::Uuid& persistentUid,
                                   const char* name,
                                   uint32_t colourArgb,
                                   uint16_t manualRole = 0) {
    md::protocol::TrackMetadataUpdatePayloadV1 meta{};
    runtimeId.copyTo(meta.runtimeInstanceId);
    persistentUid.copyTo(meta.persistentTrackUid);
    if (name != nullptr) {
        std::strncpy(meta.trackName, name, sizeof(meta.trackName) - 1);
    }
    meta.colourArgb = colourArgb;
    meta.manualRole = manualRole;
    meta.flags = md::protocol::RegistrationFlags::kHasName |
                 md::protocol::RegistrationFlags::kHasColour;

    md::RawPacket pkt;
    pkt.header.magic = md::protocol::kProtocolMagic;
    pkt.header.protocolVersion = md::protocol::kProtocolVersion;
    pkt.header.messageType = static_cast<uint16_t>(md::protocol::MessageType::MetadataUpdate);
    pkt.header.payloadBytes = sizeof(meta);
    pkt.payload.resize(sizeof(meta));
    std::memcpy(pkt.payload.data(), &meta, sizeof(meta));
    return pkt;
}

md::RawPacket makeFeaturePacket(const md::Uuid& runtimeId,
                                  const md::Uuid& persistentUid,
                                  float rmsL,
                                  float peakL) {
    md::protocol::TrackFeaturePayloadV1 msg{};
    runtimeId.copyTo(msg.runtimeInstanceId);
    persistentUid.copyTo(msg.persistentTrackUid);
    msg.rmsDb[0] = rmsL;
    msg.rmsDb[1] = rmsL;
    msg.peakDb[0] = peakL;
    msg.peakDb[1] = peakL;
    msg.sampleRate = 48000;
    msg.numChannels = 2;

    md::RawPacket pkt;
    pkt.header.magic = md::protocol::kProtocolMagic;
    pkt.header.protocolVersion = md::protocol::kProtocolVersion;
    pkt.header.messageType = static_cast<uint16_t>(md::protocol::MessageType::FeatureFrame);
    pkt.header.payloadBytes = sizeof(msg);
    pkt.payload.resize(sizeof(msg));
    std::memcpy(pkt.payload.data(), &msg, sizeof(msg));
    return pkt;
}

md::RawPacket makeHeartbeatPacket(md::protocol::MessageType type,
                                    const md::Uuid& runtimeId,
                                    uint64_t tsNs = 1000) {
    md::protocol::HeartbeatPayloadV1 msg{};
    runtimeId.copyTo(msg.runtimeInstanceId);
    msg.steadyTimestampNs = tsNs;

    md::RawPacket pkt;
    pkt.header.magic = md::protocol::kProtocolMagic;
    pkt.header.protocolVersion = md::protocol::kProtocolVersion;
    pkt.header.messageType = static_cast<uint16_t>(type);
    pkt.header.payloadBytes = sizeof(msg);
    pkt.payload.resize(sizeof(msg));
    std::memcpy(pkt.payload.data(), &msg, sizeof(msg));
    return pkt;
}

} // namespace

int main() {
    using namespace md;

    // 1. Registration, fallback missing name, metadata update, feature update
    {
        SessionRegistry reg(999);
        const Uuid r1 = Uuid::generateV4();
        const Uuid p1 = Uuid::generateV4();

        std::optional<protocol::MasterControlAckPayloadV1> ack;
        MD_EXPECT_TRUE(reg.handlePacket(1, makeRegPacket(r1, p1, "", 0, false, false), 1'000'000'000ULL, ack));
        MD_EXPECT_TRUE(ack.has_value());
        MD_EXPECT_EQ(ack->directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid, 0);
        MD_EXPECT_TRUE(Uuid::fromBytes(ack->assignedPersistentUid) == p1);

        auto entry = reg.findByRuntimeId(r1);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_EQ(entry->displayName, "Track " + p1.toShortHex(4));

        MD_EXPECT_TRUE(reg.handlePacket(1, makeMetadataPacket(r1, p1, "Lead Vocal", 0xFFFF8800u), 1'100'000'000ULL, ack));
        MD_EXPECT_TRUE(!ack.has_value());

        MD_EXPECT_TRUE(reg.handlePacket(1, makeFeaturePacket(r1, p1, -14.5f, -3.2f), 1'200'000'000ULL, ack));
        entry = reg.findByRuntimeId(r1);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_EQ(entry->displayName, "Lead Vocal");
        MD_EXPECT_EQ(entry->colourArgb, 0xFFFF8800u);
        MD_EXPECT_NEAR(entry->rmsDb[0], -14.5f, 1e-4);
        MD_EXPECT_NEAR(entry->peakDb[0], -3.2f, 1e-4);
    }

    // 2. Duplicate persistentTrackUid resolution & name disambiguation
    {
        SessionRegistry reg(999);
        const Uuid r1 = Uuid::generateV4();
        const Uuid r2 = Uuid::generateV4();
        const Uuid sharedUid = Uuid::generateV4();

        std::optional<protocol::MasterControlAckPayloadV1> ack1;
        std::optional<protocol::MasterControlAckPayloadV1> ack2;

        MD_EXPECT_TRUE(reg.handlePacket(10, makeRegPacket(r1, sharedUid, "Guitar"), 1000, ack1));
        MD_EXPECT_TRUE(ack1.has_value());
        MD_EXPECT_EQ(ack1->directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid, 0);

        MD_EXPECT_TRUE(reg.handlePacket(11, makeRegPacket(r2, sharedUid, "Guitar"), 2000, ack2));
        MD_EXPECT_TRUE(ack2.has_value());
        MD_EXPECT_TRUE((ack2->directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid) != 0u);
        const Uuid reassigned = Uuid::fromBytes(ack2->assignedPersistentUid);
        MD_EXPECT_TRUE(!reassigned.isNull());
        MD_EXPECT_TRUE(reassigned != sharedUid);

        const auto snap = reg.snapshot(3000);
        MD_EXPECT_EQ(snap.tracks.size(), 2u);
        MD_EXPECT_EQ(snap.tracks[0].disambiguatedName, "Guitar #1");
        MD_EXPECT_EQ(snap.tracks[1].disambiguatedName, "Guitar #2");
    }

    // 3. Disconnect + reload preserves persistentTrackUid without unnecessary rotation
    {
        SessionRegistry reg(999);
        const Uuid rOld = Uuid::generateV4();
        const Uuid rNew = Uuid::generateV4();
        const Uuid savedUid = Uuid::generateV4();

        std::optional<protocol::MasterControlAckPayloadV1> ack;
        MD_EXPECT_TRUE(reg.handlePacket(5, makeRegPacket(rOld, savedUid, "Bass"), 1000, ack));
        reg.onConnectionClosed(5);
        MD_EXPECT_EQ(reg.trackCount(), 0u);

        MD_EXPECT_TRUE(reg.handlePacket(6, makeRegPacket(rNew, savedUid, "Bass"), 2000, ack));
        MD_EXPECT_TRUE(ack.has_value());
        MD_EXPECT_EQ(ack->directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid, 0);
        MD_EXPECT_TRUE(Uuid::fromBytes(ack->assignedPersistentUid) == savedUid);
    }

    // 4. Stale heartbeat pruning
    {
        SessionRegistry reg(999);
        const Uuid r1 = Uuid::generateV4();
        const Uuid p1 = Uuid::generateV4();
        std::optional<protocol::MasterControlAckPayloadV1> ack;
        MD_EXPECT_TRUE(reg.handlePacket(1, makeRegPacket(r1, p1, "Snare"), 1'000'000'000ULL, ack));
        MD_EXPECT_EQ(reg.pruneStale(2'000'000'000ULL, 2'500'000'000ULL), 0u);
        MD_EXPECT_EQ(reg.pruneStale(4'000'000'000ULL, 2'500'000'000ULL), 1u);
        MD_EXPECT_EQ(reg.trackCount(), 0u);
    }

    // 5. Work Package B5.1 & B5.2: Old connection sends delayed Disconnect or FeatureFrame after reconnection
    {
        SessionRegistry reg(999);
        const Uuid rSame = Uuid::generateV4();
        const Uuid pSame = Uuid::generateV4();
        std::optional<protocol::MasterControlAckPayloadV1> ack;

        // Track A connects on conn 100, disconnects unexpectedly, reconnects on conn 200 with same runtime UUID
        MD_EXPECT_TRUE(reg.handlePacket(100, makeRegPacket(rSame, pSame, "Lead"), 1000, ack));
        MD_EXPECT_TRUE(reg.handlePacket(100, makeFeaturePacket(rSame, pSame, -18.0f, -6.0f), 1100, ack));
        reg.onConnectionClosed(100);
        MD_EXPECT_EQ(reg.trackCount(), 0u);

        MD_EXPECT_TRUE(reg.handlePacket(200, makeRegPacket(rSame, pSame, "Lead"), 2000, ack));
        MD_EXPECT_TRUE(reg.handlePacket(200, makeFeaturePacket(rSame, pSame, -10.0f, -2.0f), 2100, ack));

        // B5.1: Old conn 100 sends delayed Disconnect -> must be REJECTED and NOT remove conn 200's track
        MD_EXPECT_TRUE(!reg.handlePacket(100, makeHeartbeatPacket(protocol::MessageType::Disconnect, rSame), 2200, ack));
        MD_EXPECT_EQ(reg.trackCount(), 1u);
        auto entry = reg.findByRuntimeId(rSame);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_EQ(entry->connectionId, 200u);

        // B5.2: Old conn 100 sends delayed FeatureFrame -> must be REJECTED and NOT overwrite conn 200's telemetry
        MD_EXPECT_TRUE(!reg.handlePacket(100, makeFeaturePacket(rSame, pSame, -80.0f, -75.0f), 2300, ack));
        entry = reg.findByRuntimeId(rSame);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_NEAR(entry->rmsDb[0], -10.0f, 1e-4);
        MD_EXPECT_NEAR(entry->peakDb[0], -2.0f, 1e-4);
        MD_EXPECT_EQ(entry->frameCount, 1u);
        MD_EXPECT_EQ(entry->lastSeenNs, 2100u);
    }

    // 6. Work Package B5.3 & B5.4: Unregistered connection sends MetadataUpdate or Heartbeat
    {
        SessionRegistry reg(999);
        const Uuid rUnreg = Uuid::generateV4();
        const Uuid pUnreg = Uuid::generateV4();
        std::optional<protocol::MasterControlAckPayloadV1> ack;

        MD_EXPECT_TRUE(!reg.handlePacket(77, makeMetadataPacket(rUnreg, pUnreg, "Ghost", 0xFF000000u), 1000, ack));
        MD_EXPECT_TRUE(!ack.has_value());
        MD_EXPECT_EQ(reg.trackCount(), 0u);

        MD_EXPECT_TRUE(!reg.handlePacket(77, makeHeartbeatPacket(protocol::MessageType::Heartbeat, rUnreg), 1000, ack));
        MD_EXPECT_TRUE(!ack.has_value());
        MD_EXPECT_EQ(reg.trackCount(), 0u);
    }

    // 7. Work Package B5.5: Registered connection B attempts to modify or disconnect TRACK owned by connection A
    {
        SessionRegistry reg(999);
        const Uuid rA = Uuid::generateV4();
        const Uuid pA = Uuid::generateV4();
        const Uuid rB = Uuid::generateV4();
        const Uuid pB = Uuid::generateV4();
        std::optional<protocol::MasterControlAckPayloadV1> ack;

        MD_EXPECT_TRUE(reg.handlePacket(10, makeRegPacket(rA, pA, "Kick", 0xFF112233u), 1000, ack));
        MD_EXPECT_TRUE(reg.handlePacket(20, makeRegPacket(rB, pB, "Snare", 0xFF445566u), 1000, ack));
        MD_EXPECT_TRUE(reg.handlePacket(10, makeFeaturePacket(rA, pA, -12.0f, -1.0f), 1100, ack));

        // Connection 20 tries to spoof rA's metadata, features, heartbeat, and disconnect
        MD_EXPECT_TRUE(!reg.handlePacket(20, makeMetadataPacket(rA, pA, "Hijacked", 0xFFFFFFFFu, 9), 1200, ack));
        MD_EXPECT_TRUE(!reg.handlePacket(20, makeFeaturePacket(rA, pA, -90.0f, -90.0f), 1200, ack));
        MD_EXPECT_TRUE(!reg.handlePacket(20, makeHeartbeatPacket(protocol::MessageType::Heartbeat, rA), 1200, ack));
        MD_EXPECT_TRUE(!ack.has_value());
        MD_EXPECT_TRUE(!reg.handlePacket(20, makeHeartbeatPacket(protocol::MessageType::Disconnect, rA), 1200, ack));

        MD_EXPECT_EQ(reg.trackCount(), 2u);
        const auto entryA = reg.findByRuntimeId(rA);
        MD_EXPECT_TRUE(entryA.has_value());
        MD_EXPECT_EQ(entryA->connectionId, 10u);
        MD_EXPECT_EQ(entryA->displayName, "Kick");
        MD_EXPECT_EQ(entryA->colourArgb, 0xFF112233u);
        MD_EXPECT_EQ(entryA->manualRole, 0u);
        MD_EXPECT_NEAR(entryA->rmsDb[0], -12.0f, 1e-4);
        MD_EXPECT_EQ(entryA->frameCount, 1u);
        MD_EXPECT_EQ(entryA->lastSeenNs, 1100u);
    }

    // 8. Work Package B5.6, B5.7, B5.8: Two connections register the SAME runtime UUID
    {
        SessionRegistry reg(999);
        const Uuid rShared = Uuid::generateV4();
        const Uuid p1 = Uuid::generateV4();
        const Uuid p2 = Uuid::generateV4();
        std::optional<protocol::MasterControlAckPayloadV1> ack;

        MD_EXPECT_TRUE(reg.handlePacket(10, makeRegPacket(rShared, p1, "Piano"), 1000, ack));
        MD_EXPECT_TRUE(ack.has_value());
        MD_EXPECT_EQ(reg.trackCount(), 1u);

        // Second connection attempts to register already-active rShared -> REJECTED deterministically
        MD_EXPECT_TRUE(!reg.handlePacket(11, makeRegPacket(rShared, p2, "Evil Piano"), 2000, ack));
        MD_EXPECT_TRUE(!ack.has_value());
        MD_EXPECT_EQ(reg.trackCount(), 1u);

        auto entry = reg.findByRuntimeId(rShared);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_EQ(entry->connectionId, 10u);
        MD_EXPECT_TRUE(entry->persistentTrackUid == p1);
        MD_EXPECT_EQ(entry->displayName, "Piano");

        // Legitimate connection 10 continues sending metadata, features, and heartbeats normally
        MD_EXPECT_TRUE(reg.handlePacket(10, makeMetadataPacket(rShared, p1, "Grand Piano", 0xFF00AAFFu), 2100, ack));
        MD_EXPECT_TRUE(reg.handlePacket(10, makeFeaturePacket(rShared, p1, -16.0f, -4.0f), 2200, ack));
        MD_EXPECT_TRUE(reg.handlePacket(10, makeHeartbeatPacket(protocol::MessageType::Heartbeat, rShared), 2300, ack));
        MD_EXPECT_TRUE(ack.has_value());

        entry = reg.findByRuntimeId(rShared);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_EQ(entry->displayName, "Grand Piano");
        MD_EXPECT_NEAR(entry->rmsDb[0], -16.0f, 1e-4);
        MD_EXPECT_EQ(entry->frameCount, 1u);
        MD_EXPECT_EQ(entry->lastSeenNs, 2300u);
    }

    // 9. Work Package B4: Malformed / invalid fields rejected before mutating registry state
    {
        SessionRegistry reg(999);
        const Uuid rValid = Uuid::generateV4();
        const Uuid pValid = Uuid::generateV4();
        const Uuid nullUid{};
        std::optional<protocol::MasterControlAckPayloadV1> ack;

        MD_EXPECT_TRUE(reg.handlePacket(1, makeRegPacket(rValid, pValid, "Synth"), 1000, ack));

        // Null runtime UUID in Register
        MD_EXPECT_TRUE(!reg.handlePacket(2, makeRegPacket(nullUid, pValid, "Bad"), 1100, ack));
        // Out-of-range group in Register
        MD_EXPECT_TRUE(!reg.handlePacket(2, makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "BadGrp", 0, true, true, 99), 1100, ack));
        // Wrong connectionId (0)
        MD_EXPECT_TRUE(!reg.handlePacket(0, makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "ZeroConn"), 1100, ack));
        // Bad protocol version / magic / size mismatch
        auto badVer = makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "BadVer");
        badVer.header.protocolVersion = 999;
        MD_EXPECT_TRUE(!reg.handlePacket(2, badVer, 1100, ack));

        auto badMagic = makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "BadMagic");
        badMagic.header.magic = 0x12345678u;
        MD_EXPECT_TRUE(!reg.handlePacket(2, badMagic, 1100, ack));

        auto badSize = makeFeaturePacket(rValid, pValid, -10.0f, -5.0f);
        badSize.payload.pop_back();
        badSize.header.payloadBytes = static_cast<uint32_t>(badSize.payload.size());
        MD_EXPECT_TRUE(!reg.handlePacket(1, badSize, 1100, ack));

        // Non-finite FeatureFrame rejected without mutating valid entry
        MD_EXPECT_TRUE(!reg.handlePacket(1, makeFeaturePacket(rValid, pValid, std::numeric_limits<float>::quiet_NaN(), -5.0f), 1100, ack));
        MD_EXPECT_TRUE(!reg.handlePacket(1, makeFeaturePacket(rValid, pValid, -10.0f, std::numeric_limits<float>::infinity()), 1100, ack));

        MD_EXPECT_EQ(reg.trackCount(), 1u);
        const auto entry = reg.findByRuntimeId(rValid);
        MD_EXPECT_TRUE(entry.has_value());
        MD_EXPECT_TRUE(!entry->hasFeatureFrame);
        MD_EXPECT_EQ(entry->frameCount, 0u);
    }

    // 10. Work Package C (TEST C1-C12): Strict pre-mutation validation rules
    {
        SessionRegistry reg(999);
        const Uuid rBase = Uuid::generateV4();
        const Uuid pBase = Uuid::generateV4();
        std::optional<protocol::MasterControlAckPayloadV1> ack;

        // Baseline valid entry on Group 1
        MD_EXPECT_TRUE(reg.handlePacket(1, makeRegPacket(rBase, pBase, "Baseline"), 1000, ack));
        MD_EXPECT_TRUE(reg.handlePacket(1, makeFeaturePacket(rBase, pBase, -12.0f, -3.0f), 1100, ack));

        // C1: Reject sessionGroupId == 0 (never clamped)
        MD_EXPECT_TRUE(!reg.handlePacket(2, makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "Grp0", 0, true, true, 0), 1200, ack));
        MD_EXPECT_TRUE(!ack.has_value());

        // C2: Reject sessionGroupId == 5
        MD_EXPECT_TRUE(!reg.handlePacket(2, makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "Grp5", 0, true, true, 5), 1200, ack));
        MD_EXPECT_TRUE(!ack.has_value());

        // C3: Accept all valid groups 1..4
        for (uint16_t g = 1; g <= 4; ++g) {
            const Uuid rG = Uuid::generateV4();
            MD_EXPECT_TRUE(reg.handlePacket(static_cast<uint64_t>(10 + g),
                                            makeRegPacket(rG, Uuid::generateV4(), "ValidGrp", 0, true, true, g),
                                            1300,
                                            ack));
            MD_EXPECT_TRUE(ack.has_value());
            const auto foundG = reg.findByRuntimeId(rG);
            MD_EXPECT_TRUE(foundG.has_value());
            MD_EXPECT_EQ(foundG->sessionGroupId, g);
        }

        // C4: Reject invalid sampleRate in Register (0, 7999, 384001)
        for (uint32_t badSr : {uint32_t{0}, uint32_t{7999}, uint32_t{384001}}) {
            auto pkt = makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "BadSR");
            protocol::TrackRegistrationPayloadV1 msg{};
            std::memcpy(&msg, pkt.payload.data(), sizeof(msg));
            msg.sampleRate = badSr;
            std::memcpy(pkt.payload.data(), &msg, sizeof(msg));
            MD_EXPECT_TRUE(!reg.handlePacket(20, pkt, 1400, ack));
        }

        // C5: Reject invalid numChannels in Register (0, 3, 16)
        for (uint16_t badCh : {uint16_t{0}, uint16_t{3}, uint16_t{16}}) {
            auto pkt = makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "BadCh");
            protocol::TrackRegistrationPayloadV1 msg{};
            std::memcpy(&msg, pkt.payload.data(), sizeof(msg));
            msg.numChannels = badCh;
            std::memcpy(pkt.payload.data(), &msg, sizeof(msg));
            MD_EXPECT_TRUE(!reg.handlePacket(21, pkt, 1400, ack));
        }

        // C6: Reject null persistentTrackUid in Register
        MD_EXPECT_TRUE(!reg.handlePacket(22, makeRegPacket(Uuid::generateV4(), Uuid{}, "NullPersist"), 1400, ack));
        MD_EXPECT_TRUE(!ack.has_value());

        // C7: Reject unknown flags in Register, MetadataUpdate, FeatureFrame, Heartbeat, Disconnect
        {
            auto badReg = makeRegPacket(Uuid::generateV4(), Uuid::generateV4(), "BadFlags");
            protocol::TrackRegistrationPayloadV1 rmsg{};
            std::memcpy(&rmsg, badReg.payload.data(), sizeof(rmsg));
            rmsg.flags = 0x8000u;
            std::memcpy(badReg.payload.data(), &rmsg, sizeof(rmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(23, badReg, 1400, ack));

            auto badMeta = makeMetadataPacket(rBase, pBase, "BadMetaFlag", 0xFF000000u);
            protocol::TrackMetadataUpdatePayloadV1 mmsg{};
            std::memcpy(&mmsg, badMeta.payload.data(), sizeof(mmsg));
            mmsg.flags = 0x0080u;
            std::memcpy(badMeta.payload.data(), &mmsg, sizeof(mmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(1, badMeta, 1400, ack));

            auto badFeat = makeFeaturePacket(rBase, pBase, -10.0f, -2.0f);
            protocol::TrackFeaturePayloadV1 fmsg{};
            std::memcpy(&fmsg, badFeat.payload.data(), sizeof(fmsg));
            fmsg.flags = 0x4000u;
            std::memcpy(badFeat.payload.data(), &fmsg, sizeof(fmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(1, badFeat, 1400, ack));

            auto badHb = makeHeartbeatPacket(protocol::MessageType::Heartbeat, rBase);
            protocol::HeartbeatPayloadV1 hmsg{};
            std::memcpy(&hmsg, badHb.payload.data(), sizeof(hmsg));
            hmsg.flags = 0x1000u;
            std::memcpy(badHb.payload.data(), &hmsg, sizeof(hmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(1, badHb, 1400, ack));

            auto badDisc = makeHeartbeatPacket(protocol::MessageType::Disconnect, rBase);
            std::memcpy(badDisc.payload.data(), &hmsg, sizeof(hmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(1, badDisc, 1400, ack));
        }

        // C8: Reject FeatureFrame with invalid sampleRate/numChannels/out-of-range dB
        {
            auto badFeatSr = makeFeaturePacket(rBase, pBase, -10.0f, -2.0f);
            protocol::TrackFeaturePayloadV1 fmsg{};
            std::memcpy(&fmsg, badFeatSr.payload.data(), sizeof(fmsg));
            fmsg.sampleRate = 1234;
            std::memcpy(badFeatSr.payload.data(), &fmsg, sizeof(fmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(1, badFeatSr, 1400, ack));

            auto badFeatCh = makeFeaturePacket(rBase, pBase, -10.0f, -2.0f);
            std::memcpy(&fmsg, badFeatCh.payload.data(), sizeof(fmsg));
            fmsg.numChannels = 6;
            std::memcpy(badFeatCh.payload.data(), &fmsg, sizeof(fmsg));
            MD_EXPECT_TRUE(!reg.handlePacket(1, badFeatCh, 1400, ack));

            MD_EXPECT_TRUE(!reg.handlePacket(1, makeFeaturePacket(rBase, pBase, -500.0f, -2.0f), 1400, ack));
            MD_EXPECT_TRUE(!reg.handlePacket(1, makeFeaturePacket(rBase, pBase, -10.0f, 500.0f), 1400, ack));
        }

        // C9: Reject MasterControlAck sent client->server
        {
            md::protocol::MasterControlAckPayloadV1 srvAck{};
            md::RawPacket ackPkt;
            ackPkt.header.magic = md::protocol::kProtocolMagic;
            ackPkt.header.protocolVersion = md::protocol::kProtocolVersion;
            ackPkt.header.messageType = static_cast<uint16_t>(md::protocol::MessageType::MasterControlAck);
            ackPkt.header.payloadBytes = sizeof(srvAck);
            ackPkt.payload.resize(sizeof(srvAck));
            std::memcpy(ackPkt.payload.data(), &srvAck, sizeof(srvAck));
            MD_EXPECT_TRUE(!reg.handlePacket(1, ackPkt, 1400, ack));
        }

        // C10: Sanitize control characters in trackName (fallback when only control chars/spaces)
        {
            const Uuid rCtrl = Uuid::generateV4();
            const Uuid pCtrl = Uuid::generateV4();
            MD_EXPECT_TRUE(reg.handlePacket(30, makeRegPacket(rCtrl, pCtrl, "Kick\x01\n\tDrum\x7F"), 1500, ack));
            const auto ctrl1 = reg.findByRuntimeId(rCtrl);
            MD_EXPECT_TRUE(ctrl1.has_value());
            MD_EXPECT_EQ(ctrl1->displayName, "KickDrum");

            MD_EXPECT_TRUE(reg.handlePacket(30, makeMetadataPacket(rCtrl, pCtrl, "\n\r\t\x07  ", 0xFF111111u), 1600, ack));
            const auto ctrl2 = reg.findByRuntimeId(rCtrl);
            MD_EXPECT_TRUE(ctrl2.has_value());
            MD_EXPECT_EQ(ctrl2->displayName, "Track " + pCtrl.toShortHex(4));
        }

        // C11 & C12: Verify invalid packets never mutated baseline track state
        const auto baseAfter = reg.findByRuntimeId(rBase);
        MD_EXPECT_TRUE(baseAfter.has_value());
        MD_EXPECT_EQ(baseAfter->displayName, "Baseline");
        MD_EXPECT_EQ(baseAfter->frameCount, 1u);
        MD_EXPECT_EQ(baseAfter->lastSeenNs, 1100u);
        MD_EXPECT_NEAR(baseAfter->rmsDb[0], -12.0f, 1e-4);
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_session_registry\n";
        return 0;
    }
    return 1;
}
