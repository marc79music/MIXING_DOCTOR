#include "md/TrackRuntime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iterator>
#include <unistd.h>

namespace md {

namespace {

constexpr std::size_t kDoubleChunkFrames = 512;
constexpr std::size_t kDrainChunkFrames = 2048;
constexpr int kWorkerTickMs = 15;
constexpr auto kFeatureInterval = std::chrono::milliseconds(66);
constexpr auto kHeartbeatInterval = std::chrono::milliseconds(500);

uint64_t steadyNowNs() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

struct AudioGateScope {
    std::atomic<uint64_t>& gate;
    ~AudioGateScope() noexcept { gate.fetch_sub(1u, std::memory_order_release); }
};

bool isValidGroupId(uint16_t groupId) noexcept {
    return groupId >= 1u && groupId <= 4u;
}

} // namespace

TrackRuntime::TrackRuntime()
    : TrackRuntime(std::make_unique<UdsClient>()) {}

TrackRuntime::TrackRuntime(std::unique_ptr<ITelemetryClientTransport> customTransport)
    : runtimeInstanceId_(Uuid::generateV4()),
      hostPid_(static_cast<uint32_t>(::getpid())),
      persistentTrackUid_(Uuid::generateV4()),
      client_(customTransport ? std::move(customTransport) : std::make_unique<UdsClient>()) {
    drainL_.assign(kDrainChunkFrames, 0.0f);
    drainR_.assign(kDrainChunkFrames, 0.0f);
    ring_.allocate(2, 32768);
    analyzer_.prepare(48000.0, 2, 2048);

    initClientCallbacks();

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.runtimeIdHex = runtimeInstanceId_.toShortHex(8);
    cachedSnapshot_.persistentUidHex = persistentTrackUid_.toShortHex(8);
    cachedSnapshot_.persistentUidFull = persistentTrackUid_.toString();
    cachedSnapshot_.displayName = "Track " + cachedSnapshot_.persistentUidHex;
    cachedSnapshot_.hostPid = hostPid_;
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

TrackRuntime::~TrackRuntime() {
    if (isOnWorkerThread()) {
        std::abort();
    }
    release();
    stop();
}

void TrackRuntime::initClientCallbacks() {
    client_->setReconnectBackoffMs(500);
    client_->setCallbacks(
        [this](const RawPacket& pkt) { handleServerPacket(pkt); },
        [this](ClientConnectionState st) {
            if (st == ClientConnectionState::Connected) {
                sessionConflict_.store(false, std::memory_order_relaxed);
                {
                    std::lock_guard<std::mutex> lock(metaMutex_);
                    connectionEstablished_ = true;
                    sentRegGeneration_ = 0;
                    lastDispatchedRegGeneration_ = 0;
                    ackedRegGeneration_ = 0;
                    inFlightRegGenerations_.clear();
                    desiredRegGeneration_ = metadataGeneration_;
                }
            } else if (st == ClientConnectionState::Disconnected ||
                       st == ClientConnectionState::Reconnecting) {
                serverPid_.store(0, std::memory_order_relaxed);
                {
                    std::lock_guard<std::mutex> lock(metaMutex_);
                    connectionEstablished_ = false;
                    sentRegGeneration_ = 0;
                    lastDispatchedRegGeneration_ = 0;
                    ackedRegGeneration_ = 0;
                    inFlightRegGenerations_.clear();
                    if (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running) {
                        desiredRegGeneration_ = metadataGeneration_;
                    }
                }
            }

            const std::string sockPathCopy = client_->resolvedSocketPath();
            {
                std::lock_guard<std::mutex> lock(snapshotMutex_);
                cachedSnapshot_.connectionState = st;
                cachedSnapshot_.resolvedSocketPath = sockPathCopy;
            }

            {
                std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
                workerCv_.notify_all();
            }
        });
}

void TrackRuntime::start(uint16_t sessionGroupId, const std::string& overrideSocketDir) {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    if (!isValidGroupId(sessionGroupId)) {
        return;
    }
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    startLocked(sessionGroupId, overrideSocketDir);
}

void TrackRuntime::startLocked(uint16_t sessionGroupId, const std::string& overrideSocketDir) {
    if (!isValidGroupId(sessionGroupId)) {
        return;
    }

    stopLocked();

    ipcState_.store(IpcLifecycleState::Starting, std::memory_order_release);
    sessionGroupId_.store(sessionGroupId, std::memory_order_release);

    std::string dirCopy;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        overrideSocketDir_ = overrideSocketDir;
        dirCopy = overrideSocketDir_;
        connectionEstablished_ = false;
        desiredRegGeneration_ = metadataGeneration_;
        lastDispatchedRegGeneration_ = 0;
        sentRegGeneration_ = 0;
        ackedRegGeneration_ = 0;
        inFlightRegGenerations_.clear();
    }

    client_->start(sessionGroupId, dirCopy);
    startWorker();
    ipcState_.store(IpcLifecycleState::Running, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        workerCv_.notify_all();
    }

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.sessionGroupId = sessionGroupId;
    cachedSnapshot_.resolvedSocketPath = client_->resolvedSocketPath();
}

void TrackRuntime::requestStop() noexcept {
    {
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        if (workerRunning_) {
            workerStop_.store(true, std::memory_order_release);
        }
    }
    workerCv_.notify_all();
    client_->requestStop();
}

void TrackRuntime::stop() noexcept {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        requestStop();
        return;
    }
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    stopLocked();
}

