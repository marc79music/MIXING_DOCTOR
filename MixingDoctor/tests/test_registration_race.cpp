#include "md/ITelemetryTransport.hpp"
#include "md/Protocol.hpp"
#include "md/TrackRuntime.hpp"
#include "md/Uuid.hpp"
#include "TestHarness.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace md;

struct SentRecord {
    protocol::MessageType type;
    std::vector<uint8_t> payload;
};

/**
 * Deterministic mock transport implementing ITelemetryClientTransport.
 * Allows pausing specific outbound packet sends on a condition-variable barrier
 * (zero arbitrary sleeps) to deterministically reproduce concurrent registration races.
 */
class MockClientTransport final : public ITelemetryClientTransport {
public:
    void setCallbacks(ClientPacketCallback onPacket, ClientStateCallback onStateChange) override {
        std::lock_guard<std::mutex> lock(mutex_);
        onPacket_ = std::move(onPacket);
        onStateChange_ = std::move(onStateChange);
    }

    void start(uint16_t /*sessionGroupId*/, const std::string& overrideDir = {}) override {
        ClientStateCallback cb;
        bool autoConn = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            resolvedPath_ = overrideDir.empty() ? "/mock/g1.sock" : (overrideDir + "/g1.sock");
            stopped_ = false;
            autoConn = autoConnectOnStart_;
            if (autoConn) {
                state_.store(ClientConnectionState::Connected, std::memory_order_release);
                cb = onStateChange_;
            } else {
                state_.store(ClientConnectionState::Connecting, std::memory_order_release);
            }
        }
        if (cb) {
            cb(ClientConnectionState::Connected);
        }
    }

    void stop() noexcept override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
            pauseOnNthRegister_ = 0;
            releaseBarrier_ = true;
            state_.store(ClientConnectionState::Disconnected, std::memory_order_release);
        }
        cv_.notify_all();
    }

    bool sendPacket(protocol::MessageType type,
                    const void* payload,
                    uint32_t payloadBytes) override {
        std::unique_lock<std::mutex> lock(mutex_);
        if (stopped_ || state_.load(std::memory_order_acquire) != ClientConnectionState::Connected) {
            return false;
        }
        if (rejectNextSends_ > 0) {
            --rejectNextSends_;
            return false;
        }

        std::vector<uint8_t> bytes(payloadBytes);
        if (payloadBytes > 0 && payload != nullptr) {
            std::memcpy(bytes.data(), payload, payloadBytes);
        }

        if (type == protocol::MessageType::Register) {
            ++registerAttemptCount_;
            if (pauseOnNthRegister_ == registerAttemptCount_ && !releaseBarrier_) {
                enteredPauseBarrier_ = true;
                cv_.notify_all();
                cv_.wait(lock, [&] { return releaseBarrier_ || stopped_; });
                if (stopped_) {
                    return false;
                }
            }
        }

        sentPackets_.push_back(SentRecord{type, bytes});
        cv_.notify_all();

        const bool shouldAutoAck =
            autoAckRegister_ && (type == protocol::MessageType::Register) &&
            bytes.size() == sizeof(protocol::TrackRegistrationPayloadV1);
        ClientPacketCallback packetCb = onPacket_;
        lock.unlock();

        if (shouldAutoAck && packetCb) {
            protocol::TrackRegistrationPayloadV1 reg{};
            std::memcpy(&reg, bytes.data(), sizeof(reg));
            protocol::MasterControlAckPayloadV1 ack{};
            std::memcpy(ack.targetRuntimeInstanceId, reg.runtimeInstanceId, 16);
            std::memcpy(ack.assignedPersistentUid, reg.persistentTrackUid, 16);
            ack.serverPid = 4242;
            ack.connectedTrackCount = 1;
            ack.directiveFlags = protocol::DirectiveFlags::kHeartbeatAck;

            RawPacket rp{};
            rp.header.magic = protocol::kProtocolMagic;
            rp.header.protocolVersion = protocol::kProtocolVersion;
            rp.header.messageType = static_cast<uint16_t>(protocol::MessageType::MasterControlAck);
            rp.header.payloadBytes = sizeof(ack);
            rp.payload.resize(sizeof(ack));
            std::memcpy(rp.payload.data(), &ack, sizeof(ack));
            packetCb(rp);
        }
        return true;
    }

    bool waitUntilTxDrained(int /*timeoutMs*/) noexcept override { return true; }

    ClientConnectionState connectionState() const noexcept override {
        return state_.load(std::memory_order_acquire);
    }

    std::string resolvedSocketPath() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return resolvedPath_;
    }

    // Test control helpers
    void setAutoConnectOnStart(bool v) {
        std::lock_guard<std::mutex> lock(mutex_);
        autoConnectOnStart_ = v;
    }

    void setAutoAckRegister(bool v) {
        std::lock_guard<std::mutex> lock(mutex_);
        autoAckRegister_ = v;
    }

    void setPauseOnNthRegister(std::size_t n) {
        std::lock_guard<std::mutex> lock(mutex_);
        pauseOnNthRegister_ = n;
        enteredPauseBarrier_ = false;
        releaseBarrier_ = false;
    }

    void waitUntilPausedAtBarrier() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [&] { return enteredPauseBarrier_ || stopped_; });
    }

    void releasePauseBarrier() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            releaseBarrier_ = true;
        }
        cv_.notify_all();
    }

    void setRejectNextSends(int count) {
        std::lock_guard<std::mutex> lock(mutex_);
        rejectNextSends_ = count;
    }

    void simulateState(ClientConnectionState next) {
        ClientStateCallback cb;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.store(next, std::memory_order_release);
            cb = onStateChange_;
        }
        if (cb) {
            cb(next);
        }
    }

    void injectAck(const Uuid& targetRuntimeId,
                   const Uuid& assignedUid,
                   bool reassignFlag,
                   uint32_t serverPid = 5555) {
        ClientPacketCallback cb;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cb = onPacket_;
        }
        if (!cb) {
            return;
        }
        protocol::MasterControlAckPayloadV1 ack{};
        targetRuntimeId.copyTo(ack.targetRuntimeInstanceId);
        assignedUid.copyTo(ack.assignedPersistentUid);
        ack.serverPid = serverPid;
        ack.connectedTrackCount = 1;
        ack.directiveFlags = protocol::DirectiveFlags::kHeartbeatAck;
        if (reassignFlag) {
            ack.directiveFlags = static_cast<uint16_t>(
                ack.directiveFlags | protocol::DirectiveFlags::kReassignPersistentUid);
        }
        RawPacket rp{};
        rp.header.magic = protocol::kProtocolMagic;
        rp.header.protocolVersion = protocol::kProtocolVersion;
        rp.header.messageType = static_cast<uint16_t>(protocol::MessageType::MasterControlAck);
        rp.header.payloadBytes = sizeof(ack);
        rp.payload.resize(sizeof(ack));
        std::memcpy(rp.payload.data(), &ack, sizeof(ack));
        cb(rp);
    }

    template <typename Pred>
    bool waitForPackets(Pred&& pred, int timeoutMs = 2000) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] {
            return pred(sentPackets_);
        });
    }

    std::vector<SentRecord> sentPackets() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return sentPackets_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    ClientPacketCallback onPacket_;
    ClientStateCallback onStateChange_;
    std::string resolvedPath_;
    std::atomic<ClientConnectionState> state_{ClientConnectionState::Disconnected};
    bool stopped_ = false;
    bool autoConnectOnStart_ = true;
    bool autoAckRegister_ = true;
    std::size_t pauseOnNthRegister_ = 0;
    std::size_t registerAttemptCount_ = 0;
    bool enteredPauseBarrier_ = false;
    bool releaseBarrier_ = false;
    int rejectNextSends_ = 0;
    std::vector<SentRecord> sentPackets_;
};

