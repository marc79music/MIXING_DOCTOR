# MIXING DOCTOR — Phase 0 Step 0.3.2 Engineering & Stabilization Notes

## 1. Scope & Baseline
- **Authoritative Baseline:** Phase 0 Step 0.3.1 (`MixingDoctor-Phase0-Step0.3.1-FINAL.zip`)
- **Objective:** Corrective stabilization resolving registration state-machine races, IPC TX/callback concurrency and deadlock hazards, strict `SessionRegistry` and Group `1..4` pre-mutation validation, JUCE `AudioProcessor` lock-release+reconcile state synchronization, accurate lock-free real-time terminology, and deterministic concurrency/lifecycle tests.
- **Strict Non-Regression & Boundary:**
  - Zero Phase 0.4 or Phase 1 features introduced (no project pairing protocol v2, no LUFS, no True Peak, no AI diagnostics).
  - Protocol v1 wire binary layout (`core/include/md/Protocol.hpp`), AUv2 identifiers (`aufx/Mdtr/MxDr` `com.mixingdoctor.track`, `aufx/Mdms/MxDr` `com.mixingdoctor.master`), `AF_UNIX` transport (`UdsTransport`), Session Groups `1..4`, C++20 / CMake / JUCE `9.0.6`, and bit-transparent `float`/`double` zero-latency pass-through remain unchanged.

---

## 2. Defects Fixed in Phase 0.3.2

### Work Package A — `TrackRuntime` Registration Race & Strict Outbound Ordering
- **Defects in Phase 0.3.1:**
  - Boolean flags `registrationPending_` and `metadataDirty_` could race across concurrent `setPersistentTrackUid()`, `setTrackMetadata()`, `onStateChange()`, and `workerLoop()`, allowing `MetadataUpdate`, `FeatureFrame`, or `Heartbeat` packets to be dispatched ahead of an unacknowledged/current `Register` or allowing direct `sendPacket()` calls from non-worker threads to reorder with `workerLoop()`.
  - `handleServerPacket()` did not reject stale-generation `MasterControlAck` reassignments or mismatched `targetRuntimeInstanceId` payloads.
- **Corrections (`core/include/md/TrackRuntime.hpp`, `core/src/TrackRuntime.cpp`):**
  - Replaced boolean flags with monotonic generation tracking under `metaMutex_`: `metadataGeneration_` (initialized to `1`), `desiredRegGeneration_`, `lastDispatchedRegGeneration_`, `sentRegGeneration_`, `ackedRegGeneration_`, `dirtyMetaGeneration_`, `sentMetaGeneration_`, `connectionEstablished_`, and `inFlightRegGenerations_`.
  - `setPersistentTrackUid()`, `setTrackMetadata()`, and `onStateChange()` only update state under `metaMutex_` and NEVER acquire `txControlMutex_` or call `sendPacket()`.
  - `workerLoop()` is the sole outbound packet dispatcher, serializing sends under `txControlMutex_` in strict protocol order: `Register` -> `MetadataUpdate` -> `FeatureFrame` / `Heartbeat`.
  - `handleServerPacket()` verifies `targetRuntimeInstanceId == runtimeInstanceId_` and ignores `MasterControlAck` frames belonging to stale registration generations.
  - Added an injectable `ITelemetryClientTransport` constructor overload for deterministic CV-barrier testing (`UdsClient` remains the default transport).

### Work Package B — `UdsTransport` Concurrency, `wakePipe_`, Deadlock Prevention & Strict Group Bounds
- **Defects in Phase 0.3.1:**
  - `UdsClient::sendPacket()` had a TOCTOU window between connection state checks and `txMutex_` locking, and lacked a `payloadBytes > 0 && payload == nullptr` guard.
  - `UdsClient::runLoop()` and `UdsClient::start()` could invoke `setState(...)` (`onStateChange_`) while holding `txMutex_`, creating an immediate self-deadlock / ABBA lock inversion when `TrackRuntime` callbacks or `TrackRuntime::snapshot()` queried `client_->resolvedSocketPath()` under `snapshotMutex_`.
  - Out-of-range `sessionGroupId` values (`< 1` or `> 4`) were silently clamped via `std::clamp` instead of failing explicitly.
  - `UdsClient::runLoop()` waited up to `25 ms` on `poll()` before noticing newly enqueued TX packets, and `stop()`/`stopWorker()` lacked worker self-join guards.