void TrackRuntime::stopLocked() noexcept {
    const IpcLifecycleState cur = ipcState_.load(std::memory_order_acquire);
    if (cur == IpcLifecycleState::Stopped) {
        return;
    }

    ipcState_.store(IpcLifecycleState::Stopping, std::memory_order_release);
    stopWorker();

    {
        std::lock_guard<std::mutex> txCtrlLock(txControlMutex_);
        if (client_->connectionState() == ClientConnectionState::Connected) {
            protocol::HeartbeatPayloadV1 disc{};
            runtimeInstanceId_.copyTo(disc.runtimeInstanceId);
            disc.steadyTimestampNs = steadyNowNs();
            if (client_->sendPacket(protocol::MessageType::Disconnect, &disc, sizeof(disc))) {
                (void)client_->waitUntilTxDrained(50);
            }
        }
    }

    client_->stop();
    serverPid_.store(0, std::memory_order_relaxed);
    masterTrackCount_.store(0, std::memory_order_relaxed);
    sessionConflict_.store(false, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        connectionEstablished_ = false;
        desiredRegGeneration_ = 0;
        lastDispatchedRegGeneration_ = 0;
        sentRegGeneration_ = 0;
        ackedRegGeneration_ = 0;
        inFlightRegGenerations_.clear();
    }
    ipcState_.store(IpcLifecycleState::Stopped, std::memory_order_release);
}

void TrackRuntime::disableAudioGateAndWaitForProducers() noexcept {
    audioGate_.fetch_and(~kAudioEnabledBit, std::memory_order_acq_rel);
    while ((audioGate_.load(std::memory_order_acquire) & kAudioInFlightMask) != 0u) {
        std::this_thread::yield();
    }
}

void TrackRuntime::prepare(double sampleRate, std::size_t numChannels, std::size_t maxBlockSize) {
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
        {
            std::lock_guard<std::mutex> lock(metaMutex_);
            ++metadataGeneration_;
            desiredRegGeneration_ = metadataGeneration_;
        }
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        workerCv_.notify_all();
    }
}

void TrackRuntime::release() noexcept {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    releaseLocked();
}

void TrackRuntime::releaseLocked() noexcept {
    if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Released) {
        return;
    }

    audioState_.store(AudioLifecycleState::Releasing, std::memory_order_release);
    disableAudioGateAndWaitForProducers();

    AnalysisResult res{};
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
        analyzer_.computeResult(res);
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
        cachedSnapshot_.rmsDb = res.rmsDb;
        cachedSnapshot_.peakDb = res.peakDb;
        if (localChannels == 1) {
            cachedSnapshot_.rmsDb[1] = res.rmsDb[0];
            cachedSnapshot_.peakDb[1] = res.peakDb[0];
        }
        cachedSnapshot_.isSilent = res.isSilent;
        cachedSnapshot_.isPlaying = false;
        cachedSnapshot_.loudness = lufsSnap;
        cachedSnapshot_.truePeak = tpSnap;
    }

    audioState_.store(AudioLifecycleState::Released, std::memory_order_release);
}

void TrackRuntime::setLoudnessMaxExactBlocks(std::size_t maxExactBlocks) {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    std::lock_guard<std::mutex> dspLock(dspMutex_);
    loudnessHost_.setMaxExactBlocks(maxExactBlocks);
}

void TrackRuntime::resetLoudnessMeasurement() {
    AnalysisResult res{};
    LoudnessTelemetrySnapshot lufsSnap{};
    TruePeakTelemetrySnapshot tpSnap{};
    PlayheadSnapshot ph{};
    std::size_t localChannels = 2;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        localChannels = numChannels_;
        if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
            (void)drainRingLocked(false, true);
        }
        loudnessHost_.resetMeasurementSession(
            ring_.droppedSamples(), ring_.activeDroppedSamples());
        if (loudnessHost_.isFormatSupported()) {
            audioFormatError_.store(false, std::memory_order_relaxed);
        }
        analyzer_.computeResult(res);
        (void)ring_.tryReadLatestPlayhead(ph);
        const uint64_t dropped = ring_.droppedSamples();
        const uint64_t activeDropped = ring_.activeDroppedSamples();
        const bool fmtErr = audioFormatError_.load(std::memory_order_relaxed);
        lufsSnap = loudnessHost_.buildSnapshot(
            dropped, activeDropped, maxQueueOccupancyFrames_, fmtErr);
        tpSnap = truePeakHost_.buildSnapshot(
            dropped, activeDropped, maxQueueOccupancyFrames_, fmtErr);
    }

    updateSnapshotFromResult(res, lufsSnap, tpSnap, ph, localChannels);
}

