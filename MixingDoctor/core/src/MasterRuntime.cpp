#include "md/MasterRuntime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <unistd.h>

namespace md {

namespace {

constexpr std::size_t kDoubleChunkFrames = 512;
constexpr std::size_t kDrainChunkFrames = 2048;
constexpr int kMaintenanceTickMs = 20;

struct AudioGateScope {
    std::atomic<uint64_t>& gate;
    ~AudioGateScope() noexcept { gate.fetch_sub(1u, std::memory_order_release); }
};

} // namespace

MasterRuntime::MasterRuntime()
    : serverPid_(static_cast<uint32_t>(::getpid())),
      registry_(serverPid_) {
    drainL_.assign(kDrainChunkFrames, 0.0f);
    drainR_.assign(kDrainChunkFrames, 0.0f);
    ring_.allocate(2, 32768);
    analyzer_.prepare(48000.0, 2, 2048);

    server_.setCallbacks(
        [this](uint64_t connId, const RawPacket& pkt) {
            totalPacketsReceived_.fetch_add(1u, std::memory_order_relaxed);
            if (pkt.header.messageType == static_cast<uint16_t>(protocol::MessageType::FeatureFrame)) {
                totalFeatureFramesReceived_.fetch_add(1u, std::memory_order_relaxed);
            }
            std::optional<protocol::MasterControlAckPayloadV1> reply;
            if (registry_.handlePacket(connId, pkt, SessionRegistry::steadyNowNs(), reply) &&
                reply.has_value()) {
                (void)server_.sendToConnection(connId,
                                               protocol::MessageType::MasterControlAck,
                                               &*reply,
                                               sizeof(*reply));
            }
        },
        [this](uint64_t connId) { registry_.onConnectionClosed(connId); });

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.serverPid = serverPid_;
    cachedSnapshot_.loudness = loudnessHost_.buildSnapshot(
        ring_.droppedSamples(),
        ring_.activeDroppedSamples(),
        maxQueueOccupancyFrames_,
        audioFormatError_.load(std::memory_order_relaxed));
    cachedSnapshot_.truePeak = truePeakHost_.buildSnapshot(
        ring_.droppedSamples(),
        ring_.activeDroppedSamples(),
        maxQueueOccupancyFrames_,
        audioFormatError_.load(std::memory_order_relaxed));
}

MasterRuntime::~MasterRuntime() {
    if (isOnWorkerThread()) {
        std::abort();
    }
    release();
    stop();
}

TransportBindStatus MasterRuntime::start(uint16_t sessionGroupId, const std::string& overrideSocketDir) {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        return TransportBindStatus::SocketError;
    }
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    return startLocked(sessionGroupId, overrideSocketDir);
}

TransportBindStatus MasterRuntime::startLocked(uint16_t sessionGroupId,
                                               const std::string& overrideSocketDir) {
    if (sessionGroupId < 1u || sessionGroupId > 4u) {
        bindStatus_.store(TransportBindStatus::SocketError, std::memory_order_release);
        return TransportBindStatus::SocketError;
    }

    stopLocked();

    ipcState_.store(IpcLifecycleState::Starting, std::memory_order_release);

    sessionGroupId_.store(sessionGroupId, std::memory_order_release);
    overrideSocketDir_ = overrideSocketDir;

    registry_.clear();
    registry_.setServerPid(serverPid_);

    const TransportBindStatus st = server_.start(sessionGroupId, overrideSocketDir_);
    bindStatus_.store(st, std::memory_order_release);
    serverStarted_.store(st == TransportBindStatus::Ok, std::memory_order_release);

    // Master local audio & LUFS-I worker MUST run independently even when IPC fails/unavailable.
    startWorker();
    if (st == TransportBindStatus::Ok) {
        ipcState_.store(IpcLifecycleState::Running, std::memory_order_release);
    } else {
        ipcState_.store(IpcLifecycleState::Stopped, std::memory_order_release);
    }

    refreshSnapshot();
    return st;
}