- **Corrections (`core/include/md/ITelemetryTransport.hpp`, `core/include/md/UdsTransport.hpp`, `core/src/UdsTransport.cpp`, `TrackRuntime.cpp`, `MasterRuntime.cpp`):**
  - Re-checks `stopRequested_` and `state_ == ClientConnectionState::Connected` inside `txMutex_` in `UdsClient::sendPacket()`, and rejects null payloads when `payloadBytes > 0`.
  - Releases `txMutex_` cleanly BEFORE invoking `setState()` in `UdsClient::start()` and `UdsClient::runLoop()`, and reads `client_` accessors (`connectionState()`, `resolvedSocketPath()`, `droppedTxPackets()`) BEFORE locking `snapshotMutex_` in `TrackRuntime::snapshot()`.
  - Added non-blocking `FD_CLOEXEC` `wakePipe_[2]` (`openWakePipe()`, `closeWakePipe()`, `signalWakePipe()`, `drainWakePipe()`) so `sendPacket()` and `stop()` wake `poll()` immediately.
  - Added `worker_.get_id() != std::this_thread::get_id()` self-join guards in `UdsServer::stop()`, `UdsClient::stop()`, `TrackRuntime::stopWorker()`, and `MasterRuntime::stopWorker()`.
  - Removed silent `std::clamp` on `sessionGroupId`: `resolveAndPrepareSocketPaths()`, `UdsServer::start()`, `UdsClient::start()`, `TrackRuntime::start()`/`setSessionGroup()`, and `MasterRuntime::startLocked()`/`setSessionGroup()` strictly reject groups `< 1` or `> 4` (returning `TransportBindStatus::SocketError` / ignoring invalid runtime group transitions cleanly).

### Work Package C — `SessionRegistry` Strict Validation & Control-Char Sanitization
- **Defects in Phase 0.3.1:**
  - `Register` did not reject null `persistentTrackUid`, `sessionGroupId` > 4 was not strictly enforced across all entry points, `FeatureFrame` accepted implausible sample rates, unsupported channel counts, unknown flag bits, or out-of-range dB values, client-originated `MasterControlAck` packets were not explicitly rejected, and `sanitizeTrackName()` passed C0/DEL control bytes.
- **Corrections (`core/include/md/SessionRegistry.hpp`, `core/src/SessionRegistry.cpp`):**
  - `handleRegister()` rejects null `persistentTrackUid`.
  - All registry message handlers reject `sessionGroupId < 1 || sessionGroupId > 4` without clamping, enforce `sampleRate` in `[8000, 384000]` Hz, `numChannels` in `{1, 2}`, valid flag bitmasks across `Register` / `MetadataUpdate` / `FeatureFrame` / `Heartbeat`, and finite dB values in `[-200.0f, 120.0f]` for `rmsDb`, `peakDb`, and `bandEnergyDb` on `FeatureFrame`.
  - Client-sent `MessageType::MasterControlAck` packets are strictly rejected.
  - `sanitizeTrackName()` strips ASCII C0 (`< 0x20`) and DEL (`0x7F`) control characters while preserving printable UTF-8 characters.

### Work Package D — JUCE Plugin State Synchronization & Lifecycle Hardening
- **Defects in Phase 0.3.1:**
  - `TrackPluginProcessor` and `MasterPluginProcessor` previously held `stateMutex_` across synchronous `runtime_.start()` / `runtime_.setSessionGroup()` calls, risking contention/blocking between audio host state calls and message-thread timer ticks.
  - Queued `MessageManager::callAsync` parameter sync lambdas had no generation check against newer `setStateInformation()` updates.
- **Corrections (`core/include/md/PluginStateController.hpp`, `plugins/track/TrackPluginProcessor.{hpp,cpp}`, `plugins/master/MasterPluginProcessor.{hpp,cpp}`):**
  - Added header-only C++20 `md::PluginStateController` (independently unit-testable without JUCE headers) implementing:
    - Fixed lock hierarchy: `lifecycleActionMutex_` (outer, serialized runtime actions) -> `stateMutex_` (inner leaf state only). `stateMutex_` is NEVER held across `startFn`, `setGroupFn`, or `stopFn`.
    - 6-step lock-release+reconcile pattern checking `isShutdown()`, `appliedGroup_`, and `pendingGroup_` before and after runtime transitions so rapid state updates converge deterministically without blocking `stateMutex_`.
    - 200 ms delayed default Group 1 startup when no `setStateInformation()` arrives, immediate start on `setStateInformation()` or explicit non-default parameter changes, generation-tagged `beginParamSync(expectedGeneration)` / `finishParamSync()` to discard stale `callAsync` notifications, and serialized `beginShutdown(stopFn)`.
  - Refactored `TrackPluginProcessor` and `MasterPluginProcessor` to delegate state/group/startup coordination cleanly to `PluginStateController`.

