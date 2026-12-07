# MIXING DOCTOR — Phase 0 Step 0.3.1 Engineering & Stabilization Notes

## 1. Scope & Baseline
- **Authoritative Baseline:** Phase 0 Step 0.3 (`MixingDoctor-Phase0-Step0.3.zip`)
- **Objective:** Targeted corrective stabilization for audio-thread lifecycle safety, concurrency correctness, `SessionRegistry` per-connection ownership, JUCE state/timer destruction safety, telemetry delivery retries, `BasicAnalyzer` numerical/spectral robustness, and installer backup/rollback integrity.
- **Strict Non-Regression & Boundary:**
  - Zero Phase 0.4 or Phase 1 features introduced (no project pairing protocol v2, no LUFS, no True Peak, no AI diagnostics).
  - Protocol v1 wire binary layout (`Protocol.hpp`), AUv2 identifiers (`aufx/Mdtr/MxDr` `com.mixingdoctor.track`, `aufx/Mdms/MxDr` `com.mixingdoctor.master`), `AF_UNIX` transport (`UdsTransport`), Session Groups `1..4`, C++20 / CMake / JUCE `9.0.6`, and bit-transparent `float`/`double` zero-latency pass-through remain fully preserved.

---

## 2. Defects Identified & Corrections Implemented

### Work Package A — Audio Runtime Lifecycle & Thread Safety
- **Defects in Phase 0.3:**
  - `TrackRuntime` and `MasterRuntime` mutated `ring_` and `analyzer_` inside `prepare()`/`release()` without quiescing concurrent audio callbacks (`tapAudioFloat`/`tapAudioDouble`), risking use-after-reallocation or ring corruption if a host overlapped `prepareToPlay`/`releaseResources` with `processBlock`.
  - `MasterRuntime` reused `lifecycleMutex_` for `workerCv_` (`prepare()` also read `workerRunning_` unsynchronized, while `refreshSnapshot()` read `numChannels_` unsynchronized), risking lock inversion or data races across `worker_.join()` and snapshot updates.
  - `TrackRuntime::stop()`/`release()` could leave pending `Disconnect` frames unsent on `UdsClient` or couple audio preparation with IPC lifetime.
- **Corrections:**
  - Added `core/include/md/RuntimeLifecycle.hpp` defining orthogonal `IpcLifecycleState` (`Stopped`, `Starting`, `Running`, `Stopping`) and `AudioLifecycleState` (`Released`, `Preparing`, `Prepared`, `Releasing`).
  - Added wait-free 64-bit atomic `audioGate_` (`kAudioEnabledBit = 1ULL << 63` + `kAudioInFlightMask` + `AudioGateScope` RAII guard) to `TrackRuntime` and `MasterRuntime`. Audio callbacks execute zero locks, zero heap allocations, zero thread joins, and zero I/O.
  - `prepare()` / `release()` clear `kAudioEnabledBit`, spin-yield until `inFlight == 0` (producer quiescent), then acquire `dspMutex_` (worker quiescent) before mutating `ring_` / `analyzer_` / `numChannels_` / `sampleRate_`.
  - Separated `lifecycleMutex_` from `workerCvMutex_` in `MasterRuntime`; `stop()` preserves audio preparation, `release()` preserves IPC, and destructors invoke `release(); stop();`.
  - Added `txDrainedCv_` + `waitUntilTxDrained(int timeoutMs)` to `UdsClient` (`UdsTransport.hpp`/`.cpp`) for deterministic `Disconnect` flushing without arbitrary unconditional sleep.

### Work Package B — `SessionRegistry` Strict Per-Connection Ownership
- **Defects in Phase 0.3:**
  - `MetadataUpdate`, `FeatureFrame`, `Heartbeat`, and `Disconnect` could mutate or delete an active track entry based solely on `runtimeInstanceId` without verifying the caller's `connectionId`, allowing stale or spoofed sockets to interfere with a legitimate owner.
  - Packet headers and payload fields were not uniformly validated before mutating registry state.
