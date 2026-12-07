#include "md/TrackRuntime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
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

} // namespace

TrackRuntime::TrackRuntime()
    : runtimeInstanceId_(Uuid::generateV4()),
      hostPid_(static_cast<uint32_t>(::getpid())),
      persistentTrackUid_(Uuid::generateV4()) {
    drainL_.assign(kDrainChunkFrames, 0.0f);
    drainR_.assign(kDrainChunkFrames, 0.0f);
    ring_.allocate(2, 32768);
    analyzer_.prepare(48000.0, 2, 2048);

    client_.setReconnectBackoffMs(500);
    client_.setCallbacks(
        [this](const RawPacket& pkt) { handleServerPacket(pkt); },
        [this](ClientConnectionState st) {
            if (st == ClientConnectionState::Connected) {
                sessionConflict_.store(false, std::memory_order_relaxed);
                {
                    std::lock_guard<std::mutex> lock(metaMutex_);
                    registrationPending_ = true;
                }
                sendRegistration();
            } else if (st == ClientConnectionState::Disconnected ||
                       st == ClientConnectionState::Reconnecting) {
                serverPid_.store(0, std::memory_order_relaxed);
                std::lock_guard<std::mutex> lock(metaMutex_);
                registrationPending_ = false;
            }
            {
                std::lock_guard<std::mutex> lock(snapshotMutex_);
                cachedSnapshot_.connectionState = st;
                cachedSnapshot_.resolvedSocketPath = client_.resolvedSocketPath();
            }
        });

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.runtimeIdHex = runtimeInstanceId_.toShortHex(8);
    cachedSnapshot_.persistentUidHex = persistentTrackUid_.toShortHex(8);
    cachedSnapshot_.persistentUidFull = persistentTrackUid_.toString();
    cachedSnapshot_.displayName = "Track " + cachedSnapshot_.persistentUidHex;
    cachedSnapshot_.hostPid = hostPid_;
}

TrackRuntime::~TrackRuntime() {
    release();
    stop();
}

void TrackRuntime::start(uint16_t sessionGroupId, const std::string& overrideSocketDir) {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    startLocked(sessionGroupId, overrideSocketDir);
}

void TrackRuntime::startLocked(uint16_t sessionGroupId, const std::string& overrideSocketDir) {
    stopLocked();

    ipcState_.store(IpcLifecycleState::Starting, std::memory_order_release);

    const uint16_t clampedGroup = std::clamp<uint16_t>(sessionGroupId, 1, 4);
    sessionGroupId_.store(clampedGroup, std::memory_order_release);

    std::string dirCopy;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        overrideSocketDir_ = overrideSocketDir;
        dirCopy = overrideSocketDir_;
    }

    client_.start(clampedGroup, dirCopy);
    startWorker();
    ipcState_.store(IpcLifecycleState::Running, std::memory_order_release);

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.sessionGroupId = clampedGroup;
    cachedSnapshot_.resolvedSocketPath = client_.resolvedSocketPath();
}

void TrackRuntime::stop() noexcept {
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

    if (client_.connectionState() == ClientConnectionState::Connected) {
        protocol::HeartbeatPayloadV1 disc{};
        runtimeInstanceId_.copyTo(disc.runtimeInstanceId);
        disc.steadyTimestampNs = steadyNowNs();
        if (client_.sendPacket(protocol::MessageType::Disconnect, &disc, sizeof(disc))) {
            (void)client_.waitUntilTxDrained(25);
        }
    }

    client_.stop();
    serverPid_.store(0, std::memory_order_relaxed);
    masterTrackCount_.store(0, std::memory_order_relaxed);
    sessionConflict_.store(false, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        registrationPending_ = false;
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

    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        sampleRate_ = safeRate;
        numChannels_ = safeCh;
        ring_.allocate(safeCh, minFrames);
        analyzer_.prepare(safeRate, safeCh, 2048);
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.sampleRate = static_cast<uint32_t>(safeRate + 0.5);
        cachedSnapshot_.numChannels = static_cast<uint16_t>(safeCh);
    }

    audioState_.store(AudioLifecycleState::Prepared, std::memory_order_release);
    audioGate_.fetch_or(kAudioEnabledBit, std::memory_order_release);

    if (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running) {
        if (client_.connectionState() == ClientConnectionState::Connected) {
            {
                std::lock_guard<std::mutex> lock(metaMutex_);
                registrationPending_ = true;
            }
            sendRegistration();
        }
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

    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        ring_.reset();
        analyzer_.reset();
    }

    audioState_.store(AudioLifecycleState::Released, std::memory_order_release);
}

