#include "md/Protocol.hpp"
#include "TestHarness.hpp"

#include <cstddef>
#include <iostream>

int main() {
    using namespace md::protocol;

    MD_EXPECT_EQ(kProtocolMagic, 0x4D444F43u);
    MD_EXPECT_EQ(kProtocolVersion, 1u);

    MD_EXPECT_EQ(sizeof(PacketHeader), 16u);
    MD_EXPECT_EQ(sizeof(TrackRegistrationPayloadV1), 120u);
    MD_EXPECT_EQ(sizeof(TrackMetadataUpdatePayloadV1), 104u);
    MD_EXPECT_EQ(sizeof(TrackFeaturePayloadV1), 112u);
    MD_EXPECT_EQ(sizeof(MasterControlAckPayloadV1), 48u);
    MD_EXPECT_EQ(sizeof(HeartbeatPayloadV1), 32u);

    MD_EXPECT_EQ(alignof(PacketHeader), 8u);
    MD_EXPECT_EQ(alignof(TrackRegistrationPayloadV1), 8u);
    MD_EXPECT_EQ(alignof(TrackMetadataUpdatePayloadV1), 8u);
    MD_EXPECT_EQ(alignof(TrackFeaturePayloadV1), 8u);
    MD_EXPECT_EQ(alignof(MasterControlAckPayloadV1), 8u);
    MD_EXPECT_EQ(alignof(HeartbeatPayloadV1), 8u);

    // PacketHeader offsets
    MD_EXPECT_EQ(offsetof(PacketHeader, magic), 0u);
    MD_EXPECT_EQ(offsetof(PacketHeader, protocolVersion), 4u);
    MD_EXPECT_EQ(offsetof(PacketHeader, messageType), 6u);
    MD_EXPECT_EQ(offsetof(PacketHeader, payloadBytes), 8u);
    MD_EXPECT_EQ(offsetof(PacketHeader, sequenceNumber), 12u);

    // TrackRegistrationPayloadV1 offsets
    MD_EXPECT_EQ(offsetof(TrackRegistrationPayloadV1, persistentTrackUid), 16u);
    MD_EXPECT_EQ(offsetof(TrackRegistrationPayloadV1, trackName), 32u);
    MD_EXPECT_EQ(offsetof(TrackRegistrationPayloadV1, colourArgb), 96u);
    MD_EXPECT_EQ(offsetof(TrackRegistrationPayloadV1, hostPid), 104u);
    MD_EXPECT_EQ(offsetof(TrackRegistrationPayloadV1, reserved), 116u);

    // TrackMetadataUpdatePayloadV1 offsets
    MD_EXPECT_EQ(offsetof(TrackMetadataUpdatePayloadV1, colourArgb), 96u);
    MD_EXPECT_EQ(offsetof(TrackMetadataUpdatePayloadV1, manualRole), 100u);
    MD_EXPECT_EQ(offsetof(TrackMetadataUpdatePayloadV1, flags), 102u);

    // TrackFeaturePayloadV1 offsets
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, steadyTimestampNs), 32u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, dawTimeSec), 40u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, droppedAudioSamples), 48u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, rmsDb), 56u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, peakDb), 64u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, bandEnergyDb), 72u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, sampleRate), 104u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, numChannels), 108u);
    MD_EXPECT_EQ(offsetof(TrackFeaturePayloadV1, flags), 110u);

    // MasterControlAckPayloadV1 & HeartbeatPayloadV1 offsets
    MD_EXPECT_EQ(offsetof(MasterControlAckPayloadV1, serverTimestampNs), 32u);
    MD_EXPECT_EQ(offsetof(MasterControlAckPayloadV1, serverPid), 40u);
    MD_EXPECT_EQ(offsetof(MasterControlAckPayloadV1, directiveFlags), 46u);
    MD_EXPECT_EQ(offsetof(HeartbeatPayloadV1, steadyTimestampNs), 16u);
    MD_EXPECT_EQ(offsetof(HeartbeatPayloadV1, reserved), 28u);

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_protocol_layout\n";
        return 0;
    }
    return 1;
}