void MasterRuntime::requestStop() noexcept {
    {
        std::lock_guard<std::mutex> lock(workerCvMutex_);
        if (workerRunning_) {
            workerStop_ = true;
        }
    }
    workerCv_.notify_all();
    server_.requestStop();
}

void MasterRuntime::stop() noexcept {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        requestStop();
        return;
    }
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    stopLocked();
}

void MasterRuntime::stopLocked() noexcept {
    bool workerIsRunning = false;
    {
        std::lock_guard<std::mutex> lock(workerCvMutex_);
        workerIsRunning = workerRunning_;
    }
    const IpcLifecycleState cur = ipcState_.load(std::memory_order_acquire);
    if (cur == IpcLifecycleState::Stopped &&
        !serverStarted_.load(std::memory_order_acquire) &&
        !workerIsRunning) {
        return;
    }

    ipcState_.store(IpcLifecycleState::Stopping, std::memory_order_release);
    stopWorker();
    server_.stop();
    serverStarted_.store(false, std::memory_order_release);
    registry_.clear();
    ipcState_.store(IpcLifecycleState::Stopped, std::memory_order_release);
    refreshSnapshot();
}

TransportBindStatus MasterRuntime::setSessionGroup(uint16_t sessionGroupId) {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        return TransportBindStatus::SocketError;
    }
    if (sessionGroupId < 1u || sessionGroupId > 4u) {
        return TransportBindStatus::SocketError;
    }

    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    if (sessionGroupId == sessionGroupId_.load(std::memory_order_acquire) &&
        ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running &&
        serverStarted_.load(std::memory_order_acquire)) {
        return bindStatus_.load(std::memory_order_acquire);
    }
    return startLocked(sessionGroupId, overrideSocketDir_);
}

void MasterRuntime::disableAudioGateAndWaitForProducers() noexcept {
    audioGate_.fetch_and(~kAudioEnabledBit, std::memory_order_acq_rel);
    while ((audioGate_.load(std::memory_order_acquire) & kAudioInFlightMask) != 0u) {
        std::this_thread::yield();
    }
}

void MasterRuntime::prepare(double sampleRate, std::size_t numChannels, std::size_t maxBlockSize) {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);

    disableAudioGateAndWaitForProducers();
    audioState_.store(AudioLifecycleState::Preparing, std::memory_order_release);

    const double safeRate = (sampleRate > 1000.0) ? sampleRate : 48000.0;
    const std::size_t safeCh = std::clamp<std::size_t>(numChannels, 1, 2);
    const std::size_t minFrames =
        std::max<std::size_t>(static_cast<std::size_t>(safeRate * 2.0),
                              std::max<std::size_t>(maxBlockSize * 8u, 16384u));

    LoudnessTelemetrySnapshot lufsSnap{};
    TruePeakTelemetrySnapshot tpSnap{};
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        sampleRate_ = safeRate;
        numChannels_ = safeCh;
        safeSampleRateRt_ = safeRate;
        rawChannelCountRt_ = numChannels;
        loudnessFormatSupportedRt_ =
            dsp::IntegratedLoudness::isSupportedSampleRate(sampleRate) &&
            dsp::IntegratedLoudness::isSupportedChannelCount(numChannels) &&
            loudnessHost_.maxExactBlocks() > 0u;
        audioPrevWasLufsEligible_ = false;
        audioFormatError_.store(false, std::memory_order_relaxed);
        maxQueueOccupancyFrames_ = 0;

        ring_.allocate(safeCh, minFrames);
        analyzer_.prepare(safeRate, safeCh, 2048);
        loudnessHost_.configure(
            sampleRate, numChannels, ring_.droppedSamples(), ring_.activeDroppedSamples());
        truePeakHost_.configure(
            sampleRate, numChannels, ring_.droppedSamples(), ring_.activeDroppedSamples());
        lufsSnap = loudnessHost_.buildSnapshot(
            ring_.droppedSamples(),
            ring_.activeDroppedSamples(),
            maxQueueOccupancyFrames_,
            false);
        tpSnap = truePeakHost_.buildSnapshot(
            ring_.droppedSamples(),
            ring_.activeDroppedSamples(),
            maxQueueOccupancyFrames_,
            false);
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.sampleRate =
            (sampleRate > 0.0) ? static_cast<uint32_t>(sampleRate + 0.5) : 0u;
        cachedSnapshot_.numChannels =
            static_cast<uint16_t>(std::min<std::size_t>(numChannels, 65535u));
        cachedSnapshot_.loudness = lufsSnap;
        cachedSnapshot_.truePeak = tpSnap;
    }

    audioState_.store(AudioLifecycleState::Prepared, std::memory_order_release);
    audioGate_.fetch_or(kAudioEnabledBit, std::memory_order_release);

    if (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running) {
        workerCv_.notify_all();
    }
}

