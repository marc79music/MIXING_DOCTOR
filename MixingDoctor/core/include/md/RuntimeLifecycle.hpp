#pragma once

#include <cstdint>

namespace md {

/**
 * Explicit IPC/worker lifecycle states shared by TrackRuntime and MasterRuntime.
 * Transitions are serialized under each runtime's non-realtime lifecycleMutex_.
 */
enum class IpcLifecycleState : uint8_t {
    Stopped = 0,
    Starting,
    Running,
    Stopping
};

/**
 * Explicit audio-tap lifecycle states shared by TrackRuntime and MasterRuntime.
 * Independent from IpcLifecycleState so prepare/release and start/stop are
 * safely composable in any host call order.
 */
enum class AudioLifecycleState : uint8_t {
    Released = 0,
    Preparing,
    Prepared,
    Releasing
};

} // namespace md
