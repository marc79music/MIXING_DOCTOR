#pragma once

#include "md/BasicAnalyzer.hpp"
#include "md/ITelemetryTransport.hpp"
#include "md/LoudnessTelemetry.hpp"
#include "md/Protocol.hpp"
#include "md/RuntimeLifecycle.hpp"
#include "md/SpscAudioRingBuffer.hpp"
#include "md/TruePeakTelemetry.hpp"
#include "md/UdsTransport.hpp"
#include "md/Uuid.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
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
    LoudnessTelemetrySnapshot loudness{};
    TruePeakTelemetrySnapshot truePeak{};
};

/**
 * Non-JUCE runtime engine for MIXING DOCTOR TRACK.
 *
 * Threading & lock-ordering contract:
 *  - tapAudioFloat() / tapAudioDouble() are strictly lock-free atomic on the real-time
 *    audio thread: they perform zero mutex locks, zero heap allocations, zero thread
 *    joins, zero socket/file I/O, and never mutate the caller's audio buffers.
 *    (audioGate_ uses lock-free std::atomic<uint64_t> and pushes into a bounded SPSC
 *    ring buffer without blocking.)
 *  - prepare() / release() / start() / stop() / setSessionGroup() are non-realtime
 *    lifecycle methods serialized under lifecycleMutex_.
 *    Audio preparation (AudioLifecycleState) and IPC/worker execution
 *    (IpcLifecycleState) are completely independent and safe in any ordering.
 *  - Fixed non-RT lock hierarchy (never invert):
 *      lifecycleMutex_ -> workerLifecycleMutex_ -> dspMutex_ -> metaMutex_
 *      workerLifecycleMutex_ / lifecycleMutex_ -> txControlMutex_ -> client transport
 *      (Note: metaMutex_ and txControlMutex_ are never nested across blocking sends;
 *       snapshotMutex_ is always a leaf lock.)
 */
class TrackRuntime {
public:
    TrackRuntime();
    explicit TrackRuntime(std::unique_ptr<ITelemetryClientTransport> customTransport);
    ~TrackRuntime();

    TrackRuntime(const TrackRuntime&) = delete;
    TrackRuntime& operator=(const TrackRuntime&) = delete;

    void start(uint16_t sessionGroupId = 1, const std::string& overrideSocketDir = {});
    void requestStop() noexcept;
    void stop() noexcept;

    void prepare(double sampleRate, std::size_t numChannels, std::size_t maxBlockSize);
    void release() noexcept;

    void setLoudnessMaxExactBlocks(std::size_t maxExactBlocks);
    void resetLoudnessMeasurement();
    void resetTruePeakMeasurement();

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
    [[nodiscard]] bool hasPendingRegistration() const;
    [[nodiscard]] bool isRegistrationComplete() const;
    [[nodiscard]] uint64_t metadataGeneration() const;
    [[nodiscard]] uint64_t desiredRegistrationGeneration() const;
    [[nodiscard]] uint64_t sentRegistrationGeneration() const;
    [[nodiscard]] uint64_t ackedRegistrationGeneration() const;
    [[nodiscard]] bool consumeUidReassignedFlag() noexcept;
    [[nodiscard]] TrackUiSnapshot snapshot() const;
    [[nodiscard]] bool isWorkerJoined() const noexcept;
    [[nodiscard]] uint64_t selfStopAttemptCount() const noexcept;

    // Real-time audio thread entry points (lock-free atomic, zero heap allocations, read-only on audio pointers)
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

    void initClientCallbacks();
    void startLocked(uint16_t sessionGroupId, const std::string& overrideSocketDir);
    void stopLocked() noexcept;
    void releaseLocked() noexcept;
    void disableAudioGateAndWaitForProducers() noexcept;

    void startWorker();
    void stopWorker() noexcept;
    [[nodiscard]] bool isOnWorkerThread() const noexcept;
    void workerLoop();
    [[nodiscard]] std::size_t drainRingLocked(bool feedLoudness = true,
                                              bool feedTruePeak = true) const noexcept;
    void drainAudioForSnapshot() const;
    [[nodiscard]] bool hasPendingControlWorkLocked() const noexcept;
    [[nodiscard]] bool sendRegistration();
    [[nodiscard]] bool sendMetadataUpdate();
    [[nodiscard]] bool sendFeatureFrame(const AnalysisResult& res,
                                        const PlayheadSnapshot& ph,
                                        uint64_t droppedSamplesSnapshot,
                                        std::size_t localChannels,
                                        double localSampleRate);
    void sendHeartbeat(uint64_t nowNs);
    void handleServerPacket(const RawPacket& pkt);
    void updateSnapshotFromResult(const AnalysisResult& res,
                                  const LoudnessTelemetrySnapshot& loudnessSnap,
                                  const TruePeakTelemetrySnapshot& truePeakSnap,
                                  const PlayheadSnapshot& ph,
                                  std::size_t localChannels) const;

    const Uuid runtimeInstanceId_;
    const uint32_t hostPid_;

    mutable std::mutex lifecycleMutex_;
    mutable std::mutex dspMutex_;
    mutable std::mutex metaMutex_;
    std::mutex txControlMutex_;

    Uuid persistentTrackUid_;
    std::string trackName_;
    uint32_t colourArgb_ = 0xFF5A6578u;
    bool hasHostName_ = false;
    bool hasHostColour_ = false;
    bool connectionEstablished_ = false;
    uint64_t metadataGeneration_ = 1;
    uint64_t desiredRegGeneration_ = 0;
    uint64_t lastDispatchedRegGeneration_ = 0;
    uint64_t sentRegGeneration_ = 0;
    uint64_t ackedRegGeneration_ = 0;
    uint64_t dirtyMetaGeneration_ = 0;
    uint64_t sentMetaGeneration_ = 0;
    std::deque<uint64_t> inFlightRegGenerations_;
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

    // Audio-thread immutable configuration between prepare() gate quiesce points.
    double safeSampleRateRt_ = 48000.0;
    std::size_t rawChannelCountRt_ = 0;
    bool loudnessFormatSupportedRt_ = false;
    bool audioPrevWasLufsEligible_ = false;
    std::atomic<bool> audioFormatError_{false};

    double sampleRate_ = 48000.0;
    std::size_t numChannels_ = 2;
    mutable SpscAudioRingBuffer ring_;
    mutable BasicAnalyzer analyzer_;
    mutable LoudnessAnalysisHost loudnessHost_;
    mutable TruePeakAnalysisHost truePeakHost_;
    mutable std::size_t maxQueueOccupancyFrames_ = 0;
    mutable std::vector<float> drainL_;
    mutable std::vector<float> drainR_;

    std::unique_ptr<ITelemetryClientTransport> client_;

    mutable std::mutex workerLifecycleMutex_;
    std::condition_variable workerCv_;
    std::atomic<bool> workerStop_{false};
    std::atomic<bool> workerActive_{false};
    bool workerRunning_ = false;
    std::thread::id workerId_{};
    std::atomic<bool> workerJoined_{true};
    std::atomic<uint64_t> selfStopAttempts_{0};
    std::thread worker_;

    mutable std::mutex snapshotMutex_;
    mutable TrackUiSnapshot cachedSnapshot_{};
};

} // namespace md