void MasterRuntime::release() noexcept {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    releaseLocked();
}

void MasterRuntime::releaseLocked() noexcept {
    if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Released) {
        return;
    }

    audioState_.store(AudioLifecycleState::Releasing, std::memory_order_release);
    disableAudioGateAndWaitForProducers();

    AnalysisResult busRes{};
    LoudnessTelemetrySnapshot lufsSnap{};
    TruePeakTelemetrySnapshot tpSnap{};
    std::size_t localChannels = 2;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        localChannels = numChannels_;
        audioPrevWasLufsEligible_ = false;
        audioFormatError_.store(false, std::memory_order_relaxed);
        maxQueueOccupancyFrames_ = 0;
        ring_.reset();
        analyzer_.reset();
        loudnessHost_.resetForRelease(ring_.droppedSamples(), ring_.activeDroppedSamples());
        truePeakHost_.resetForRelease(ring_.droppedSamples(), ring_.activeDroppedSamples());
        analyzer_.computeResult(busRes);
        lufsSnap = loudnessHost_.buildSnapshot(
            ring_.droppedSamples(),
            ring_.activeDroppedSamples(),
            maxQueueOccupancyFrames_,
            false);
        tpSnap = truePeakHost_.buildSnapshot(
            ring_.droppedSamples(),
            ring_.activeDroppedSamples(),
            maxQueueOccupancyFrames_,
            false);
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.masterBusRmsDb = busRes.rmsDb;
        cachedSnapshot_.masterBusPeakDb = busRes.peakDb;
        if (localChannels == 1) {
            cachedSnapshot_.masterBusRmsDb[1] = busRes.rmsDb[0];
            cachedSnapshot_.masterBusPeakDb[1] = busRes.peakDb[0];
        }
        cachedSnapshot_.masterBusSilent = busRes.isSilent;
        cachedSnapshot_.masterBusPlaying = false;
        cachedSnapshot_.droppedAudioSamples = ring_.droppedSamples();
        cachedSnapshot_.loudness = lufsSnap;
        cachedSnapshot_.truePeak = tpSnap;
    }

    audioState_.store(AudioLifecycleState::Released, std::memory_order_release);
}

void MasterRuntime::setLoudnessMaxExactBlocks(std::size_t maxExactBlocks) {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    std::lock_guard<std::mutex> dspLock(dspMutex_);
    loudnessHost_.setMaxExactBlocks(maxExactBlocks);
}

void MasterRuntime::resetLoudnessMeasurement() {
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
            (void)drainRingLocked(false, true);
        }
        loudnessHost_.resetMeasurementSession(
            ring_.droppedSamples(), ring_.activeDroppedSamples());
        if (loudnessHost_.isFormatSupported()) {
            audioFormatError_.store(false, std::memory_order_relaxed);
        }
    }
    refreshSnapshot();
}

void MasterRuntime::resetTruePeakMeasurement() {
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
            (void)drainRingLocked(true, false);
        }
        truePeakHost_.resetMeasurementSession(
            ring_.droppedSamples(), ring_.activeDroppedSamples());
        if (truePeakHost_.isFormatSupported()) {
            audioFormatError_.store(false, std::memory_order_relaxed);
        }
    }
    refreshSnapshot();
}

