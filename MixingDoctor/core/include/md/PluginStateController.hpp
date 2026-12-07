#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <utility>

namespace md {

/**
 * Pure C++20 thread-safe state & lifecycle coordinator shared by
 * TrackPluginProcessor and MasterPluginProcessor (and directly unit-tested
 * without JUCE headers).
 *
 * Guarantees:
 *  - Fixed lock hierarchy: lifecycleActionMutex_ -> stateMutex_.
 *  - stateMutex_ is NEVER held across startFn(), setGroupFn(), or stopFn().
 *  - Default startup (Group 1) never occurs in constructors; it is deferred until
 *    setStateInformation(), non-default parameter change, or the 200 ms grace period.
 *  - Async host parameter sync is generation-tagged so stale callAsync lambdas
 *    from superseded setStateInformation() calls are ignored safely.
 *  - Concurrent state updates arriving while startFn/setGroupFn is executing are
 *    reconciled immediately after the lifecycle call finishes.
 */
class PluginStateController {
public:
    struct PendingSync {
        uint16_t group = 1;
        uint64_t generation = 0;
    };

    explicit PluginStateController(
        std::chrono::milliseconds gracePeriod = std::chrono::milliseconds(200),
        std::chrono::steady_clock::time_point constructedAt = std::chrono::steady_clock::now())
        : gracePeriod_(gracePeriod),
          constructedAt_(constructedAt) {}

    [[nodiscard]] static constexpr bool isValidSessionGroup(uint16_t group) noexcept {
        return group >= 1u && group <= 4u;
    }

    /**
     * Records a host state load (callable from any thread, non-blocking wrt runtime lifecycle).
     * Returns the new monotonic state generation for callAsync staleness checks.
     */
    [[nodiscard]] uint64_t onSetStateInformation(uint16_t loadedGroup) {
        const uint16_t safeGroup = isValidSessionGroup(loadedGroup) ? loadedGroup : uint16_t{1};
        std::lock_guard<std::mutex> lock(stateMutex_);
        ++stateGeneration_;
        pendingGroup_ = safeGroup;
        hasPendingParamSync_ = true;
        stateRestored_ = true;
        return stateGeneration_;
    }

    /**
     * Begins message-thread parameter sync without clearing pending state until
     * finishParamSync() is invoked after updating AudioParameterInt.
     * If expectedGeneration is provided and does not match the current stateGeneration_,
     * returns std::nullopt so stale callAsync callbacks never overwrite newer state.
     */
    [[nodiscard]] std::optional<PendingSync> beginParamSync(
        std::optional<uint64_t> expectedGeneration = std::nullopt) const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (shuttingDown_ || !hasPendingParamSync_) {
            return std::nullopt;
        }
        if (expectedGeneration.has_value() && *expectedGeneration != stateGeneration_) {
            return std::nullopt;
        }
        return PendingSync{pendingGroup_, stateGeneration_};
    }

