# MIXING DOCTOR — Phase 0.4.1 Step 2: Integrated Loudness (LUFS-I) Plugin Integration

## 1. Scope & Objective
Step 2 integrates the frozen, mathematically validated Step 1 `md::dsp::IntegratedLoudness` (ITU-R BS.1770-4) engine into both **MIXING DOCTOR TRACK** (`aufx/Mdtr/MxDr`) and **MIXING DOCTOR MASTER** (`aufx/Mdms/MxDr`), preserving bit-transparent zero-latency pass-through, lock-free real-time safety, and Phase 0.3.3 session/IPC behavior.

---

## 2. Architecture Summary

### 2.1 Strict Thread Separation (Zero DSP on Audio Callback)
- **Audio Thread (`tapAudioFloat` / `tapAudioDouble`):**
  - Strictly lock-free, allocation-free, mutex-free, blocking-free, and zero-I/O.
  - Never touches `md::dsp::IntegratedLoudness`.
  - Copies planar samples into the preallocated `SpscAudioRingBuffer` paired sample-for-sample with a 16-byte `AudioBlockDescriptor` encoding `numFrames`, `sourceChannels`, `dawTimeSec`, and bit flags (`isPlaying`, `dawTimeValid`, `isBypassed`, `discontinuityBefore`, `formatMismatch`).
  - `tapAudioDouble` splits large >512-frame callbacks atomically (`canAcceptFramedBlocks`) before writing descriptors so chunked writes never tear framing boundaries.
- **Worker / Non-RT Analysis Thread (`LoudnessAnalysisHost` under `dspMutex_`):**
  - Drains framed descriptors cleanly across arbitrary chunk sizes (`popFramedBlock` with `outIsBlockStart`/`outIsBlockEnd`).
  - Applies **transport & bypass eligibility gating** (`isPlaying && !isBypassed && !formatMismatch`). Stopped or bypassed audio never leaks energy into LUFS-I.
  - Applies **Strategy A (`resetDiscontinuity()`)** on queue overflow, pause/bypass re-entry, DAW backward seeks / loop wraps (`delta < -1e-4` s), or large forward jumps (`delta > max(50 ms, 2.5 * blockDuration)`).
  - Caches `getResult()` across identical `(stateEpoch_, eligibleSamplesFed_)` so idle UI snapshots incur zero relative-gating scans.
  - Note on `float32` SPSC Transport: `SpscAudioRingBuffer` transports `float` samples (`-144 dBFS` precision floor) into double-precision `IntegratedLoudness`; parity against direct `double` processing is `< 1e-4 LU`.

### 2.2 MASTER Independence
- `MasterRuntime::startLocked()` always spawns the local worker thread (`20 ms` cadence) for valid session groups (`1..4`) even if UDS server bind fails (`GroupConflict`, `PermissionError`, `SocketError`), guaranteeing MASTER measures its own Stereo Out bus strictly from its own audio input whether 0, 1, or N TRACK instances are connected.
- MASTER never aggregates or reads TRACK LUFS values.

### 2.3 Format & State Handling
- `TrackPluginProcessor::prepareToPlay` and `MasterPluginProcessor::prepareToPlay` forward raw non-negative channel counts into `runtime_.prepare(...)` without clamping unsupported layouts into stereo, allowing unsupported sample rates or channel counts to surface as `InvalidConfiguration` (`UNSUPPORTED FORMAT`).
- State persistence (`getStateInformation` / `setStateInformation`) remains unchanged: only `sessionGroup` and `persistentTrackUid` are saved; transient LUFS measurements are never serialized.
- Protocol V1 IPC structs (`core/include/md/Protocol.hpp`) remain completely untouched (`16/120/104/112/48/32 B`).

### 2.4 Minimalist UI Surface
- Both `TrackPluginEditor` and `MasterPluginEditor` add an **Integrated Loudness (BS.1770-4)** card displaying:
  - Formatted LUFS-I value (`-- LUFS` or `-18.4 LUFS`)
  - Status tag (`MEASURING...`, `SILENCE`, `ANALYSIS GAP`, `CAPACITY EXCEEDED`, `UNSUPPORTED FORMAT`, `NUMERICAL ERROR`)
  - Dedicated `Reset` button triggering `runtime().resetLoudnessMeasurement()` cleanly without resetting audio pass-through or IPC state.

---

## 3. Verification Summary
- **Verified on Linux x86_64 (`g++ 12.2.0`):**
  - All 14 Phase 0.3.3 tests (including 64-process `test_ipc_multiprocess` and `AllocationGuard` / bit-exact pass-through checks).
  - Step 1 `test_integrated_loudness` (all 16 suites, max delta `3.268e-13 LU`).
  - Step 2 `test_step2_lufs_integration` (engine wiring, statuses, Step 1 parity across float/double & mono/stereo, 16-track isolation, MASTER bus & IPC-failure independence, overflow & recovery, loop/seek/pause/mismatch lifecycle, concurrent stress).
  - Compiled cleanly with `-Wall -Wextra -Wpedantic -Wconversion -Werror` under `-O2`, `-O3`, `ASan+UBSan`, and `TSan`.
  - Syntax verification (`-fsyntax-only -Werror`) of all 4 JUCE plugin processor/editor TUs + `MixingDoctorUi.hpp` against mock JUCE declarations.
  - All `scripts/*.sh` syntax checks + 13 mocked installer test cases (`test_install_step0_3.sh`).
- **Pending Native macOS Validation (not available in Linux container):**
  - CMake + JUCE 9.0.6 AUv2 `.component` compilation on Apple Silicon (`arm64`).
  - `auval -v aufx Mdtr MxDr` and `auval -v aufx Mdms MxDr`.
  - Live Logic Pro 11 multi-track / Stereo Out / Automation / Cycle / Project save-reopen verification (`LOGIC_PRO_TESTING_GUIDE.md`).
