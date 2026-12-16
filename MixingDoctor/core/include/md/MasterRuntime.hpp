#pragma once

#include "md/BasicAnalyzer.hpp"
#include "md/ITelemetryTransport.hpp"
#include "md/LoudnessTelemetry.hpp"
#include "md/RuntimeLifecycle.hpp"
#include "md/SessionRegistry.hpp"
#include "md/SpscAudioRingBuffer.hpp"
#include "md/TruePeakTelemetry.hpp"
#include "md/UdsTransport.hpp"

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

struct MasterUiSnapshot {
    TransportBindStatus bindStatus = TransportBindStatus::Ok;
    bool serverStarted = false;
    std::string resolvedSocketPath;
    std::string diagnosticLog;
    uint32_t serverPid = 0;
    uint16_t sessionGroupId = 1;
    std::size_t activeConnections = 0;
    uint64_t totalPacketsReceived = 0;
    uint64_t totalFeatureFramesReceived = 0;
    std::array<float, 2> masterBusRmsDb{-120.0f, -120.0f};
    std::array<float, 2> masterBusPeakDb{-120.0f, -120.0f};
    bool masterBusSilent = true;
    bool masterBusBypassed = false;
    bool masterBusPlaying = false;
    uint32_t sampleRate = 48000;
    uint16_t numChannels = 2;
    uint64_t droppedAudioSamples = 0;
    LoudnessTelemetrySnapshot loudness{};
    TruePeakTelemetrySnapshot truePeak{};
    SessionSnapshot session{};
};

/**
 * Non-JUCE runtime engine for MIXING DOCTOR MASTER.
 *
 * Hosts UdsServer + SessionRegistry and independently meters & measures BS.1770-4
 * Integrated Loudness (LUFS-I) on the Stereo Out bus without ever modifying,
 * delaying, or combining TRACK LUFS values.
 *
 * Threading & lock-ordering contract mirrors TrackRuntime:
 *  - tapAudioFloat() / tapAudioDouble() are strictly lock-free atomic on the
 *    real-time audio thread: zero mutexes, zero heap allocations, zero thread
 *    joins, zero I/O.
 *  - prepare() / release() / start() / stop() / setSessionGroup() are
 *    serialized under lifecycleMutex_, with independent AudioLifecycleState
 *    and IpcLifecycleState machines.
 *  - Fixed non-RT lock hierarchy (never invert):
 *      lifecycleMutex_ -> dspMutex_ -> snapshotMutex_
 *      workerCvMutex_ is never nested with lifecycleMutex_ or held across thread joins.
 */
class MasterRuntime {
public:
    MasterRuntime();
    ~MasterRuntime();

    MasterRuntime(const MasterRuntime&) = delete;
    MasterRuntime& operator=(const MasterRuntime&) = delete;

    [[nodiscard]] TransportBindStatus start(uint16_t sessionGroupId = 1,
                                            const std::string& overrideSocketDir = {});
    void requestStop() noexcept;
    void stop() noexcept;

    [[nodiscard]] TransportBindStatus setSessionGroup(uint16_t sessionGroupId);

    void prepare(double sampleRate, std::size_t numChannels, std::size_t maxBlockSize);
    void release() noexcept;

    void setLoudnessMaxExactBlocks(std::size_t maxExactBlocks);
    void resetLoudnessMeasurement();
    void resetTruePeakMeasurement();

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

    [[nodiscard]] MasterUiSnapshot snapshot() const;
    [[nodiscard]] TransportBindStatus lastBindStatus() const noexcept;
    [[nodiscard]] std::string resolvedSocketPath() const;
    [[nodiscard]] uint16_t sessionGroupId() const noexcept;
    [[nodiscard]] IpcLifecycleState ipcState() const noexcept;
    [[nodiscard]] AudioLifecycleState audioState() const noexcept;
    [[nodiscard]] bool isWorkerJoined() const noexcept;
    [[nodiscard]] uint64_t selfStopAttemptCount() const noexcept;

private:
    static constexpr uint64_t kAudioEnabledBit = uint64_t{1} << 63;
    static constexpr uint64_t kAudioInFlightMask = kAudioEnabledBit - 1u;

    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "MasterRuntime audioGate_ requires lock-free std::atomic<uint64_t>");

    TransportBindStatus startLocked(uint16_t sessionGroupId, const std::string& overrideSocketDir);
    void stopLocked() noexcept;
    void releaseLocked() noexcept;
    void disableAudioGateAndWaitForProducers() noexcept;

    void startWorker();
    void stopWorker() noexcept;
    [[nodiscard]] bool isOnWorkerThread() const noexcept;
    void workerLoop();
    [[nodiscard]] std::size_t drainRingLocked(bool feedLoudness = true,
                                              bool feedTruePeak = true) const noexcept;
    void refreshSnapshot() const;

    const uint32_t serverPid_;
    std::atomic<uint16_t> sessionGroupId_{1};
    std::string overrideSocketDir_;

    SessionRegistry registry_;
    UdsServer server_;

    std::atomic<IpcLifecycleState> ipcState_{IpcLifecycleState::Stopped};
    std::atomic<AudioLifecycleState> audioState_{AudioLifecycleState::Released};
    std::atomic<uint64_t> audioGate_{0};
    std::atomic<bool> isBypassed_{false};
    std::atomic<bool> serverStarted_{false};
    std::atomic<TransportBindStatus> bindStatus_{TransportBindStatus::Ok};
    std::atomic<uint64_t> totalPacketsReceived_{0};
    std::atomic<uint64_t> totalFeatureFramesReceived_{0};

    // Audio-thread immutable configuration between prepare() gate quiesce points.
    double safeSampleRateRt_ = 48000.0;
    std::size_t rawChannelCountRt_ = 0;
    bool loudnessFormatSupportedRt_ = false;
    bool audioPrevWasLufsEligible_ = false;
    std::atomic<bool> audioFormatError_{false};

    mutable std::mutex lifecycleMutex_;
    mutable std::mutex dspMutex_;
    double sampleRate_ = 48000.0;
    std::size_t numChannels_ = 2;
    mutable SpscAudioRingBuffer ring_;
    mutable BasicAnalyzer analyzer_;
    mutable LoudnessAnalysisHost loudnessHost_;
    mutable TruePeakAnalysisHost truePeakHost_;
    mutable std::size_t maxQueueOccupancyFrames_ = 0;
    mutable std::vector<float> drainL_;
    mutable std::vector<float> drainR_;

    mutable std::mutex workerCvMutex_;
    std::condition_variable workerCv_;
    bool workerStop_ = false;
    std::atomic<bool> workerActive_{false};
    bool workerRunning_ = false;
    std::thread::id workerId_{};
    std::atomic<bool> workerJoined_{true};
    std::atomic<uint64_t> selfStopAttempts_{0};
    std::thread worker_;

    mutable std::mutex snapshotMutex_;
    mutable MasterUiSnapshot cachedSnapshot_{};
};

} // namespace md
