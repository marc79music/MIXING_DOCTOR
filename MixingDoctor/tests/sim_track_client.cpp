#include "md/BasicAnalyzer.hpp"
#include "md/Protocol.hpp"
#include "md/SpscAudioRingBuffer.hpp"
#include "md/UdsTransport.hpp"
#include "md/Uuid.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <iostream>
#include <mutex>
#include <numbers>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::atomic<bool> gStop{false};

void handleSignal(int) {
    gStop.store(true, std::memory_order_release);
}

uint64_t steadyNowNs() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 7) {
        std::cerr << "Usage: sim_track_client <socketDir> <groupId> <persistentUid> <trackName> <freqHz> <durationMs>\n";
        return 2;
    }

    std::signal(SIGTERM, handleSignal);
    std::signal(SIGINT, handleSignal);

    const std::string socketDir = argv[1];
    const uint16_t groupId = static_cast<uint16_t>(std::stoi(argv[2]));
    const auto parsedUid = md::Uuid::fromString(argv[3]);
    md::Uuid persistentUid = parsedUid.value_or(md::Uuid::generateV4());
    const std::string trackName = argv[4];
    const double freqHz = std::stod(argv[5]);
    const int durationMs = std::stoi(argv[6]);

    const md::Uuid runtimeId = md::Uuid::generateV4();
    const uint32_t myPid = static_cast<uint32_t>(::getpid());

    md::SpscAudioRingBuffer ring;
    ring.allocate(2, 24000);

    md::BasicAnalyzer analyzer;
    analyzer.prepare(48000.0, 2, 2048);

    std::mutex uidMutex;
    md::UdsClient client;
    client.setReconnectBackoffMs(50);

    auto sendRegister = [&] {
        md::protocol::TrackRegistrationPayloadV1 reg{};
        runtimeId.copyTo(reg.runtimeInstanceId);
        {
            std::lock_guard<std::mutex> lock(uidMutex);
            persistentUid.copyTo(reg.persistentTrackUid);
        }
        std::strncpy(reg.trackName, trackName.c_str(), sizeof(reg.trackName) - 1);
        reg.colourArgb = 0xFF22AA88u;
        reg.sampleRate = 48000;
        reg.hostPid = myPid;
        reg.numChannels = 2;
        reg.sessionGroupId = groupId;
        reg.flags = md::protocol::RegistrationFlags::kHasName |
                    md::protocol::RegistrationFlags::kHasColour;
        (void)client.sendPacket(md::protocol::MessageType::Register, &reg, sizeof(reg));
    };

    client.setCallbacks(
        [&](const md::RawPacket& pkt) {
            if (pkt.header.messageType == static_cast<uint16_t>(md::protocol::MessageType::MasterControlAck) &&
                pkt.payload.size() == sizeof(md::protocol::MasterControlAckPayloadV1)) {
                md::protocol::MasterControlAckPayloadV1 ack{};
                std::memcpy(&ack, pkt.payload.data(), sizeof(ack));
                if ((ack.directiveFlags & md::protocol::DirectiveFlags::kReassignPersistentUid) != 0u) {
                    std::lock_guard<std::mutex> lock(uidMutex);
                    persistentUid = md::Uuid::fromBytes(ack.assignedPersistentUid);
                }
            }
        },
        [&](md::ClientConnectionState st) {
            if (st == md::ClientConnectionState::Connected) {
                sendRegister();
            }
        });

    client.start(groupId, socketDir);

    // Simulated audio thread feeding SPSC ring buffer at 48 kHz in 512-sample blocks (~10.67 ms)
    std::thread audioSim([&] {
        constexpr std::size_t kBlockSize = 512;
        std::vector<float> bufL(kBlockSize);
        std::vector<float> bufR(kBlockSize);
        const float* ptrs[2] = {bufL.data(), bufR.data()};
        const float amp = 0.25f; // -12 dBFS
        std::size_t sampleCounter = 0;

        while (!gStop.load(std::memory_order_acquire)) {
            for (std::size_t i = 0; i < kBlockSize; ++i) {
                const double phase = 2.0 * std::numbers::pi * freqHz *
                                     static_cast<double>(sampleCounter + i) / 48000.0;
                const float s = amp * static_cast<float>(std::sin(phase));
                bufL[i] = s;
                bufR[i] = s;
            }
            sampleCounter += kBlockSize;

            md::PlayheadSnapshot ph{};
            ph.dawTimeSec = static_cast<double>(sampleCounter) / 48000.0;
            ph.steadyTimestampNs = steadyNowNs();
            ph.isPlaying = true;
            ph.dawTimeValid = true;

            (void)ring.pushBlock(ptrs, 2, kBlockSize, ph);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });

    // Worker loop draining SPSC ring and publishing TrackFeaturePayloadV1 at ~15 Hz (every 66 ms)
    const auto endAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(durationMs);
    std::vector<float> drainL(2048);
    std::vector<float> drainR(2048);
    float* drainPtrs[2] = {drainL.data(), drainR.data()};
    auto lastSend = std::chrono::steady_clock::now();

    while (!gStop.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < endAt) {
        for (;;) {
            const std::size_t n = ring.popBlock(drainPtrs, 2, 2048);
            if (n == 0) {
                break;
            }
            const float* roPtrs[2] = {drainL.data(), drainR.data()};
            analyzer.pushSamples(roPtrs, 2, n);
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - lastSend >= std::chrono::milliseconds(66)) {
            lastSend = now;
            md::AnalysisResult res{};
            analyzer.computeResult(res);

            if (client.connectionState() == md::ClientConnectionState::Connected) {
                md::PlayheadSnapshot ph{};
                (void)ring.tryReadLatestPlayhead(ph);

                md::protocol::TrackFeaturePayloadV1 frame{};
                runtimeId.copyTo(frame.runtimeInstanceId);
                {
                    std::lock_guard<std::mutex> lock(uidMutex);
                    persistentUid.copyTo(frame.persistentTrackUid);
                }
                frame.steadyTimestampNs = steadyNowNs();
                frame.dawTimeSec = ph.dawTimeSec;
                frame.droppedAudioSamples = ring.droppedSamples();
                frame.rmsDb[0] = res.rmsDb[0];
                frame.rmsDb[1] = res.rmsDb[1];
                frame.peakDb[0] = res.peakDb[0];
                frame.peakDb[1] = res.peakDb[1];
                for (std::size_t b = 0; b < md::protocol::kNumBasicBands; ++b) {
                    frame.bandEnergyDb[b] = res.bandEnergyDb[b];
                }
                frame.sampleRate = 48000;
                frame.numChannels = 2;
                frame.flags = md::protocol::FeatureFlags::kIsPlaying |
                              md::protocol::FeatureFlags::kDawTimeValid |
                              (res.isSilent ? md::protocol::FeatureFlags::kIsSilent : 0u);
                (void)client.sendPacket(md::protocol::MessageType::FeatureFrame, &frame, sizeof(frame));
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }

    gStop.store(true, std::memory_order_release);
    audioSim.join();

    if (client.connectionState() == md::ClientConnectionState::Connected) {
        md::protocol::HeartbeatPayloadV1 disc{};
        runtimeId.copyTo(disc.runtimeInstanceId);
        disc.steadyTimestampNs = steadyNowNs();
        (void)client.sendPacket(md::protocol::MessageType::Disconnect, &disc, sizeof(disc));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    client.stop();
    return 0;
}