std::string sanitizeNameFromPayload(const char (&raw)[protocol::kTrackNameMaxBytes]) {
    std::size_t n = 0;
    while (n < protocol::kTrackNameMaxBytes && raw[n] != '\0') {
        ++n;
    }
    return std::string(raw, n);
}

} // namespace

int main() {
    // TEST A1: setPersistentTrackUid during blocked sendPacket(Register) -> second Register must send new UID
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        mock->setPauseOnNthRegister(1);

        TrackRuntime rt(std::move(mockPtr));
        const Uuid uid1 = Uuid::generateV4();
        const Uuid uid2 = Uuid::generateV4();
        rt.setPersistentTrackUid(uid1);
        rt.start(1);

        mock->waitUntilPausedAtBarrier();
        rt.setPersistentTrackUid(uid2);
        MD_EXPECT_TRUE(rt.hasPendingRegistration());

        mock->releasePauseBarrier();
        MD_EXPECT_TRUE(mock->waitForPackets([](const auto& pkts) {
            int regs = 0;
            for (const auto& p : pkts) {
                if (p.type == protocol::MessageType::Register) {
                    ++regs;
                }
            }
            return regs >= 2;
        }));

        const auto pkts = mock->sentPackets();
        std::vector<Uuid> regUids;
        for (const auto& p : pkts) {
            if (p.type == protocol::MessageType::Register) {
                protocol::TrackRegistrationPayloadV1 r{};
                std::memcpy(&r, p.payload.data(), sizeof(r));
                regUids.push_back(Uuid::fromBytes(r.persistentTrackUid));
            }
        }
        MD_EXPECT_EQ(regUids.size(), 2u);
        MD_EXPECT_TRUE(regUids[0] == uid1);
        MD_EXPECT_TRUE(regUids[1] == uid2);
        MD_EXPECT_TRUE(!rt.hasPendingRegistration());
        MD_EXPECT_TRUE(rt.isRegistrationComplete());
        MD_EXPECT_EQ(rt.sentRegistrationGeneration(), rt.desiredRegistrationGeneration());
        rt.stop();
    }

    // TEST A2: setTrackMetadata during blocked sendPacket(Register) -> updated metadata must be sent
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        mock->setPauseOnNthRegister(1);

        TrackRuntime rt(std::move(mockPtr));
        rt.setTrackMetadata("Initial Track", true, 0xFF111111u, true);
        rt.start(1);

        mock->waitUntilPausedAtBarrier();
        rt.setTrackMetadata("Updated Vocal V2", true, 0xFF22EE44u, true);
        MD_EXPECT_TRUE(rt.hasPendingMetadata());

        mock->releasePauseBarrier();
        MD_EXPECT_TRUE(mock->waitForPackets([](const auto& pkts) {
            for (const auto& p : pkts) {
                if (p.type == protocol::MessageType::MetadataUpdate) {
                    return true;
                }
            }
            return false;
        }));

        const auto pkts = mock->sentPackets();
        MD_EXPECT_TRUE(pkts.size() >= 2u);
        MD_EXPECT_EQ(pkts[0].type, protocol::MessageType::Register);
        bool sawUpdated = false;
        for (const auto& p : pkts) {
            if (p.type == protocol::MessageType::MetadataUpdate) {
                protocol::TrackMetadataUpdatePayloadV1 upd{};
                std::memcpy(&upd, p.payload.data(), sizeof(upd));
                if (sanitizeNameFromPayload(upd.trackName) == "Updated Vocal V2" &&
                    upd.colourArgb == 0xFF22EE44u) {
                    sawUpdated = true;
                }
            }
        }
        MD_EXPECT_TRUE(sawUpdated);
        MD_EXPECT_TRUE(!rt.hasPendingMetadata());
        rt.stop();
    }

    // TEST A3: Multi-thread concurrent storm (setPersistentTrackUid + setTrackMetadata + prepare + reconnect)
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        TrackRuntime rt(std::move(mockPtr));
        rt.start(2);

        const Uuid finalUid = Uuid::generateV4();
        std::atomic<bool> stopStorm{false};

        std::thread uidWriter([&] {
            for (int i = 0; i < 40; ++i) {
                rt.setPersistentTrackUid(Uuid::generateV4());
            }
            rt.setPersistentTrackUid(finalUid);
        });

        std::thread metaWriter([&] {
            for (int i = 0; i < 40; ++i) {
                rt.setTrackMetadata("Storm_" + std::to_string(i), true, 0xFF000000u + static_cast<uint32_t>(i), true);
            }
            rt.setTrackMetadata("Final Converged Track", true, 0xFFABCDEFu, true);
        });

        std::thread audioPrep([&] {
            for (int i = 0; i < 15; ++i) {
                rt.prepare(i % 2 == 0 ? 48000.0 : 44100.0, 2, 512);
                rt.release();
            }
            rt.prepare(48000.0, 2, 512);
        });

        std::thread connFlap([&] {
            for (int i = 0; i < 10 && !stopStorm.load(std::memory_order_acquire); ++i) {
                mock->simulateState(ClientConnectionState::Reconnecting);
                mock->simulateState(ClientConnectionState::Connected);
            }
        });

        uidWriter.join();
        metaWriter.join();
        audioPrep.join();
        stopStorm.store(true, std::memory_order_release);
        connFlap.join();

        MD_EXPECT_TRUE(mock->waitForPackets([&](const auto& pkts) {
            bool uidOk = false;
            bool nameOk = false;
            for (const auto& p : pkts) {
                if (p.type == protocol::MessageType::Register) {
                    protocol::TrackRegistrationPayloadV1 r{};
                    std::memcpy(&r, p.payload.data(), sizeof(r));
                    uidOk = (Uuid::fromBytes(r.persistentTrackUid) == finalUid);
                    if (sanitizeNameFromPayload(r.trackName) == "Final Converged Track") {
                        nameOk = true;
                    }
                } else if (p.type == protocol::MessageType::MetadataUpdate) {
                    protocol::TrackMetadataUpdatePayloadV1 u{};
                    std::memcpy(&u, p.payload.data(), sizeof(u));
                    if (Uuid::fromBytes(u.persistentTrackUid) == finalUid &&
                        sanitizeNameFromPayload(u.trackName) == "Final Converged Track") {
                        nameOk = true;
                    }
                }
            }
            return uidOk && nameOk;
        }, 3000));

        MD_EXPECT_TRUE(rt.persistentTrackUid() == finalUid);
        MD_EXPECT_EQ(rt.snapshot().displayName, "Final Converged Track");
        MD_EXPECT_TRUE(!rt.hasPendingRegistration());
        MD_EXPECT_TRUE(!rt.hasPendingMetadata());
        rt.stop();
    }

    // TEST A4: Failed send & disconnect/reconnect retry sends latest UID & metadata cleanly
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        mock->setAutoConnectOnStart(false);

        TrackRuntime rt(std::move(mockPtr));
        const Uuid uidInit = Uuid::generateV4();
        const Uuid uidNew = Uuid::generateV4();
        rt.setPersistentTrackUid(uidInit);
        rt.setTrackMetadata("Before Drop", true, 0xFF102030u, true);
        rt.start(1);

        // First send attempt will fail, forcing retry
        mock->setRejectNextSends(1);
        mock->simulateState(ClientConnectionState::Connected);
        MD_EXPECT_TRUE(mock->waitForPackets([](const auto& pkts) { return pkts.size() >= 1u; }));

        // Disconnect, mutate UID + metadata while disconnected, reconnect
        mock->simulateState(ClientConnectionState::Reconnecting);
        rt.setPersistentTrackUid(uidNew);
        rt.setTrackMetadata("After Reconnect", true, 0xFF405060u, true);
        MD_EXPECT_TRUE(rt.hasPendingRegistration());

        mock->simulateState(ClientConnectionState::Connected);
        MD_EXPECT_TRUE(mock->waitForPackets([&](const auto& pkts) {
            for (const auto& p : pkts) {
                if (p.type == protocol::MessageType::Register) {
                    protocol::TrackRegistrationPayloadV1 r{};
                    std::memcpy(&r, p.payload.data(), sizeof(r));
                    if (Uuid::fromBytes(r.persistentTrackUid) == uidNew &&
                        sanitizeNameFromPayload(r.trackName) == "After Reconnect") {
                        return true;
                    }
                }
            }
            return false;
        }));
        MD_EXPECT_TRUE(rt.isRegistrationComplete());
        rt.stop();
    }

    // TEST A5: Stale MasterControlAck UID reassignment vs valid current-gen reassignment
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        mock->setAutoAckRegister(false);
        mock->setPauseOnNthRegister(1);

        TrackRuntime rt(std::move(mockPtr));
        const Uuid uid1 = Uuid::generateV4();
        const Uuid uid2 = Uuid::generateV4();
        const Uuid staleReassignUid = Uuid::generateV4();
        const Uuid validReassignUid = Uuid::generateV4();
        const Uuid wrongRuntime = Uuid::generateV4();

        rt.setPersistentTrackUid(uid1);
        rt.start(1);
        mock->waitUntilPausedAtBarrier();

        // While Register #1 (uid1) is blocked, switch local UID to uid2 -> bumps desiredRegGeneration_
        rt.setPersistentTrackUid(uid2);
        mock->releasePauseBarrier();

        // Wait until both Register #1 (uid1) and Register #2 (uid2) have been sent
        MD_EXPECT_TRUE(mock->waitForPackets([](const auto& pkts) {
            int regs = 0;
            for (const auto& p : pkts) {
                if (p.type == protocol::MessageType::Register) {
                    ++regs;
                }
            }
            return regs >= 2;
        }));

        // 5a. Wrong targetRuntimeInstanceId ACK must be ignored
        mock->injectAck(wrongRuntime, staleReassignUid, true);
        MD_EXPECT_TRUE(rt.persistentTrackUid() == uid2);
        MD_EXPECT_EQ(rt.snapshot().uidReassignedCount, 0u);

        // 5b. Stale reassignment ACK belonging to Register #1 (uid1) must NOT overwrite uid2!
        mock->injectAck(rt.runtimeInstanceId(), staleReassignUid, true);
        MD_EXPECT_TRUE(rt.persistentTrackUid() == uid2);
        MD_EXPECT_TRUE(!rt.consumeUidReassignedFlag());
        MD_EXPECT_EQ(rt.snapshot().uidReassignedCount, 0u);

        // 5c. Current-generation reassignment ACK belonging to Register #2 (uid2) MUST apply cleanly!
        mock->injectAck(rt.runtimeInstanceId(), validReassignUid, true);
        MD_EXPECT_TRUE(rt.persistentTrackUid() == validReassignUid);
        MD_EXPECT_TRUE(rt.consumeUidReassignedFlag());
        MD_EXPECT_EQ(rt.snapshot().uidReassignedCount, 1u);
        MD_EXPECT_TRUE(rt.isRegistrationComplete());
        rt.stop();
    }

    // TEST A6: stop() during blocked sendPacket(Register) terminates cleanly without deadlock/hang
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        mock->setPauseOnNthRegister(1);

        TrackRuntime rt(std::move(mockPtr));
        rt.start(1);
        mock->waitUntilPausedAtBarrier();

        std::thread stopper([&] { rt.stop(); });
        // Unblock transport as stop() proceeds (real UdsClient::stop() wakes/closes fd immediately)
        mock->stop();
        stopper.join();
        MD_EXPECT_TRUE(rt.ipcState() == IpcLifecycleState::Stopped);
    }

    // TEST B: Strict packet ordering — Register ALWAYS precedes MetadataUpdate, FeatureFrame, and Heartbeat
    {
        auto mockPtr = std::make_unique<MockClientTransport>();
        MockClientTransport* mock = mockPtr.get();
        mock->setAutoConnectOnStart(false);

        TrackRuntime rt(std::move(mockPtr));
        rt.prepare(48000.0, 2, 512);
        rt.setTrackMetadata("Ordering Stem", true, 0xFF778899u, true);
        rt.start(1);

        // Push audio while still disconnected
        std::vector<float> l(512, 0.4f);
        std::vector<float> r(512, -0.4f);
        const float* ptrs[2] = {l.data(), r.data()};
        PlayheadSnapshot ph{};
        ph.isPlaying = true;
        rt.tapAudioFloat(ptrs, 2, 512, ph, false);

        // Connect and then issue a second metadata update
        mock->simulateState(ClientConnectionState::Connected);
        MD_EXPECT_TRUE(mock->waitForPackets([](const auto& pkts) {
            for (const auto& p : pkts) {
                if (p.type == protocol::MessageType::FeatureFrame) {
                    return true;
                }
            }
            return false;
        }));

        const auto pkts = mock->sentPackets();
        MD_EXPECT_TRUE(!pkts.empty());
        MD_EXPECT_EQ(pkts[0].type, protocol::MessageType::Register);
        rt.stop();
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_registration_race\n";
        return 0;
    }
    return 1;
}
