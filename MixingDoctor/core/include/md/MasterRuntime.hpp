#pragma once

#include "md/BasicAnalyzer.hpp"
#include "md/ITelemetryTransport.hpp"
#include "md/RuntimeLifecycle.hpp"
#include "md/SessionRegistry.hpp"
#include "md/SpscAudioRingBuffer.hpp"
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
    SessionSnapshot session{};
};

/**
 * Non-JUCE runtime engine for MIXING DOCTOR MASTER.
 *
 * Hosts UdsServer + SessionRegistry and optionally meters the Stereo Out bus
 * without ever modifying or delaying the audio signal.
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
    void refreshSnapshot();

    const uint32_t serverPid_;
    std::atomic<uint16_t> sessionGroupId_{1};
    std::string overrideSocketDir_;

    SessionRegistry registry_;
    UdsServer server_;

    std::atomic<IpcLifecycleState> ipcState_{IpcLifecycleState::Stopped};
    std::atomic<AudioLifecycleState> audioState_{AudioLifecycleState::Released};
    std::atomic<uint64_t> audioGate_{0};
    std::atomic<bool> serverStarted_{false};
    std::atomic<TransportBindStatus> bindStatus_{TransportBindStatus::Ok};
    std::atomic<uint64_t> totalPacketsReceived_{0};
    std::atomic<uint64_t> totalFeatureFramesReceived_{0};

    mutable std::mutex lifecycleMutex_;
    mutable std::mutex dspMutex_;
    double sampleRate_ = 48000.0;
    std::size_t numChannels_ = 2;
    SpscAudioRingBuffer ring_;
    BasicAnalyzer analyzer_;
    std::vector<float> drainL_;
    std::vector<float> drainR_;

    mutable std::mutex workerCvMutex_;
    std::condition_variable workerCv_;
    bool workerStop_ = false;
    bool workerRunning_ = false;
    std::thread::id workerId_{};
    std::atomic<bool> workerJoined_{true};
    std::atomic<uint64_t> selfStopAttempts_{0};
    std::thread worker_;

    mutable std::mutex snapshotMutex_;
    MasterUiSnapshot cachedSnapshot_{};
};

} // namespace md