void TrackRuntime::resetTruePeakMeasurement() {
    AnalysisResult res{};
    LoudnessTelemetrySnapshot lufsSnap{};
    TruePeakTelemetrySnapshot tpSnap{};
    PlayheadSnapshot ph{};
    std::size_t localChannels = 2;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        localChannels = numChannels_;
        if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
            (void)drainRingLocked(true, false);
        }
        truePeakHost_.resetMeasurementSession(
            ring_.droppedSamples(), ring_.activeDroppedSamples());
        if (truePeakHost_.isFormatSupported()) {
            audioFormatError_.store(false, std::memory_order_relaxed);
        }
        analyzer_.computeResult(res);
        (void)ring_.tryReadLatestPlayhead(ph);
        const uint64_t dropped = ring_.droppedSamples();
        const uint64_t activeDropped = ring_.activeDroppedSamples();
        const bool fmtErr = audioFormatError_.load(std::memory_order_relaxed);
        lufsSnap = loudnessHost_.buildSnapshot(
            dropped, activeDropped, maxQueueOccupancyFrames_, fmtErr);
        tpSnap = truePeakHost_.buildSnapshot(
            dropped, activeDropped, maxQueueOccupancyFrames_, fmtErr);
    }

    updateSnapshotFromResult(res, lufsSnap, tpSnap, ph, localChannels);
}

void TrackRuntime::setSessionGroup(uint16_t sessionGroupId) {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        return;
    }
    if (!isValidGroupId(sessionGroupId)) {
        return;
    }

    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    if (sessionGroupId == sessionGroupId_.load(std::memory_order_acquire)) {
        return;
    }

    std::string dirCopy;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        dirCopy = overrideSocketDir_;
    }

    const bool running = (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running);
    if (running) {
        stopWorker();
        {
            std::lock_guard<std::mutex> txCtrlLock(txControlMutex_);
            if (client_->connectionState() == ClientConnectionState::Connected) {
                protocol::HeartbeatPayloadV1 disc{};
                runtimeInstanceId_.copyTo(disc.runtimeInstanceId);
                disc.steadyTimestampNs = steadyNowNs();
                if (client_->sendPacket(protocol::MessageType::Disconnect, &disc, sizeof(disc))) {
                    (void)client_->waitUntilTxDrained(25);
                }
            }
        }
        client_->stop();
        serverPid_.store(0, std::memory_order_relaxed);
        masterTrackCount_.store(0, std::memory_order_relaxed);
        sessionConflict_.store(false, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(metaMutex_);
            connectionEstablished_ = false;
            desiredRegGeneration_ = metadataGeneration_;
            lastDispatchedRegGeneration_ = 0;
            sentRegGeneration_ = 0;
            ackedRegGeneration_ = 0;
            inFlightRegGenerations_.clear();
        }
        sessionGroupId_.store(sessionGroupId, std::memory_order_release);
        client_->start(sessionGroupId, dirCopy);
        startWorker();
    } else {
        sessionGroupId_.store(sessionGroupId, std::memory_order_release);
    }

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.sessionGroupId = sessionGroupId;
    cachedSnapshot_.resolvedSocketPath = client_->resolvedSocketPath();
}

void TrackRuntime::setTrackMetadata(const std::string& name,
                                    bool hasName,
                                    uint32_t colourArgb,
                                    bool hasColour) {
    std::string effectiveName;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        const uint32_t nextColour = hasColour ? colourArgb : 0xFF5A6578u;
        const bool changed = (trackName_ != name) || (hasHostName_ != hasName) ||
                             (colourArgb_ != nextColour) || (hasHostColour_ != hasColour);
        if (!changed) {
            return;
        }
        trackName_ = name;
        hasHostName_ = hasName;
        colourArgb_ = nextColour;
        hasHostColour_ = hasColour;
        ++metadataGeneration_;
        dirtyMetaGeneration_ = metadataGeneration_;
        effectiveName = (hasHostName_ && !trackName_.empty())
                            ? trackName_
                            : ("Track " + persistentTrackUid_.toShortHex(8));
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.displayName = effectiveName;
        cachedSnapshot_.colourArgb = hasColour ? colourArgb : 0xFF5A6578u;
    }

    {
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        workerCv_.notify_all();
    }
}

