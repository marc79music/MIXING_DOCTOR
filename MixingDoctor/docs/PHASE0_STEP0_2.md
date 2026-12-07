# MIXING DOCTOR — Phase 0 Step 0.2 Architecture & Validation Notes

## Implemented Components in Step 0.2
- `ITelemetryTransport.hpp`: Transport abstraction (`ITelemetryServerTransport`, `ITelemetryClientTransport`) decoupling `SessionRegistry` and future AUv2/AUv3 plugins from OS socket mechanics.
- `UdsTransport.hpp / .cpp`:
  - `AF_UNIX` `SOCK_STREAM` server (`UdsServer`) and auto-reconnecting client (`UdsClient`).
  - Ordered socket directory resolution (`resolveAndPrepareSocketPaths`): probes `/tmp/md_<uid>`, `~/Library/Caches/md`, and `_CS_DARWIN_USER_TEMP_DIR/md` (macOS), rejecting symlinks (`lstat`), enforcing `0700` directory / `0600` socket permissions, and verifying `sun_path` fits macOS's 104-byte limit.
  - Exclusive non-blocking `flock()` lock file (`g1.lock`) for stale crash socket cleanup and duplicate-Master `GroupConflict` arbitration.
  - Peer UID verification (`getpeereid` on macOS, `SO_PEERCRED` on Linux) and `SIGPIPE` suppression (`SO_NOSIGPIPE` / `MSG_NOSIGNAL`).
  - Bounded `poll()` timeouts (`25 ms`) and cooperative `stop()` + `join()` shutdown.
- `SessionRegistry.hpp / .cpp`:
  - 3-tier track identity (`runtimeInstanceId`, `persistentTrackUid`, host metadata with `"Track <shortHex>"` fallback).
  - Live duplicate `persistentTrackUid` detection and deterministic `ReassignPersistentUid` directive.
  - Reload preservation when prior owner disconnects cleanly before re-registration.
  - Heartbeat tracking and stale entry pruning (`2.5 s` default TTL).
- `tests/sim_track_client.cpp` + `tests/test_ipc_multiprocess.cpp`:
  - Real multi-process `AF_UNIX` stress tests using separate OS child processes (`fork()` + `execv()`), covering duplicate UIDs across OS processes, `SIGKILL` crash pruning, Master restart reconnection, and 64 simultaneous Track processes streaming 15 Hz DSP frames.

## macOS Apple Silicon Verification Required (Next Gate)
Because Step 0.2 was verified on Linux `x86_64` (`g++ 12.2.0`), the following macOS-specific checks remain to be executed on an Apple Silicon Mac before/alongside Step 0.3:
1. Build and run CMake + CTest natively on `arm64` macOS (`clang++` / AppleClang).
2. Verify `resolveAndPrepareSocketPaths()` behavior inside Apple's `AUHostingServiceXPC_arrow` (Logic Pro 11) to confirm which directory candidate is permitted across XPC service boundaries.
3. Verify `getpeereid()` and `SO_NOSIGPIPE` under macOS kernel semantics.