void TrackRuntime::setSessionGroup(uint16_t sessionGroupId) {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    const uint16_t clamped = std::clamp<uint16_t>(sessionGroupId, 1, 4);
    if (clamped == sessionGroupId_.load(std::memory_order_acquire)) {
        return;
    }

    std::string dirCopy;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        dirCopy = overrideSocketDir_;
    }

    sessionGroupId_.store(clamped, std::memory_order_release);
    if (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running) {
        client_.stop();
        serverPid_.store(0, std::memory_order_relaxed);
        masterTrackCount_.store(0, std::memory_order_relaxed);
        sessionConflict_.store(false, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(metaMutex_);
            registrationPending_ = false;
        }
        client_.start(clamped, dirCopy);
    }

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.sessionGroupId = clamped;
    cachedSnapshot_.resolvedSocketPath = client_.resolvedSocketPath();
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
        metadataDirty_ = true;
        effectiveName = (hasHostName_ && !trackName_.empty())
                            ? trackName_
                            : ("Track " + persistentTrackUid_.toShortHex(8));
    }

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        cachedSnapshot_.displayName = effectiveName;
        cachedSnapshot_.colourArgb = hasColour ? colourArgb : 0xFF5A6578u;
    }

    if (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running &&
        client_.connectionState() == ClientConnectionState::Connected) {
        sendMetadataUpdate();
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
        metadataDirty_ = true;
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

    if (ipcState_.load(std::memory_order_acquire) == IpcLifecycleState::Running &&
        client_.connectionState() == ClientConnectionState::Connected) {
        {
            std::lock_guard<std::mutex> lock(metaMutex_);
            registrationPending_ = true;
        }
        sendRegistration();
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
    return metadataDirty_ || registrationPending_;
}

bool TrackRuntime::consumeUidReassignedFlag() noexcept {
    return uidReassignedNotifyHost_.exchange(false, std::memory_order_acq_rel);
}

TrackUiSnapshot TrackRuntime::snapshot() const {
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    TrackUiSnapshot copy = cachedSnapshot_;
    copy.connectionState = client_.connectionState();
    copy.resolvedSocketPath = client_.resolvedSocketPath();
    copy.droppedAudioSamples = ring_.droppedSamples();
    copy.txFeatureFrames = txFeatureFrames_.load(std::memory_order_relaxed);
    copy.droppedTxPackets = client_.droppedTxPackets();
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

    const uint64_t prev = audioGate_.fetch_add(1u, std::memory_order_acquire);
    AudioGateScope scope{audioGate_};
    if ((prev & kAudioEnabledBit) == 0u) {
        return;
    }

    (void)ring_.pushBlock(channelPtrs, numChannels, numSamples, playhead);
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

    const uint64_t prev = audioGate_.fetch_add(1u, std::memory_order_acquire);
    AudioGateScope scope{audioGate_};
    if ((prev & kAudioEnabledBit) == 0u) {
        return;
    }

    if (numSamples == 0) {
        (void)ring_.pushBlock(nullptr, 0, 0, playhead);
        return;
    }
    if (channelPtrs == nullptr || numChannels == 0) {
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

        (void)ring_.pushBlock(ptrs, safeCh, chunk, playhead);
        offset += chunk;
    }
}

void TrackRuntime::startWorker() {
    std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
    if (workerRunning_) {
        return;
    }
    workerStop_ = false;
    workerRunning_ = true;
    worker_ = std::thread(&TrackRuntime::workerLoop, this);
}

void TrackRuntime::stopWorker() noexcept {
    {
        std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
        if (!workerRunning_) {
            return;
        }
        workerStop_ = true;
    }
    workerCv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(workerLifecycleMutex_);
    workerRunning_ = false;
}

void TrackRuntime::workerLoop() {
    float* drainPtrs[2] = {drainL_.data(), drainR_.data()};
    auto lastFeatureAt = std::chrono::steady_clock::now();
    auto lastHeartbeatAt = std::chrono::steady_clock::now();

    for (;;) {
        {
            std::unique_lock<std::mutex> lock(workerLifecycleMutex_);
            workerCv_.wait_for(lock, std::chrono::milliseconds(kWorkerTickMs), [this] {
                return workerStop_;
            });
            if (workerStop_) {
                break;
            }
        }

        if (client_.connectionState() == ClientConnectionState::Connected) {
            bool needReg = false;
            bool needMeta = false;
            {
                std::lock_guard<std::mutex> lock(metaMutex_);
                needReg = registrationPending_;
                needMeta = metadataDirty_;
            }
            if (needReg) {
                sendRegistration();
            } else if (needMeta) {
                sendMetadataUpdate();
            }
        }

        if (audioState_.load(std::memory_order_acquire) != AudioLifecycleState::Prepared) {
            const auto now = std::chrono::steady_clock::now();
            if (client_.connectionState() == ClientConnectionState::Connected &&
                (now - lastHeartbeatAt >= kHeartbeatInterval)) {
                lastHeartbeatAt = now;
                sendHeartbeat(steadyNowNs());
            }
            continue;
        }

        std::size_t drainedTotal = 0;
        std::size_t localChannels = 2;
        double localSampleRate = 48000.0;
        {
            std::lock_guard<std::mutex> dspLock(dspMutex_);
            if (audioState_.load(std::memory_order_acquire) != AudioLifecycleState::Prepared) {
                continue;
            }
            localChannels = numChannels_;
            localSampleRate = sampleRate_;
            for (;;) {
                const std::size_t popped = ring_.popBlock(drainPtrs, localChannels, kDrainChunkFrames);
                if (popped == 0) {
                    break;
                }
                const float* roPtrs[2] = {drainL_.data(), drainR_.data()};
                analyzer_.pushSamples(roPtrs, localChannels, popped);
                drainedTotal += popped;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - lastFeatureAt >= kFeatureInterval) {
            lastFeatureAt = now;

            AnalysisResult res{};
            PlayheadSnapshot ph{};
            uint64_t droppedSamplesSnapshot = 0;
            bool audioPreparedNow = false;
            {
                std::lock_guard<std::mutex> dspLock(dspMutex_);
                if (audioState_.load(std::memory_order_acquire) == AudioLifecycleState::Prepared) {
                    audioPreparedNow = true;
                    localChannels = numChannels_;
                    localSampleRate = sampleRate_;
                    analyzer_.computeResult(res);
                    (void)ring_.tryReadLatestPlayhead(ph);
                    droppedSamplesSnapshot = ring_.droppedSamples();
                }
            }

            if (!audioPreparedNow) {
                continue;
            }

            updateSnapshotFromResult(res, ph);

            if (client_.connectionState() == ClientConnectionState::Connected) {
                bool regPending = false;
                bool metaDirty = false;
                Uuid pUid;
                {
                    std::lock_guard<std::mutex> lock(metaMutex_);
                    pUid = persistentTrackUid_;
                    regPending = registrationPending_;
                    metaDirty = metadataDirty_;
                }
                if (regPending) {
                    sendRegistration();
                } else if (metaDirty) {
                    sendMetadataUpdate();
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
                frame.flags = (ph.isPlaying ? protocol::FeatureFlags::kIsPlaying : 0u) |
                              (ph.dawTimeValid ? protocol::FeatureFlags::kDawTimeValid : 0u) |
                              (isBypassed_.load(std::memory_order_relaxed)
                                   ? protocol::FeatureFlags::kIsBypassed
                                   : 0u) |
                              (res.isSilent ? protocol::FeatureFlags::kIsSilent : 0u);

                if (client_.sendPacket(protocol::MessageType::FeatureFrame, &frame, sizeof(frame))) {
                    txFeatureFrames_.fetch_add(1u, std::memory_order_relaxed);
                    lastHeartbeatAt = now;
                }
            }
        } else if (drainedTotal == 0 &&
                   client_.connectionState() == ClientConnectionState::Connected &&
                   (now - lastHeartbeatAt >= kHeartbeatInterval)) {
            lastHeartbeatAt = now;
            sendHeartbeat(steadyNowNs());
        }
    }
}

void TrackRuntime::sendRegistration() {
    protocol::TrackRegistrationPayloadV1 reg{};
    runtimeInstanceId_.copyTo(reg.runtimeInstanceId);

    uint64_t snapGen = 0;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        persistentTrackUid_.copyTo(reg.persistentTrackUid);
        if (!trackName_.empty()) {
            std::strncpy(reg.trackName, trackName_.c_str(), sizeof(reg.trackName) - 1);
        }
        reg.colourArgb = colourArgb_;
        reg.flags = static_cast<uint16_t>(
            (hasHostName_ && !trackName_.empty() ? protocol::RegistrationFlags::kHasName : 0u) |
            (hasHostColour_ ? protocol::RegistrationFlags::kHasColour : 0u));
        snapGen = metadataGeneration_;
    }

    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        reg.sampleRate = static_cast<uint32_t>(sampleRate_ + 0.5);
        reg.numChannels = static_cast<uint16_t>(numChannels_);
    }
    reg.hostPid = hostPid_;
    reg.sessionGroupId = sessionGroupId_.load(std::memory_order_acquire);
    reg.manualRole = manualRole_.load(std::memory_order_acquire);

    const bool accepted = client_.sendPacket(protocol::MessageType::Register, &reg, sizeof(reg));
    std::lock_guard<std::mutex> lock(metaMutex_);
    if (accepted) {
        registrationPending_ = false;
        if (metadataGeneration_ == snapGen) {
            metadataDirty_ = false;
        }
    } else {
        registrationPending_ = true;
    }
}

void TrackRuntime::sendMetadataUpdate() {
    protocol::TrackMetadataUpdatePayloadV1 upd{};
    runtimeInstanceId_.copyTo(upd.runtimeInstanceId);

    uint64_t snapGen = 0;
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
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
    upd.manualRole = manualRole_.load(std::memory_order_acquire);

    const bool accepted =
        client_.sendPacket(protocol::MessageType::MetadataUpdate, &upd, sizeof(upd));
    if (accepted) {
        std::lock_guard<std::mutex> lock(metaMutex_);
        if (metadataGeneration_ == snapGen) {
            metadataDirty_ = false;
        }
    }
}

void TrackRuntime::sendHeartbeat(uint64_t nowNs) {
    protocol::HeartbeatPayloadV1 hb{};
    runtimeInstanceId_.copyTo(hb.runtimeInstanceId);
    hb.steadyTimestampNs = nowNs;
    hb.flags = isBypassed_.load(std::memory_order_relaxed) ? protocol::FeatureFlags::kIsBypassed : 0u;
    (void)client_.sendPacket(protocol::MessageType::Heartbeat, &hb, sizeof(hb));
}

void TrackRuntime::handleServerPacket(const RawPacket& pkt) {
    if (pkt.header.messageType != static_cast<uint16_t>(protocol::MessageType::MasterControlAck) ||
        pkt.payload.size() != sizeof(protocol::MasterControlAckPayloadV1)) {
        return;
    }

    protocol::MasterControlAckPayloadV1 ack{};
    std::memcpy(&ack, pkt.payload.data(), sizeof(ack));

    serverPid_.store(ack.serverPid, std::memory_order_relaxed);
    masterTrackCount_.store(ack.connectedTrackCount, std::memory_order_relaxed);
    sessionConflict_.store((ack.directiveFlags & protocol::DirectiveFlags::kSessionConflict) != 0u,
                           std::memory_order_relaxed);

    if ((ack.directiveFlags & protocol::DirectiveFlags::kReassignPersistentUid) != 0u) {
        const Uuid newUid = Uuid::fromBytes(ack.assignedPersistentUid);
        if (!newUid.isNull()) {
            std::string effectiveName;
            {
                std::lock_guard<std::mutex> lock(metaMutex_);
                persistentTrackUid_ = newUid;
                ++metadataGeneration_;
                metadataDirty_ = false;
                effectiveName = (hasHostName_ && !trackName_.empty())
                                    ? trackName_
                                    : ("Track " + newUid.toShortHex(8));
            }
            uidReassignedCount_.fetch_add(1u, std::memory_order_relaxed);
            uidReassignedNotifyHost_.store(true, std::memory_order_release);

            std::lock_guard<std::mutex> lock(snapshotMutex_);
            cachedSnapshot_.persistentUidHex = newUid.toShortHex(8);
            cachedSnapshot_.persistentUidFull = newUid.toString();
            cachedSnapshot_.displayName = effectiveName;
        }
    }
}

void TrackRuntime::updateSnapshotFromResult(const AnalysisResult& res, const PlayheadSnapshot& ph) {
    std::size_t localChannels = 2;
    {
        std::lock_guard<std::mutex> dspLock(dspMutex_);
        localChannels = numChannels_;
    }
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    cachedSnapshot_.rmsDb = res.rmsDb;
    cachedSnapshot_.peakDb = res.peakDb;
    if (localChannels == 1) {
        cachedSnapshot_.rmsDb[1] = res.rmsDb[0];
        cachedSnapshot_.peakDb[1] = res.peakDb[0];
    }
    cachedSnapshot_.isSilent = res.isSilent;
    cachedSnapshot_.isPlaying = ph.isPlaying;
}

} // namespace md