void TrackRuntime::setPersistentTrackUid(const Uuid& uid) {
    if (uid.isNull()) {
        return;
    }

    std::string effectiveName;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (persistentTrackUid_ == uid) {
            return;
        }
        persistentTrackUid_ = uid;
        ++metadataGeneration_;
        desiredRegGeneration_ = metadataGeneration_;
        dirtyMetaGeneration_ = metadataGeneration_;
        effectiveName = (hasHostName_ && !trackName_.empty())
                            ? trackName_
                            : ("Track " + persistentTrackUid_.toShortHex(8));
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.persistentUidHex = uid.toShortHex(8);
        cachedSnapshot_.persistentUidFull = uid.toString();
        cachedSnapshot_.displayName = effectiveName;
    }

    {
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        workerCv_.notify_all();
    }
}

void TrackRuntime::setManualRole(uint16_t role) noexcept {
    manualRole_.store(role, std::memory_order_release);
}

Uuid TrackRuntime::persistentTrackUid() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return persistentTrackUid_;
}

uint16_t TrackRuntime::sessionGroupId() const noexcept {
    return sessionGroupId_.load(std::memory_order_acquire);
}

IpcLifecycleState TrackRuntime::ipcState() const noexcept {
    return ipcState_.load(std::memory_order_acquire);
}

AudioLifecycleState TrackRuntime::audioState() const noexcept {
    return audioState_.load(std::memory_order_acquire);
}

bool TrackRuntime::hasPendingMetadata() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return (dirtyMetaGeneration_ > sentMetaGeneration_) ||
           (desiredRegGeneration_ > sentRegGeneration_);
}

bool TrackRuntime::hasPendingRegistration() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return desiredRegGeneration_ > sentRegGeneration_;
}

bool TrackRuntime::isRegistrationComplete() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return connectionEstablished_ && desiredRegGeneration_ > 0u &&
           sentRegGeneration_ >= desiredRegGeneration_ &&
           ackedRegGeneration_ >= desiredRegGeneration_;
}

uint64_t TrackRuntime::metadataGeneration() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return metadataGeneration_;
}

uint64_t TrackRuntime::desiredRegistrationGeneration() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return desiredRegGeneration_;
}

uint64_t TrackRuntime::sentRegistrationGeneration() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return sentRegGeneration_;
}

uint64_t TrackRuntime::ackedRegistrationGeneration() const {
    std::lock_guard<std::mutex> lock(metaMutex_);
    return ackedRegGeneration_;
}

bool TrackRuntime::consumeUidReassignedFlag() noexcept {
    return uidReassignedNotifyHost_.exchange(false, std::memory_order_acq_rel);
}

TrackUiSnapshot TrackRuntime::snapshot() const {
    if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared &&
        !workerActive_.load(std::memory_order_acquire)) {
        drainAudioForSnapshot();
    }

    const ClientConnectionState connState = client_->connectionState();
    const std::string sockPath = client_->resolvedSocketPath();
    const uint64_t droppedTx = client_->droppedTxPackets();

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    TrackUiSnapshot copy = cachedSnapshot_;
    copy.connectionState = connState;
    copy.resolvedSocketPath = sockPath;
    copy.droppedAudioSamples = ring_.droppedSamples();
    copy.txFeatureFrames = txFeatureFrames_.load(std::memory_order_relaxed);
    copy.droppedTxPackets = droppedTx;
    copy.uidReassignedCount = uidReassignedCount_.load(std::memory_order_relaxed);
    copy.serverPid = serverPid_.load(std::memory_order_relaxed);
    copy.masterConnectedTrackCount = masterTrackCount_.load(std::memory_order_relaxed);
    copy.sessionConflict = sessionConflict_.load(std::memory_order_relaxed);
    copy.isBypassed = isBypassed_.load(std::memory_order_relaxed);
    return copy;
}