- **Corrections:**
  - Every handler (`handleRegister`, `handleMetadataUpdate`, `handleFeatureFrame`, `handleHeartbeat`, `handleDisconnect`) validates `magic`, `protocolVersion`, `payloadBytes == payload.size()`, `connectionId != 0`, non-null UUIDs, `sessionGroupId <= 4`, and `std::isfinite` across all floating-point/double fields in `FeatureFrame` before any mutation.
  - `MetadataUpdate`, `FeatureFrame`, `Heartbeat`, and `Disconnect` strictly require `entry.connectionId == connectionId` (and matching `persistentTrackUid` for metadata/features); foreign or stale connections return `false` with zero side effects.
  - Duplicate `Register` for an already-active `runtimeInstanceId` from a different `connectionId` deterministically fails (`false`, empty reply) without disturbing the legitimate connection.

### Work Package C — JUCE Plugin State, Deferred Startup Sync & Timer Lifetime Safety
- **Defects in Phase 0.3:**
  - Constructors immediately invoked `runtime_.start(1)` before Logic Pro / AU hosts invoked `setStateInformation()`, causing projects saved on Groups `2..4` to transiently register/bind on Group `1`.
  - `setStateInformation()` called off the message thread could directly touch `AudioParameterInt` / host notifications.
  - Direct inheritance from `juce::Timer` inside `AudioProcessor` carried destruction ordering hazards if timer callbacks or `MessageManager::callAsync` lambdas executed concurrently with processor teardown.
- **Corrections:**
  - Added `ProcessorHandle<OwnerT>` + `SafeProcessorTimer<OwnerT>` in `plugins/common/MixingDoctorPluginUtils.hpp` (using `std::shared_ptr` ownership isolation cleared under `handle_->mutex` prior to processor teardown; `startOnMessageThreadOrAsync` & `stopSafely` retain `shared_ptr` keep-alives).
  - Hardened `loadTrackStateXml` / `loadMasterStateXml` to reject unsupported versions or out-of-range group values back to `1`.
  - Added `stateMutex_` protecting `appliedGroup_`, `pendingGroup_`, `hasPendingParamSync_`, `stateRestored_`, and `runtimeStarted_` in `TrackPluginProcessor` and `MasterPluginProcessor` (`processBlock*` never touches `stateMutex_`).
  - Removed `runtime_.start(1)` from constructors; startup occurs immediately on `setStateInformation()` or after a `200 ms` grace period / non-default parameter change in `onTimerTick()`. Off-message-thread `setStateInformation()` defers `AudioParameterInt` application via `MessageManager::callAsync`.

### Work Package D — Telemetry Delivery Retry & `BasicAnalyzer` Robustness
- **Defects in Phase 0.3:**
  - `TrackRuntime` cleared `metadataDirty_` even if `UdsClient::sendPacket(...)` returned `false` or while metadata changed concurrently.
  - `BasicAnalyzer` did not sanitize `NaN`/`+Inf`/`-Inf` inputs cleanly on the analysis tap, retained stale `frameHadCh1_` across FFT frame boundaries (causing `-3 dB` false attenuation on mono blocks immediately following stereo FFT frames), and lacked a typed `SpectralState`.
- **Corrections:**
  - Added `metadataGeneration_` + `registrationPending_` under `metaMutex_` in `TrackRuntime`; `metadataDirty_` clears only after `sendPacket(...)` succeeds AND `metadataGeneration_` matches snapshot; pending deliveries retry on every `15 ms` worker tick while connected.
  - Added per-sample `sanitizeSample()` (`!std::isfinite` -> `0.0f`, incrementing `nonFiniteSampleCount`) in `BasicAnalyzer` without mutating audio output buffers; reset `frameHadCh1_ = false` at FFT frame wrap; added `SpectralState` (`Unavailable`, `Fresh`, `Retained`, `Silent`) and `hasValidSpectrum` to `AnalysisResult`.

### Work Package E — Transactional Installer SHA-256 Integrity & Missing-`auval` Policy
- **Defects in Phase 0.3:**
  - `install_step0_3.sh` lacked recursive SHA-256 verification of pre-install backups and rollback restorations, and treated missing `auval` or broken SHA helpers ambiguously.
- **Corrections:**
  - Implemented Bash 3.2-compatible recursive SHA-256 + byte-size + symlink manifest generation/verification (`generate_bundle_manifest`, `verify_bundle_against_manifest`, probing verified working `shasum`, `sha256sum`, or `openssl dgst -sha256` at startup).
  - Pre-install backups are verified before `Components/` is mutated; rollback restorations are re-verified after `ditto`, preserving backup folders unconditionally and printing `CRITICAL ERROR` if verification fails.
  - Policy B when `auval` is absent: keeps signed installed bundles and verified backups, prints `INSTALLED — AU VALIDATION NOT PERFORMED`, and exits with code `2`.

