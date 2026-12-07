#pragma once

#include "md/BasicAnalyzer.hpp"
#include "md/ITelemetryTransport.hpp"
#include "md/Protocol.hpp"
#include "md/RuntimeLifecycle.hpp"
#include "md/SpscAudioRingBuffer.hpp"
#include "md/UdsTransport.hpp"
#include "md/Uuid.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace md {

struct TrackUiSnapshot {
    ClientConnectionState connectionState = ClientConnectionState::Disconnected;
    std::string resolvedSocketPath;
    std::string runtimeIdHex;
    std::string persistentUidHex;
    std::string persistentUidFull;
    std::string displayName;
    uint32_t colourArgb = 0xFF808080u;
    uint32_t hostPid = 0;
    uint32_t serverPid = 0;
    uint32_t sampleRate = 48000;
    uint16_t numChannels = 2;
    uint16_t sessionGroupId = 1;
    uint16_t masterConnectedTrackCount = 0;
    std::array<float, 2> rmsDb{-120.0f, -120.0f};
    std::array<float, 2> peakDb{-120.0f, -120.0f};
    bool isSilent = true;
    bool isBypassed = false;
    bool isPlaying = false;
    bool sessionConflict = false;
    uint64_t droppedAudioSamples = 0;
    uint64_t txFeatureFrames = 0;
    uint64_t droppedTxPackets = 0;
    uint64_t uidReassignedCount = 0;
};

/**
 * Non-JUCE runtime engine for MIXING DOCTOR TRACK.
 *
 * Threading contract:
 *  - tapAudioFloat() / tapAudioDouble() are strictly wait-free, lock-free, and
 *    heap-allocation-free for the real-time audio callback. They NEVER acquire
 *    any mutex, join any thread, perform socket/file I/O, allocate memory, or
 *    mutate the caller's audio buffers.
 *  - prepare() / release() / start() / stop() / setSessionGroup() are
 *    non-realtime lifecycle methods serialized under lifecycleMutex_.
 *    Audio preparation (AudioLifecycleState) and IPC/worker execution
 *    (IpcLifecycleState) are completely independent and safe in any ordering.
 *  - ring_ and analyzer_ reset/reallocation occur ONLY after:
 *      1) audioGate_ enabled bit is cleared and in-flight RT tap count reaches 0, AND
 *      2) dspMutex_ is held so the worker consumer is guaranteed inactive.
 */
class TrackRuntime {
public:
    TrackRuntime();
    ~TrackRuntime();

    TrackRuntime(const TrackRuntime&) = delete;
    TrackRuntime& operator=(const TrackRuntime&) = delete;

    void start(uint16_t sessionGroupId = 1, const std::string& overrideSocketDir = {});
    void stop() noexcept;

    void prepare(double sampleRate, std::size_t numChannels, std::size_t maxBlockSize);
    void release() noexcept;

    void setSessionGroup(uint16_t sessionGroupId);
    void setTrackMetadata(const std::string& name,
                          bool hasName,
                          uint32_t colourArgb,
                          bool hasColour);
    void setPersistentTrackUid(const Uuid& uid);
    void setManualRole(uint16_t role) noexcept;

    [[nodiscard]] Uuid runtimeInstanceId() const noexcept { return runtimeInstanceId_; }
    [[nodiscard]] Uuid persistentTrackUid() const;
    [[nodiscard]] uint16_t sessionGroupId() const noexcept;
    [[nodiscard]] IpcLifecycleState ipcState() const noexcept;
    [[nodiscard]] AudioLifecycleState audioState() const noexcept;
    [[nodiscard]] bool hasPendingMetadata() const;
    [[nodiscard]] bool consumeUidReassignedFlag() noexcept;
    [[nodiscard]] TrackUiSnapshot snapshot() const;

    // Real-time audio thread entry points (wait-free, zero allocations, read-only on audio pointers)
    void tapAudioFloat(const float* const* channelPtrs,
                       std::size_t numChannels,
                       std::size_t numSamples,
                       const PlayheadSnapshot& playhead,
                       bool isBypassed) noexcept;

    void tapAudioDouble(const double* const* channelPtrs,
                        std::size_t numChannels,
                        std::size_t numSamples,
                        const PlayheadSnapshot& playhead,
                        bool isBypassed) noexcept;

private:
    static constexpr uint64_t kAudioEnabledBit = uint64_t{1} << 63;
    static constexpr uint64_t kAudioInFlightMask = kAudioEnabledBit - 1u;

    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "TrackRuntime audioGate_ requires lock-free std::atomic<uint64_t>");

    void startLocked(uint16_t sessionGroupId, const std::string& overrideSocketDir);
    void stopLocked() noexcept;
    void releaseLocked() noexcept;
    void disableAudioGateAndWaitForProducers() noexcept;

    void startWorker();
    void stopWorker() noexcept;
    void workerLoop();
    void sendRegistration();
    void sendMetadataUpdate();
    void sendHeartbeat(uint64_t nowNs);
    void handleServerPacket(const RawPacket& pkt);
    void updateSnapshotFromResult(const AnalysisResult& res, const PlayheadSnapshot& ph);

    const Uuid runtimeInstanceId_;
    const uint32_t hostPid_;

    mutable std::mutex lifecycleMutex_;
    mutable std::mutex dspMutex_;
    mutable std::mutex metaMutex_;
    Uuid persistentTrackUid_;
    std::string trackName_;
    uint32_t colourArgb_ = 0xFF5A6578u;
    bool hasHostName_ = false;
    bool hasHostColour_ = false;
    bool metadataDirty_ = false;
    bool registrationPending_ = false;
    uint64_t metadataGeneration_ = 0;
    std::string overrideSocketDir_;

    std::atomic<uint16_t> sessionGroupId_{1};
    std::atomic<uint16_t> manualRole_{0};
    std::atomic<IpcLifecycleState> ipcState_{IpcLifecycleState::Stopped};
    std::atomic<AudioLifecycleState> audioState_{AudioLifecycleState::Released};
    std::atomic<uint64_t> audioGate_{0};
    std::atomic<bool> isBypassed_{false};
    std::atomic<bool> uidReassignedNotifyHost_{false};
    std::atomic<bool> sessionConflict_{false};

    std::atomic<uint32_t> serverPid_{0};
    std::atomic<uint16_t> masterTrackCount_{0};
    std::atomic<uint64_t> txFeatureFrames_{0};
    std::atomic<uint64_t> uidReassignedCount_{0};

    double sampleRate_ = 48000.0;
    std::size_t numChannels_ = 2;
    SpscAudioRingBuffer ring_;
    BasicAnalyzer analyzer_;
    std::vector<float> drainL_;
    std::vector<float> drainR_;

    UdsClient client_;

    std::mutex workerLifecycleMutex_;
    std::condition_variable workerCv_;
    bool workerStop_ = false;
    bool workerRunning_ = false;
    std::thread worker_;

    mutable std::mutex snapshotMutex_;
    TrackUiSnapshot cachedSnapshot_{};
};

} // namespace md