void TrackRuntime::tapAudioFloat(const float* const* channelPtrs,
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

void TrackRuntime::tapAudioDouble(const double* const* channelPtrs,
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

bool TrackRuntime::isWorkerJoined() const noexcept {
    return workerJoined_.load(std::memory_order_acquire);
}

uint64_t TrackRuntime::selfStopAttemptCount() const noexcept {
    return selfStopAttempts_.load(std::memory_order_relaxed);
}

bool TrackRuntime::isOnWorkerThread() const noexcept {
    std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
    return workerId_ != std::thread::id{} && workerId_ == std::this_thread::get_id();
}

void TrackRuntime::startWorker() {
    std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
    if (workerRunning_) {
        return;
    }
    workerStop_.store(false, std::memory_order_release);
    workerRunning_ = true;
    workerActive_.store(true, std::memory_order_release);
    workerJoined_.store(false, std::memory_order_release);
    worker_ = std::thread(&TrackRuntime::workerLoop, this);
    workerId_ = worker_.get_id();
}

void TrackRuntime::stopWorker() noexcept {
    {
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        if (!workerRunning_) {
            return;
        }
        workerStop_.store(true, std::memory_order_release);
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
    std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
    workerId_ = std::thread::id{};
    workerRunning_ = false;
    workerActive_.store(false, std::memory_order_release);
    workerJoined_.store(true, std::memory_order_release);
}

bool TrackRuntime::hasPendingControlWorkLocked() const noexcept {
    if (!connectionEstablished_) {
        return false;
    }
    return (desiredRegGeneration_ > sentRegGeneration_) ||
           (dirtyMetaGeneration_ > sentMetaGeneration_);
}

std::size_t TrackRuntime::drainRingLocked(bool feedLoudness, bool feedTruePeak) const noexcept {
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

void TrackRuntime::drainAudioForSnapshot() const {
    if (audioState_.load(std::memory_order_acquire) != AudioLifecycleState::Prepared) {
        return;
    }
    AnalysisResult res{};
    LoudnessTelemetrySnapshot lufsSnap{};
    TruePeakTelemetrySnapshot tpSnap{};
    PlayheadSnapshot ph{};
    std::size_t localChannels = 2;
    bool drainedValid = false;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared &&
            !workerActive_.load(std::memory_order_acquire)) {
            localChannels = numChannels_;
            (void)drainRingLocked(true, true);
            analyzer_.computeResult(res);
            (void)ring_.tryReadLatestPlayhead(ph);
            const uint64_t dropped = ring_.droppedSamples();
            const uint64_t activeDropped = ring_.activeDroppedSamples();
            const bool fmtErr = audioFormatError_.load(std::memory_order_relaxed);
            lufsSnap = loudnessHost_.buildSnapshot(
                dropped, activeDropped, maxQueueOccupancyFrames_, fmtErr);
            tpSnap = truePeakHost_.buildSnapshot(
                dropped, activeDropped, maxQueueOccupancyFrames_, fmtErr);
            drainedValid = true;
        }
    }
    if (drainedValid) {
        updateSnapshotFromResult(res, lufsSnap, tpSnap, ph, localChannels);
    }
}

void TrackRuntime::workerLoop() {
    auto lastFeatureAt = std::chrono::steady_clock::now();
    auto lastHeartbeatAt = std::chrono::steady_clock::now();

    for (;;) {
        {
            std::unique_lock<std::mutex> lock(workerLifecycleMutex_);
            workerCv_.wait_for(lock, std::chrono::milliseconds(kWorkerTickMs), [this] {
                if (workerStop_.load(std::memory_order_acquire)) {
                    return true;
                }
                std::lock_guard<std::mutex> metaLock(metaMutex_);
                return hasPendingControlWorkLocked();
            });
            if (workerStop_.load(std::memory_order_acquire)) {
                break;
            }
        }

        // Phase 0.3.2 strict ordering: flush any pending Register BEFORE MetadataUpdate/FeatureFrame/Heartbeat.
        {
            std::lock_guard<std::mutex> txCtrlLock(txControlMutex_);
            while (!workerStop_.load(std::memory_order_acquire)) {
                bool needReg = false;
                bool needMeta = false;
                {
                    std::lock_guard<std::mutex> metaLock(metaMutex_);
                    if (connectionEstablished_ && client_->connectionState() == ClientConnectionState::Connected) {
                        needReg = (desiredRegGeneration_ > sentRegGeneration_);
                        needMeta = !needReg && (dirtyMetaGeneration_ > sentMetaGeneration_);
                    }
                }
                if (needReg) {
                    if (!sendRegistration()) {
                        break;
                    }
                    continue;
                }
                if (needMeta) {
                    if (!sendMetadataUpdate()) {
                        break;
                    }
                    continue;
                }
                break;
            }
        }

        if (audioState_.load(std::memory_order_acquire) != AudioLifecycleState::Prepared) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastHeartbeatAt >= kHeartbeatInterval) {
                bool canHeartbeat = false;
                {
                    std::lock_guard<std::mutex> metaLock(metaMutex_);
                    canHeartbeat = connectionEstablished_ &&
                                   client_->connectionState() == ClientConnectionState::Connected &&
                                   (desiredRegGeneration_ <= sentRegGeneration_) &&
                                   (dirtyMetaGeneration_ <= sentMetaGeneration_) &&
                                   inFlightRegGenerations_.empty();
                }
                if (canHeartbeat) {
                    lastHeartbeatAt = now;
                    std::lock_guard<std::mutex> txCtrlLock(txControlMutex_);
                    sendHeartbeat(steadyNowNs());
                }
            }
            continue;
        }

        std::size_t drainedTotal = 0;
        std::size_t localChannels = 2;
        double localSampleRate = 48000.0;
        AnalysisResult res{};
        LoudnessTelemetrySnapshot lufsSnap{};
        TruePeakTelemetrySnapshot tpSnap{};
        PlayheadSnapshot ph{};
        uint64_t droppedSamplesSnapshot = 0;
        bool audioPreparedNow = false;
        const auto now = std::chrono::steady_clock::now();
        const bool featureIntervalElapsed = (now - lastFeatureAt >= kFeatureInterval);

        {
            std::lock_guard<std::mutex> dspLock(dspMutex_);
            if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
                audioPreparedNow = true;
                localChannels = numChannels_;
                localSampleRate = sampleRate_;
                drainedTotal = drainRingLocked(true, true);
                if (drainedTotal > 0 || featureIntervalElapsed) {
                    analyzer_.computeResult(res);
                    (void)ring_.tryReadLatestPlayhead(ph);
                    droppedSamplesSnapshot = ring_.droppedSamples();
                    const uint64_t activeDropped = ring_.activeDroppedSamples();
                    const bool fmtErr = audioFormatError_.load(std::memory_order_relaxed);
                    lufsSnap = loudnessHost_.buildSnapshot(
                        droppedSamplesSnapshot, activeDropped, maxQueueOccupancyFrames_, fmtErr);
                    tpSnap = truePeakHost_.buildSnapshot(
                        droppedSamplesSnapshot, activeDropped, maxQueueOccupancyFrames_, fmtErr);
                }
            }
        }

        if (!audioPreparedNow) {
            continue;
        }

        if (drainedTotal > 0 || featureIntervalElapsed) {
            updateSnapshotFromResult(res, lufsSnap, tpSnap, ph, localChannels);
        }

        if (featureIntervalElapsed) {
            lastFeatureAt = now;
            std::lock_guard<std::mutex> txCtrlLock(txControlMutex_);
            if (sendFeatureFrame(res, ph, droppedSamplesSnapshot, localChannels, localSampleRate)) {
                lastHeartbeatAt = now;
            }
        } else if (drainedTotal == 0 && (now - lastHeartbeatAt >= kHeartbeatInterval)) {
            bool canHeartbeat = false;
            {
                std::lock_guard<std::mutex> metaLock(metaMutex_);
                canHeartbeat = connectionEstablished_ &&
                               client_->connectionState() == ClientConnectionState::Connected &&
                               (desiredRegGeneration_ <= sentRegGeneration_) &&
                               (dirtyMetaGeneration_ <= sentMetaGeneration_) &&
                               inFlightRegGenerations_.empty();
            }
            if (canHeartbeat) {
                lastHeartbeatAt = now;
                std::lock_guard<std::mutex> txCtrlLock(txControlMutex_);
                sendHeartbeat(steadyNowNs());
            }
        }
    }
}