void MasterRuntime::tapAudioFloat(const float* const* channelPtrs,
                                  std::size_t numChannels,
                                  std::size_t numSamples,
                                  const PlayheadSnapshot& playhead,
                                  bool isBypassed) noexcept {
    isBypassed_.store(isBypassed, std::memory_order_relaxed);
    if ((audioGate_.load(std::memory_order_acquire) & kAudioEnabledBit) == 0u) {
        return;
    }
    const uint64_t prev = audioGate_.fetch_add(1u, std::memory_order_acq_rel);
    AudioGateScope scope{audioGate_};
    if ((prev & kAudioEnabledBit) == 0u) {
        return;
    }

    const bool mismatch =
        !loudnessFormatSupportedRt_ ||
        (numChannels != rawChannelCountRt_) ||
        !dsp::IntegratedLoudness::isSupportedChannelCount(numChannels);
    if (numSamples > 0 && (channelPtrs == nullptr || numChannels == 0)) {
        audioFormatError_.store(true, std::memory_order_relaxed);
        audioPrevWasLufsEligible_ = false;
        return;
    }
    if (mismatch) {
        audioFormatError_.store(true, std::memory_order_relaxed);
    }

    const bool currEligible = playhead.isPlaying && !isBypassed && !mismatch;
    const bool transitionDisc = currEligible && !audioPrevWasLufsEligible_;
    audioPrevWasLufsEligible_ = currEligible;

    (void)ring_.pushFramedBlock(
        channelPtrs, numChannels, numSamples, playhead, isBypassed, mismatch, transitionDisc);
}

void MasterRuntime::tapAudioDouble(const double* const* channelPtrs,
                                   std::size_t numChannels,
                                   std::size_t numSamples,
                                   const PlayheadSnapshot& playhead,
                                   bool isBypassed) noexcept {
    isBypassed_.store(isBypassed, std::memory_order_relaxed);
    if ((audioGate_.load(std::memory_order_acquire) & kAudioEnabledBit) == 0u) {
        return;
    }
    const uint64_t prev = audioGate_.fetch_add(1u, std::memory_order_acq_rel);
    AudioGateScope scope{audioGate_};
    if ((prev & kAudioEnabledBit) == 0u) {
        return;
    }

    const bool mismatch =
        !loudnessFormatSupportedRt_ ||
        (numChannels != rawChannelCountRt_) ||
        !dsp::IntegratedLoudness::isSupportedChannelCount(numChannels);
    if (mismatch && numSamples > 0) {
        audioFormatError_.store(true, std::memory_order_relaxed);
    }

    const bool currEligible = playhead.isPlaying && !isBypassed && !mismatch;
    const bool transitionDisc = currEligible && !audioPrevWasLufsEligible_;
    audioPrevWasLufsEligible_ = currEligible;

    if (numSamples == 0) {
        (void)ring_.pushFramedBlock(
            nullptr, 0, 0, playhead, isBypassed, mismatch, transitionDisc);
        return;
    }
    if (channelPtrs == nullptr || numChannels == 0) {
        audioFormatError_.store(true, std::memory_order_relaxed);
        audioPrevWasLufsEligible_ = false;
        return;
    }

    const std::size_t numChunks = (numSamples + kDoubleChunkFrames - 1u) / kDoubleChunkFrames;
    if (!ring_.canAcceptFramedBlocks(numSamples, numChunks)) {
        ring_.recordDroppedFramedBlock(numSamples, playhead, isBypassed);
        return;
    }

    std::array<float, kDoubleChunkFrames> tmpL{};
    std::array<float, kDoubleChunkFrames> tmpR{};
    const std::size_t safeCh = std::min<std::size_t>(numChannels, 2);

    std::size_t offset = 0;
    while (offset < numSamples) {
        const std::size_t chunk = std::min<std::size_t>(numSamples - offset, kDoubleChunkFrames);
        const double* srcL = channelPtrs[0];
        if (srcL != nullptr) {
            for (std::size_t i = 0; i < chunk; ++i) {
                tmpL[i] = static_cast<float>(srcL[offset + i]);
            }
        } else {
            tmpL.fill(0.0f);
        }

        const float* ptrs[2] = {tmpL.data(), nullptr};
        if (safeCh > 1) {
            const double* srcR = channelPtrs[1];
            if (srcR != nullptr) {
                for (std::size_t i = 0; i < chunk; ++i) {
                    tmpR[i] = static_cast<float>(srcR[offset + i]);
                }
            } else {
                tmpR.fill(0.0f);
            }
            ptrs[1] = tmpR.data();
        }

        PlayheadSnapshot chunkPlayhead = playhead;
        if (playhead.dawTimeValid && safeSampleRateRt_ > 0.0) {
            chunkPlayhead.dawTimeSec =
                playhead.dawTimeSec + static_cast<double>(offset) / safeSampleRateRt_;
        }

        (void)ring_.pushFramedBlock(
            ptrs,
            numChannels,
            chunk,
            chunkPlayhead,
            isBypassed,
            mismatch,
            (offset == 0) ? transitionDisc : false);
        offset += chunk;
    }
}

