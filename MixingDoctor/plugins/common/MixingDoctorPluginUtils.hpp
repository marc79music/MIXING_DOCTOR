#pragma once

#include "md/SpscAudioRingBuffer.hpp"
#include "md/Uuid.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>

namespace md::plugin {

inline uint64_t steadyNowNs() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

/**
 * Extracts playhead timing cleanly without heap allocations.
 */
inline PlayheadSnapshot capturePlayhead(juce::AudioPlayHead* playHead) noexcept {
    PlayheadSnapshot snap{};
    snap.steadyTimestampNs = steadyNowNs();
    if (playHead == nullptr) {
        return snap;
    }

    if (const auto pos = playHead->getPosition()) {
        snap.isPlaying = pos->getIsPlaying();
        if (const auto sec = pos->getTimeInSeconds()) {
            snap.dawTimeSec = *sec;
            snap.dawTimeValid = true;
        }
        if (const auto bpm = pos->getBpm()) {
            snap.bpm = *bpm;
        }
    }
    return snap;
}

/**
 * Thread-safe timer bridge isolating juce::Timer lifetime from AudioProcessor
 * destruction. Owner clears `handle->owner = nullptr` under `handle->mutex`
 * before member teardown, ensuring neither timer callbacks nor callAsync
 * lambdas can access a destroyed processor even if destructors or state loads
 * occur off the message thread.
 */
template <typename OwnerT>
struct ProcessorHandle {
    std::mutex mutex;
    OwnerT* owner = nullptr;
};

template <typename OwnerT>
class SafeProcessorTimer final : private juce::Timer {
public:
    explicit SafeProcessorTimer(std::shared_ptr<ProcessorHandle<OwnerT>> handle)
        : handle_(std::move(handle)) {}

    ~SafeProcessorTimer() override { stopTimer(); }

    void startOnMessageThreadOrAsync(
        int intervalMs,
        const std::shared_ptr<SafeProcessorTimer<OwnerT>>& selfKeepAlive) {
        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
            mm != nullptr && mm->isThisTheMessageThread()) {
            startTimer(intervalMs);
        } else if (mm != nullptr && selfKeepAlive != nullptr) {
            auto selfHandle = handle_;
            juce::MessageManager::callAsync([selfHandle, selfKeepAlive, intervalMs] {
                std::lock_guard<std::mutex> lock(selfHandle->mutex);
                if (selfHandle->owner != nullptr) {
                    selfKeepAlive->startTimer(intervalMs);
                }
            });
        }
    }

    void stopSafely(const std::shared_ptr<SafeProcessorTimer<OwnerT>>& selfKeepAlive) {
        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
            mm != nullptr && mm->isThisTheMessageThread()) {
            stopTimer();
        } else if (mm != nullptr && selfKeepAlive != nullptr) {
            juce::MessageManager::callAsync([selfKeepAlive] { selfKeepAlive->stopTimer(); });
        }
    }

private:
    void timerCallback() override {
        std::lock_guard<std::mutex> lock(handle_->mutex);
        if (handle_->owner == nullptr) {
            stopTimer();
            return;
        }
        handle_->owner->onTimerTick();
    }

    std::shared_ptr<ProcessorHandle<OwnerT>> handle_;
};

inline void saveTrackStateXml(juce::MemoryBlock& destData,
                              uint16_t sessionGroupId,
                              const Uuid& persistentUid) {
    juce::ValueTree state("MixingDoctorTrackState");
    state.setProperty("version", 1, nullptr);
    state.setProperty("sessionGroup", static_cast<int>(std::clamp<uint16_t>(sessionGroupId, 1, 4)), nullptr);
    state.setProperty("persistentTrackUid", juce::String(persistentUid.toString()), nullptr);

    if (auto xml = state.createXml()) {
        juce::AudioProcessor::copyXmlToBinary(*xml, destData);
    }
}

inline void loadTrackStateXml(const void* data,
                              int sizeInBytes,
                              uint16_t& sessionGroupOut,
                              Uuid& persistentUidOut,
                              bool& hasUidOut) {
    sessionGroupOut = 1;
    persistentUidOut = Uuid{};
    hasUidOut = false;

    if (data == nullptr || sizeInBytes <= 0) {
        return;
    }

    std::unique_ptr<juce::XmlElement> xml(
        juce::AudioProcessor::getXmlFromBinary(data, sizeInBytes));
    if (xml == nullptr || !xml->hasTagName("MixingDoctorTrackState")) {
        return;
    }

    const int ver = xml->getIntAttribute("version", 1);
    if (ver != 1) {
        return;
    }

    const int grp = xml->getIntAttribute("sessionGroup", 1);
    sessionGroupOut = (grp >= 1 && grp <= 4) ? static_cast<uint16_t>(grp) : uint16_t{1};

    const juce::String uidStr = xml->getStringAttribute("persistentTrackUid");
    if (uidStr.isNotEmpty()) {
        if (const auto parsed = Uuid::fromString(uidStr.toStdString())) {
            if (!parsed->isNull()) {
                persistentUidOut = *parsed;
                hasUidOut = true;
            }
        }
    }
}

inline void saveMasterStateXml(juce::MemoryBlock& destData, uint16_t sessionGroupId) {
    juce::ValueTree state("MixingDoctorMasterState");
    state.setProperty("version", 1, nullptr);
    state.setProperty("sessionGroup", static_cast<int>(std::clamp<uint16_t>(sessionGroupId, 1, 4)), nullptr);

    if (auto xml = state.createXml()) {
        juce::AudioProcessor::copyXmlToBinary(*xml, destData);
    }
}

inline void loadMasterStateXml(const void* data,
                               int sizeInBytes,
                               uint16_t& sessionGroupOut) {
    sessionGroupOut = 1;

    if (data == nullptr || sizeInBytes <= 0) {
        return;
    }

    std::unique_ptr<juce::XmlElement> xml(
        juce::AudioProcessor::getXmlFromBinary(data, sizeInBytes));
    if (xml == nullptr || !xml->hasTagName("MixingDoctorMasterState")) {
        return;
    }

    const int ver = xml->getIntAttribute("version", 1);
    if (ver != 1) {
        return;
    }

    const int grp = xml->getIntAttribute("sessionGroup", 1);
    sessionGroupOut = (grp >= 1 && grp <= 4) ? static_cast<uint16_t>(grp) : uint16_t{1};
}

} // namespace md::plugin