bool TrackRuntime::sendRegistration() {
    if (client_->connectionState() != ClientConnectionState::Connected) {
        return false;
    }

    double localRate = 48000.0;
    std::size_t localChannels = 2;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        localRate = sampleRate_;
        localChannels = numChannels_;
    }

    protocol::TrackRegistrationPayloadV1 reg{};
    runtimeInstanceId_.copyTo(reg.runtimeInstanceId);
    reg.sampleRate = static_cast<uint32_t>(localRate + 0.5);
    reg.numChannels = static_cast<uint16_t>(localChannels);
    reg.hostPid = hostPid_;
    reg.sessionGroupId = sessionGroupId_.load(std::memory_order_acquire);
    reg.manualRole = manualRole_.load(std::memory_order_acquire);

    uint64_t snapGen = 0;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (!connectionEstablished_ || desiredRegGeneration_ == 0u) {
            return false;
        }
        persistentTrackUid_.copyTo(reg.persistentTrackUid);
        if (!trackName_.empty()) {
            std::strncpy(reg.trackName, trackName_.c_str(), sizeof(reg.trackName) - 1);
        }
        reg.colourArgb = colourArgb_;
        reg.flags = static_cast<uint16_t>(
            (hasHostName_ && !trackName_.empty() ? protocol::RegistrationFlags::kHasName : 0u) |
            (hasHostColour_ ? protocol::RegistrationFlags::kHasColour : 0u));
        snapGen = std::max(desiredRegGeneration_, metadataGeneration_);
        lastDispatchedRegGeneration_ = std::max(lastDispatchedRegGeneration_, snapGen);
        inFlightRegGenerations_.push_back(snapGen);
    }

    const bool accepted = client_->sendPacket(protocol::MessageType::Register, &reg, sizeof(reg));

    std::lock_guard<std::mutex> lock(metaMutex_);
    if (accepted) {
        sentRegGeneration_ = std::max(sentRegGeneration_, snapGen);
        sentMetaGeneration_ = std::max(sentMetaGeneration_, snapGen);
        return true;
    }

    for (auto it = inFlightRegGenerations_.rbegin(); it != inFlightRegGenerations_.rend(); ++it) {
        if (*it == snapGen) {
            inFlightRegGenerations_.erase(std::next(it).base());
            break;
        }
    }
    lastDispatchedRegGeneration_ = sentRegGeneration_;
    return false;
}