    /**
     * Completes parameter sync only if no newer setStateInformation() superseded `generation`.
     */
    void finishParamSync(uint64_t generation) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (stateGeneration_ == generation) {
            hasPendingParamSync_ = false;
        }
    }

    /**
     * Convenience atomic take for callers/tests updating parameters synchronously.
     */
    [[nodiscard]] std::optional<uint16_t> takePendingParamSync(
        std::optional<uint64_t> expectedGeneration = std::nullopt) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (shuttingDown_ || !hasPendingParamSync_) {
            return std::nullopt;
        }
        if (expectedGeneration.has_value() && *expectedGeneration != stateGeneration_) {
            return std::nullopt;
        }
        hasPendingParamSync_ = false;
        return pendingGroup_;
    }

    /**
     * Returns the authoritative group for getStateInformation().
     * Never acquires lifecycleActionMutex_.
     */
    [[nodiscard]] uint16_t getStateGroup(uint16_t paramGroup) const {
        const uint16_t safeParam = isValidSessionGroup(paramGroup) ? paramGroup : uint16_t{1};
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (hasPendingParamSync_) {
            return pendingGroup_;
        }
        return safeParam;
    }

    /**
     * Reconciles runtime start/group-change from setStateInformation() without reading
     * AudioParameterInt from non-message threads and without holding stateMutex_ during
     * startFn/setGroupFn.
     */
    template <typename StartFn, typename SetGroupFn>
    void reconcileFromStateLoad(StartFn&& startFn, SetGroupFn&& setGroupFn) {
        std::lock_guard<std::mutex> actionLock(lifecycleActionMutex_);
        for (;;) {
            enum class Action { None, Start, SetGroup };
            Action action = Action::None;
            uint16_t targetGroup = 1;

            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (shuttingDown_ || !stateRestored_) {
                    break;
                }
                if (!runtimeStarted_) {
                    targetGroup = pendingGroup_;
                    appliedGroup_ = targetGroup;
                    runtimeStarted_ = true;
                    action = Action::Start;
                } else if (appliedGroup_ != pendingGroup_) {
                    targetGroup = pendingGroup_;
                    appliedGroup_ = targetGroup;
                    action = Action::SetGroup;
                }
            }

            if (action == Action::None) {
                break;
            }
            if (action == Action::Start) {
                startFn(targetGroup);
            } else {
                setGroupFn(targetGroup);
            }
        }
    }

    /**
     * Reconciles runtime lifecycle on timer tick / parameter observation using the
     * lock-release + post-call re-check pattern. stateMutex_ is NEVER held across
     * startFn or setGroupFn.
     */
    template <typename StartFn, typename SetGroupFn>
    void reconcileOnTimer(
        uint16_t paramGroup,
        StartFn&& startFn,
        SetGroupFn&& setGroupFn,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) {
        const uint16_t safeParam = isValidSessionGroup(paramGroup) ? paramGroup : uint16_t{1};
        std::lock_guard<std::mutex> actionLock(lifecycleActionMutex_);

        for (;;) {
            enum class Action { None, Start, SetGroup };
            Action action = Action::None;
            uint16_t targetGroup = 1;

            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (shuttingDown_) {
                    break;
                }
                if (!runtimeStarted_) {
                    const bool graceElapsed = (now - constructedAt_) >= gracePeriod_;
                    if (stateRestored_ || safeParam != 1u || graceElapsed) {
                        targetGroup = (stateRestored_ || hasPendingParamSync_) ? pendingGroup_ : safeParam;
                        appliedGroup_ = targetGroup;
                        runtimeStarted_ = true;
                        action = Action::Start;
                    }
                } else if (hasPendingParamSync_) {
                    if (appliedGroup_ != pendingGroup_) {
                        targetGroup = pendingGroup_;
                        appliedGroup_ = targetGroup;
                        action = Action::SetGroup;
                    }
                } else if (safeParam != appliedGroup_) {
                    targetGroup = safeParam;
                    appliedGroup_ = targetGroup;
                    action = Action::SetGroup;
                }
            }

            if (action == Action::None) {
                break;
            }
            if (action == Action::Start) {
                startFn(targetGroup);
            } else {
                setGroupFn(targetGroup);
            }
        }
    }

    /**
     * Marks controller shutting down (preventing any future start/setGroup or param sync)
     * and invokes stopFn() under lifecycleActionMutex_ without holding stateMutex_.
     */
    template <typename StopFn>
    void beginShutdown(StopFn&& stopFn) {
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            shuttingDown_ = true;
            hasPendingParamSync_ = false;
            runtimeStarted_ = false;
        }
        std::lock_guard<std::mutex> actionLock(lifecycleActionMutex_);
        stopFn();
    }

    [[nodiscard]] bool isRuntimeStarted() const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        return runtimeStarted_;
    }

    [[nodiscard]] bool isShuttingDown() const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        return shuttingDown_;
    }

    [[nodiscard]] uint16_t appliedGroup() const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        return appliedGroup_;
    }

    [[nodiscard]] uint16_t pendingGroup() const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        return pendingGroup_;
    }

    [[nodiscard]] bool hasPendingParamSync() const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        return hasPendingParamSync_;
    }

    [[nodiscard]] uint64_t stateGeneration() const {
        std::lock_guard<std::mutex> lock(stateMutex_);
        return stateGeneration_;
    }

private:
    const std::chrono::milliseconds gracePeriod_;
    const std::chrono::steady_clock::time_point constructedAt_;

    mutable std::mutex lifecycleActionMutex_;
    mutable std::mutex stateMutex_;

    uint16_t appliedGroup_ = 1;
    uint16_t pendingGroup_ = 1;
    bool hasPendingParamSync_ = false;
    bool stateRestored_ = false;
    bool runtimeStarted_ = false;
    bool shuttingDown_ = false;
    uint64_t stateGeneration_ = 0;
};

} // namespace md