MasterUiSnapshot MasterRuntime::snapshot() const {
    if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared &&
        !workerActive_.load(std::memory_order_acquire)) {
        refreshSnapshot();
    }
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    return cachedSnapshot_;
}

TransportBindStatus MasterRuntime::lastBindStatus() const noexcept {
    return bindStatus_.load(std::memory_order_acquire);
}

std::string MasterRuntime::resolvedSocketPath() const {
    return server_.resolvedSocketPath();
}

uint16_t MasterRuntime::sessionGroupId() const noexcept {
    return sessionGroupId_.load(std::memory_order_acquire);
}

IpcLifecycleState MasterRuntime::ipcState() const noexcept {
    return ipcState_.load(std::memory_order_acquire);
}

AudioLifecycleState MasterRuntime::audioState() const noexcept {
    return audioState_.load(std::memory_order_acquire);
}

bool MasterRuntime::isWorkerJoined() const noexcept {
    return workerJoined_.load(std::memory_order_acquire);
}

uint64_t MasterRuntime::selfStopAttemptCount() const noexcept {
    return selfStopAttempts_.load(std::memory_order_relaxed);
}

bool MasterRuntime::isOnWorkerThread() const noexcept {
    std::lock_guard<std::mutex> lock(workerCvMutex_);
    return workerId_ != std::thread::id{} && workerId_ == std::this_thread::get_id();
}

void MasterRuntime::startWorker() {
    std::lock_guard<std::mutex> lock(workerCvMutex_);
    if (workerRunning_) {
        return;
    }
    workerStop_ = false;
    workerRunning_ = true;
    workerActive_.store(true, std::memory_order_release);
    workerJoined_.store(false, std::memory_order_release);
    worker_ = std::thread(&MasterRuntime::workerLoop, this);
    workerId_ = worker_.get_id();
}

void MasterRuntime::stopWorker() noexcept {
    {
        std::lock_guard<std::mutex> lock(workerCvMutex_);
        if (!workerRunning_) {
            return;
        }
        workerStop_ = true;
        if (workerId_ == std::this_thread::get_id()) {
            // Defensive guard: never detach or self-join from the worker thread itself.
            selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
            workerCv_.notify_all();
            return;
        }
    }
    workerCv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(workerCvMutex_);
    workerId_ = std::thread::id{};
    workerRunning_ = false;
    workerActive_.store(false, std::memory_order_release);
    workerJoined_.store(true, std::memory_order_release);
}

std::size_t MasterRuntime::drainRingLocked(bool feedLoudness, bool feedTruePeak) const noexcept {
    float* drainPtrs[2] = {drainL_.data(), drainR_.data()};
    const std::size_t queuedNow = ring_.availableToRead();
    if (queuedNow > maxQueueOccupancyFrames_) {
        maxQueueOccupancyFrames_ = queuedNow;
    }

    std::size_t drainedTotal = 0;
    for (;;) {
        AudioBlockDescriptor desc{};
        bool isStart = false;
        bool isEnd = false;
        const std::size_t popped = ring_.popFramedBlock(
            drainPtrs, numChannels_, kDrainChunkFrames, desc, isStart, isEnd);
        if (popped == 0) {
            break;
        }
        const float* roPtrs[2] = {drainL_.data(), drainR_.data()};
        analyzer_.pushSamples(roPtrs, numChannels_, popped);
        if (feedLoudness) {
            loudnessHost_.processFramedAudioChunk(roPtrs, popped, desc, isStart, isEnd);
        }
        if (feedTruePeak) {
            truePeakHost_.processFramedAudioChunk(roPtrs, popped, desc, isStart, isEnd);
        }
        drainedTotal += popped;
    }
    return drainedTotal;
}