---

## 3. New & Expanded Automated Tests
- `tests/test_runtime_lifecycle.cpp` (new):
  - Concurrent `start`/`stop`/`prepare`/`release`/`setSessionGroup` stress alongside high-rate audio tapping.
  - Repeated `prepare`/`release` cycles with `SpscAudioRingBuffer` drop/integrity verification.
  - `D1` telemetry queue-full, failed-send retention, reconnect resend, and generation bump checks.
- `tests/test_session_registry.cpp` (expanded): `B4` pre-mutation validation + all 8 `B5` connection ownership, duplicate `runtimeInstanceId` rejection, and stale connection rejection cases.
- `tests/test_basic_analyzer.cpp` (expanded): `D2` (`NaN`/`+Inf`/`-Inf`/denormal/`-0.0`), `D3` (stereo -> mono -> stereo -> mono FFT accuracy), `D4` (`SpectralState` & silence-after-non-silent transitions).
- `tests/test_install_step0_3.sh` (expanded from 10 to 13 cases): SHA-256 backup corruption abort pre-mutation, truncated restored file during rollback triggering `CRITICAL ERROR`, and missing `auval` exit code `2` + status check.

---

## 4. Exact Build, Test & Verification Commands (Executed on Linux x86_64)

Host toolchain used: `g++ (Debian 12.2.0-14+deb12u1) 12.2.0`, `bash 5.2.15`, `sha256sum` (`cmake`/`ctest`, `clang++`, macOS SDK, JUCE headers, `auval`, and Logic Pro 11 are not installed in this Linux container).

### Executed C++ Configurations (`-std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Werror`)
- `-O2`: **10 / 10 PASS** (`test_protocol_layout`, `test_uuid`, `test_spsc_ring_buffer`, `test_basic_analyzer`, `test_session_registry`, `test_uds_transport`, `test_audio_integrity`, `test_plugin_runtime`, `test_runtime_lifecycle`, `test_ipc_multiprocess` — 64 child processes / 1265 feature frames / `0` dropped audio samples).
- `-O3`: **10 / 10 PASS** (all 10 suites including 64-process `test_ipc_multiprocess` — 1254 feature frames / `0` dropped audio samples).
- `-O1 -g -fsanitize=undefined` (UBSan): **10 / 10 PASS** (0 undefined behavior reports, including 64-process `test_ipc_multiprocess` — 1308 feature frames / `0` dropped audio samples).
- `-O1 -g -fsanitize=thread` (TSan): **9 / 9 PASS** for all unit, DSP, registry, transport, audio-integrity, and concurrent runtime lifecycle suites (0 data races). `test_ipc_multiprocess` timed out spawning 64 TSan-instrumented `fork()+execv()` child processes under container constraints (`tracks=0` after 11.76 s; 0 TSan race reports emitted).

### Executed Installer & Shell Validation
- `bash -n MixingDoctor/scripts/*.sh MixingDoctor/tests/test_install_step0_3.sh`: **PASS**
- `bash MixingDoctor/tests/test_install_step0_3.sh`: **13 / 13 PASS** (mocked macOS commands)

---

## 5. Known Limitations & Required Manual Apple Silicon macOS Validation
The following checks were **NOT EXECUTED** in the Linux build container and **must be executed by the user on Apple Silicon macOS**:
1. Native `arm64` compilation of `MIXING DOCTOR TRACK.component` and `MIXING DOCTOR MASTER.component` against JUCE `9.0.6` (`./scripts/build_step0_3.sh`).
2. Transactional installation and real `auval` validation (`./scripts/install_step0_3.sh` returning exit code `0` with `auval -v aufx Mdtr MxDr` and `auval -v aufx Mdms MxDr` passing).
3. Real Logic Pro 11 integration per `LOGIC_PRO_TESTING_GUIDE.md` (`AUHostingServiceXPC_arrow` `AF_UNIX` sandbox traversal, Group `2..4` save/close/quit/reopen without transient Group `1` binding, track rename propagation, duplicate track UID preservation, and bit-transparent bounce null test).