bool TrackRuntime::sendMetadataUpdate() {
    if (client_->connectionState() != ClientConnectionState::Connected) {
        return false;
    }

    protocol::TrackMetadataUpdatePayloadV1 upd{};
    runtimeInstanceId_.copyTo(upd.runtimeInstanceId);
    upd.manualRole = manualRole_.load(std::memory_order_acquire);

    uint64_t snapGen = 0;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (!connectionEstablished_ || (desiredRegGeneration_ > sentRegGeneration_)) {
            return false;
        }
        persistentTrackUid_.copyTo(upd.persistentTrackUid);
        if (!trackName_.empty()) {
            std::strncpy(upd.trackName, trackName_.c_str(), sizeof(upd.trackName) - 1);
        }
        upd.colourArgb = colourArgb_;
        upd.flags = static_cast<uint16_t>(
            (hasHostName_ && !trackName_.empty() ? protocol::RegistrationFlags::kHasName : 0u) |
            (hasHostColour_ ? protocol::RegistrationFlags::kHasColour : 0u));
        snapGen = metadataGeneration_;
    }

    const bool accepted =
        client_->sendPacket(protocol::MessageType::MetadataUpdate, &upd, sizeof(upd));
    if (accepted) {
        std::lock_guard<std::mutex> lock(metaMutex_);
        sentMetaGeneration_ = std::max(sentMetaGeneration_, snapGen);
    }
    return accepted;
}

bool TrackRuntime::sendFeatureFrame(const AnalysisResult& res,
                                    const PlayheadSnapshot& ph,
                                    uint64_t droppedSamplesSnapshot,
                                    std::size_t localChannels,
                                    double localSampleRate) {
    if (client_->connectionState() != ClientConnectionState::Connected) {
        return false;
    }

    // Ensure any pending Register / MetadataUpdate goes out before FeatureFrame
    for (;;) {
        bool needReg = false;
        bool needMeta = false;
        {
            std::lock_guard<std::mutex> lock(metaMutex_);
            if (!connectionEstablished_) {
                return false;
            }
            needReg = (desiredRegGeneration_ > sentRegGeneration_);
            needMeta = !needReg && (dirtyMetaGeneration_ > sentMetaGeneration_);
        }
        if (needReg) {
            if (!sendRegistration()) {
                return false;
            }
            continue;
        }
        if (needMeta) {
            if (!sendMetadataUpdate()) {
                return false;
            }
            continue;
        }
        break;
    }

    Uuid pUid;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (!connectionEstablished_ ||
            (desiredRegGeneration_ > sentRegGeneration_) ||
            (dirtyMetaGeneration_ > sentMetaGeneration_)) {
            return false;
        }
        pUid = persistentTrackUid_;
    }

    protocol::TrackFeaturePayloadV1 frame{};
    runtimeInstanceId_.copyTo(frame.runtimeInstanceId);
    pUid.copyTo(frame.persistentTrackUid);
    frame.steadyTimestampNs = steadyNowNs();
    frame.dawTimeSec = ph.dawTimeSec;
    frame.droppedAudioSamples = droppedSamplesSnapshot;
    frame.rmsDb[0] = res.rmsDb[0];
    frame.rmsDb[1] = (localChannels > 1) ? res.rmsDb[1] : res.rmsDb[0];
    frame.peakDb[0] = res.peakDb[0];
    frame.peakDb[1] = (localChannels > 1) ? res.peakDb[1] : res.peakDb[0];
    for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
        frame.bandEnergyDb[b] = res.bandEnergyDb[b];
    }
    frame.sampleRate = static_cast<uint32_t>(localSampleRate + 0.5);
    frame.numChannels = static_cast<uint16_t>(localChannels);
    frame.flags = static_cast<uint16_t>(
        (ph.isPlaying ? protocol::FeatureFlags::kIsPlaying : 0u) |
        (ph.dawTimeValid ? protocol::FeatureFlags::kDawTimeValid : 0u) |
        (isBypassed_.load(std::memory_order_relaxed) ? protocol::FeatureFlags::kIsBypassed : 0u) |
        (res.isSilent ? protocol::FeatureFlags::kIsSilent : 0u));

    if (client_->sendPacket(protocol::MessageType::FeatureFrame, &frame, sizeof(frame))) {
        txFeatureFrames_.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }
    return false;
}

void TrackRuntime::sendHeartbeat(uint64_t nowNs) {
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (!connectionEstablished_ ||
            (desiredRegGeneration_ > sentRegGeneration_) ||
            (dirtyMetaGeneration_ > sentMetaGeneration_) ||
            !inFlightRegGenerations_.empty()) {
            return;
        }
    }
    if (client_->connectionState() != ClientConnectionState::Connected) {
        return;
    }

    protocol::HeartbeatPayloadV1 hb{};
    runtimeInstanceId_.copyTo(hb.runtimeInstanceId);
    hb.steadyTimestampNs = nowNs;
    hb.flags = isBypassed_.load(std::memory_order_relaxed) ? protocol::FeatureFlags::kIsBypassed : 0u;
    (void)client_->sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb));
}