void MasterRuntime::workerLoop() {
    auto lastPruneAt = std::chrono::steady_clock::now();

    for (;;) {
        {
            std::unique_lock<std::mutex> lock(workerCvMutex_);
            workerCv_.wait_for(lock, std::chrono::milliseconds(kMaintenanceTickMs), [this] {
                return workerStop_;
            });
            if (workerStop_) {
                break;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - lastPruneAt >= std::chrono::milliseconds(250)) {
            lastPruneAt = now;
            (void)registry_.pruneStale(SessionRegistry::steadyNowNs());
        }

        refreshSnapshot();
    }
}

void MasterRuntime::refreshSnapshot() const {
    AnalysisResult busRes{};
    LoudnessTelemetrySnapshot lufsSnap{};
    TruePeakTelemetrySnapshot tpSnap{};
    PlayheadSnapshot ph{};
    std::size_t localChannels = 2;
    uint64_t droppedAudio = 0;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        localChannels = numChannels_;
        if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
            (void)drainRingLocked(true, true);
            analyzer_.computeResult(busRes);
            (void)ring_.tryReadLatestPlayhead(ph);
        }
        droppedAudio = ring_.droppedSamples();
        const uint64_t activeDropped = ring_.activeDroppedSamples();
        const bool fmtErr = audioFormatError_.load(std::memory_order_relaxed);
        lufsSnap = loudnessHost_.buildSnapshot(
            droppedAudio, activeDropped, maxQueueOccupancyFrames_, fmtErr);
        tpSnap = truePeakHost_.buildSnapshot(
            droppedAudio, activeDropped, maxQueueOccupancyFrames_, fmtErr);
    }

    const uint64_t nowNs = SessionRegistry::steadyNowNs();
    SessionSnapshot sess = registry_.snapshot(nowNs);

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.bindStatus = bindStatus_.load(std::memory_order_acquire);
    cachedSnapshot_.serverStarted = serverStarted_.load(std::memory_order_acquire);
    cachedSnapshot_.resolvedSocketPath = server_.resolvedSocketPath();
    cachedSnapshot_.diagnosticLog = server_.diagnosticLog();
    cachedSnapshot_.serverPid = serverPid_;
    cachedSnapshot_.sessionGroupId = sessionGroupId_.load(std::memory_order_acquire);
    cachedSnapshot_.activeConnections = server_.activeConnectionCount();
    cachedSnapshot_.totalPacketsReceived = totalPacketsReceived_.load(std::memory_order_relaxed);
    cachedSnapshot_.totalFeatureFramesReceived =
        totalFeatureFramesReceived_.load(std::memory_order_relaxed);
    cachedSnapshot_.masterBusRmsDb = busRes.rmsDb;
    cachedSnapshot_.masterBusPeakDb = busRes.peakDb;
    if (localChannels == 1) {
        cachedSnapshot_.masterBusRmsDb[1] = busRes.rmsDb[0];
        cachedSnapshot_.masterBusPeakDb[1] = busRes.peakDb[0];
    }
    cachedSnapshot_.masterBusSilent = busRes.isSilent;
    cachedSnapshot_.masterBusBypassed = isBypassed_.load(std::memory_order_relaxed);
    cachedSnapshot_.masterBusPlaying = ph.isPlaying;
    cachedSnapshot_.droppedAudioSamples = droppedAudio;
    cachedSnapshot_.loudness = lufsSnap;
    cachedSnapshot_.truePeak = tpSnap;
    cachedSnapshot_.session = std::move(sess);
}

} // namespace md