### Work Package E — Real-Time Terminology Accuracy & `AudioGate` Ordering
- **Corrections:**
  - Renamed `updatePlayheadWaitFree` -> `updatePlayheadLockFree` and standardized accurate `"lock-free atomic"` real-time terminology across `TrackRuntime.hpp`, `MasterRuntime.hpp`, `SpscAudioRingBuffer.hpp`, `README.md`, and `docs/PHASE0_STEP0_3_1.md`.
  - Updated `audioGate_.fetch_add` in `AudioGateScope` (`TrackRuntime` and `MasterRuntime`) to `std::memory_order_acq_rel` to pair cleanly with `prepare()` / `release()` drain-to-zero quiescing.
  - Audio callbacks (`tapAudioFloat` / `tapAudioDouble` / `processBlock` / `processBlockBypassed`) remain lock-free, allocation-free, I/O-free, and bit-transparent; `prepare()` / `release()` drain `inFlight == 0` on non-RT threads before mutating DSP/ring structures.

### Work Package F — Fixed Non-RT Lock Hierarchy
- **`UdsClient`:** `txMutex_` is a pure leaf lock (never held while invoking `onStateChange_` or `onPacket_`).
- **`TrackRuntime`:** `lifecycleMutex_` -> `metaMutex_` / `txControlMutex_`; `snapshotMutex_` is a strict leaf lock (`client_` accessors read before locking `snapshotMutex_`).
- **`MasterRuntime`:** `lifecycleMutex_` -> `workerCvMutex_` / `dspMutex_`; `snapshotMutex_` is a strict leaf lock.
- **`PluginStateController`:** `lifecycleActionMutex_` (outer, across `startFn` / `setGroupFn` / `stopFn`) -> `stateMutex_` (inner, never held during external callbacks).

---

## 3. New & Expanded Automated Tests
- `tests/test_session_registry.cpp`: Added **TEST C1–C12** covering null `persistentTrackUid` rejection, strict group `0`/`5` rejection, `sampleRate` bounds, `numChannels` `{1, 2}` validation, flag mask checks, finite/range dB checks on `FeatureFrame`, client->server `MasterControlAck` rejection, and `sanitizeTrackName()` C0/DEL stripping.
- `tests/test_uds_transport.cpp`: Added strict invalid group `0`/`5` rejection checks and MPSC 4-thread concurrent `sendPacket()` sequence & `waitUntilTxDrained()` verification.
- `tests/test_registration_race.cpp` (new): Deterministic CV-barrier `MockClientTransport` covering **TEST A1–A6** (re-registration under in-flight ACK, out-of-order `MetadataUpdate` blocked until current-gen `Register`, `FeatureFrame`/`Heartbeat` queued after `Register`, stale `MasterControlAck` rejection, `targetRuntimeInstanceId` mismatch rejection, strict worker-only packet dispatch).
- `tests/test_plugin_state_lifecycle.cpp` (new): Pure C++20 verification covering **TEST D1–D6** (200 ms delayed default startup, non-blocking `stateMutex_` while `startFn` pauses at a barrier + post-call convergence to new group, stale `callAsync` generation rejection, concurrent shutdown/re-sync stress, strict `TrackRuntime`/`MasterRuntime` group `1..4` rejection, and `AudioGate` churn stress).
- `tests/test_runtime_lifecycle.cpp`: Hardened test 4b to use a non-draining `AF_UNIX` peer socket so `UdsClient` TX queue cap (`kMaxClientTxQueue = 128`) and `droppedTxPackets()` verify deterministically even under ThreadSanitizer slowdown.

---

## 4. Exact Build, Test & Verification Results (Linux x86_64)

Host toolchain used: `g++ (Debian 12.2.0-14+deb12u1) 12.2.0`, `bash 5.2.15`, `sha256sum` (`cmake`, AppleClang, macOS SDK, JUCE `9.0.6` headers, `auval`, and Logic Pro 11 are **not** installed in this Linux container).