void TrackRuntime::handleServerPacket(const RawPacket& pkt) {
    if (pkt.header.messageType != static_cast<uint16_t>(protocol::MessageType::MasterControlAck) ||
        pkt.payload.size() != sizeof(protocol::MasterControlAckPayloadV1)) {
        return;
    }

    protocol::MasterControlAckPayloadV1 ack{};
    std::memcpy(&ack, pkt.payload.data(), sizeof(ack));

    const Uuid targetId = Uuid::fromBytes(ack.targetRuntimeInstanceId);
    if (targetId != runtimeInstanceId_) {
        return;
    }

    serverPid_.store(ack.serverPid, std::memory_order_relaxed);
    masterTrackCount_.store(ack.connectedTrackCount, std::memory_order_relaxed);
    sessionConflict_.store((ack.directiveFlags & protocol::DirectiveFlags::kSessionConflict) != 0u,
                           std::memory_order_relaxed);

    const Uuid ackUid = Uuid::fromBytes(ack.assignedPersistentUid);
    const bool isReassign =
        (ack.directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid) != 0u;

    bool appliedReassign = false;
    std::string effectiveName;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (!connectionEstablished_ ||
            ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Stopped ||
            ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Stopping) {
            return;
        }

        if (isReassign) {
            if (inFlightRegGenerations_.empty()) {
                return;
            }
            const uint64_t ackGen = inFlightRegGenerations_.front();
            inFlightRegGenerations_.pop_front();

            // Reject stale reassignment ACK if a newer local UID/registration supersedes it
            if (desiredRegGeneration_ > lastDispatchedRegGeneration_ ||
                ackGen < desiredRegGeneration_ ||
                ackUid.isNull()) {
                return;
            }

            persistentTrackUid_ = ackUid;
            ++metadataGeneration_;
            desiredRegGeneration_ = metadataGeneration_;
            lastDispatchedRegGeneration_ = metadataGeneration_;
            sentRegGeneration_ = metadataGeneration_;
            ackedRegGeneration_ = metadataGeneration_;
            if (dirtyMetaGeneration_ <= ackGen) {
                sentMetaGeneration_ = std::max(sentMetaGeneration_, metadataGeneration_);
            }
            inFlightRegGenerations_.clear();
            appliedReassign = true;
            effectiveName = (hasHostName_ && !trackName_.empty())
                                ? trackName_
                                : ("Track " + ackUid.toShortHex(8));
        } else {
            if (!inFlightRegGenerations_.empty()) {
                const uint64_t ackGen = inFlightRegGenerations_.front();
                inFlightRegGenerations_.pop_front();
                if (ackGen == desiredRegGeneration_ &&
                    desiredRegGeneration_ <= lastDispatchedRegGeneration_ &&
                    ackUid == persistentTrackUid_) {
                    ackedRegGeneration_ = std::max(ackedRegGeneration_, ackGen);
                }
            } else if (desiredRegGeneration_ > 0u &&
                       desiredRegGeneration_ <= sentRegGeneration_ &&
                       ackUid == persistentTrackUid_) {
                ackedRegGeneration_ = std::max(ackedRegGeneration_, desiredRegGeneration_);
            }
        }
    }

    if (appliedReassign) {
        uidReassignedCount_.fetch_add(1u, std::memory_order_relaxed);
        uidReassignedNotifyHost_.store(true, std::memory_order_release);

        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.persistentUidHex = ackUid.toShortHex(8);
        cachedSnapshot_.persistentUidFull = ackUid.toString();
        cachedSnapshot_.displayName = effectiveName;
    }
}

void TrackRuntime::updateSnapshotFromResult(const AnalysisResult& res,
                                            const LoudnessTelemetrySnapshot& loudnessSnap,
                                            const TruePeakTelemetrySnapshot& truePeakSnap,
                                            const PlayheadSnapshot& ph,
                                            std::size_t localChannels) const {
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.rmsDb = res.rmsDb;
    cachedSnapshot_.peakDb = res.peakDb;
    if (localChannels == 1) {
        cachedSnapshot_.rmsDb[1] = res.rmsDb[0];
        cachedSnapshot_.peakDb[1] = res.peakDb[0];
    }
    cachedSnapshot_.isSilent = res.isSilent;
    cachedSnapshot_.isPlaying = ph.isPlaying;
    cachedSnapshot_.loudness = loudnessSnap;
    cachedSnapshot_.truePeak = truePeakSnap;
}

} // namespace md