### C++20 Compilation & Automated Test Runs (`-Wall -Wextra -Wpedantic -Wconversion -Werror`)
1. **`-O2`**: **12 / 12 PASS**
   - `test_protocol_layout`, `test_uuid`, `test_spsc_ring_buffer`, `test_basic_analyzer`, `test_session_registry`, `test_uds_transport`, `test_audio_integrity` (600 Track + 600 Master combinations, 0 allocs), `test_plugin_runtime`, `test_runtime_lifecycle`, `test_registration_race`, `test_plugin_state_lifecycle`, `test_ipc_multiprocess` (`tracks=64 unique_pids=64 wall_sec=1.71567 total_feature_frames=1265 avg_frames_per_track=19.7656 measured_rx_KB_per_sec=92.1651 master_cpu_sec=0.07 master_cpu_pct=4.08004 dropped_audio_samples=0`).
2. **`-O3`**: **12 / 12 PASS**
   - All 12 suites passed (`test_ipc_multiprocess`: `tracks=64 unique_pids=64 wall_sec=1.71529 total_feature_frames=1282 avg_frames_per_track=20.0312 measured_rx_KB_per_sec=93.4245 master_cpu_sec=0.05 master_cpu_pct=2.91496 dropped_audio_samples=0`).
3. **UBSan (`-O1 -g -fsanitize=undefined -fno-omit-frame-pointer`)**: **12 / 12 PASS**
   - All 12 suites passed with 0 undefined-behavior diagnostics (`test_ipc_multiprocess`: `tracks=64 unique_pids=64 wall_sec=1.85378 total_feature_frames=1360 avg_frames_per_track=21.25 measured_rx_KB_per_sec=91.7047 master_cpu_sec=0.05 master_cpu_pct=2.6972 dropped_audio_samples=0`).
4. **TSan (`-O1 -g -fsanitize=thread -fno-omit-frame-pointer`, `TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1"`)**:
   - **11 / 11 unit, DSP, concurrency, registration-race, and plugin-state-lifecycle suites PASS** with **0 data races** and **0 lock inversions** (`test_protocol_layout`, `test_uuid`, `test_spsc_ring_buffer`, `test_basic_analyzer`, `test_session_registry`, `test_uds_transport`, `test_audio_integrity`, `test_plugin_runtime`, `test_runtime_lifecycle`, `test_registration_race`, `test_plugin_state_lifecycle`).
   - `test_ipc_multiprocess`: Sub-tests 1 (2 processes) and 2 (8 processes with 4 `SIGKILL`s and 4 reconnections) passed with 0 TSan race reports; sub-test 3 (spawning 64 simultaneous TSan-instrumented `fork()+execv()` child processes) exceeded its 2.2 s child lifetime / 6 s connection wait window under TSan runtime shadow-memory overhead (`tracks=0`, `wall_sec=11.668`, exit code `1`, `0` TSan data race reports emitted).

### Shell & Transactional Installer Tests
- `bash -n MixingDoctor/scripts/*.sh MixingDoctor/tests/test_install_step0_3.sh`: **PASS**
- `bash MixingDoctor/tests/test_install_step0_3.sh`: **13 / 13 PASS** (mocked macOS commands covering rollback, signals, SHA-256 backup/restore verification, and missing-`auval` exit code `2`).

---

## 5. Required Manual Apple Silicon macOS Validation (Pending)
The following checks were **NOT EXECUTED** on this Linux container and must be executed on Apple Silicon macOS before release sign-off:
1. Compile `MIXING DOCTOR TRACK.component` and `MIXING DOCTOR MASTER.component` natively against JUCE `9.0.6` (`./scripts/build_step0_3.sh`).
2. Run transactional installation and real Audio Unit validation (`./scripts/install_step0_3.sh` returning exit `0`, plus `auval -v aufx Mdtr MxDr` and `auval -v aufx Mdms MxDr` passing).
3. Execute `LOGIC_PRO_TESTING_GUIDE.md` Tests 1–7 inside Logic Pro 11 (`AUHostingServiceXPC_arrow` `AF_UNIX` sandbox check, Group `2..4` save/close/quit/reopen without transient Group `1` bind, track rename & duplicate UID handling, multi-project isolation, and bit-transparent bounce null test).
