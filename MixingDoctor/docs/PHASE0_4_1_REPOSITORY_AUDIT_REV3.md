# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT (REV 3)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3`
- **Baseline Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION AND AUDIT ONLY — NO IMPLEMENTATION AUTHORIZED**

---

## 1. Established Phase 0.3.3 Baseline (Preserved Inviolate)

The following capabilities were validated on Apple Silicon macOS with Logic Pro 11 at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea` and MUST remain free of regressions:
- Native macOS `arm64` compilation and transactional AUv2 installation (`MIXING DOCTOR TRACK` `aufx/Mdtr/MxDr` and `MIXING DOCTOR MASTER` `aufx/Mdms/MxDr`).
- Opening, hosting, and processing in Logic Pro 11 with zero plugin latency (`setLatencySamples(0)`) and bit-transparent audio pass-through.
- `TRACK -> MASTER` UDS communication across simultaneous multi-track instances and Session Groups `1..4`.
- Project close/reopen persistence, track duplication UID reassignment, and multi-project isolation.

---

## 2. File-by-File Baseline Architecture Inventory

- **Build & Packaging:** `CMakeLists.txt` (C++20, `MixingDoctorCore`), `cmake/FetchJuce.cmake` (JUCE 9.0.6), `plugins/CMakeLists.txt`, `tests/CMakeLists.txt`, `resources/au_components_manifest.json`.
- **Core Library (`core/include/md/`, `core/src/`):**
  - `Protocol.hpp` — Wire protocol v1 (`kProtocolVersion = 1`, `PacketHeader` 16 B, `TrackFeaturePayloadV1` 112 B).
  - `RuntimeLifecycle.hpp`, `PluginStateController.hpp`, `Uuid.{hpp,cpp}`
  - `SpscAudioRingBuffer.hpp` — Planar 2-channel SPSC ring buffer (`kMaxChannels = 2`, `kMaxCapacityFrames = 4,194,304`), drop-newest overflow (`droppedSamples_`), and atomic `PlayheadSnapshot` seqlock.
  - `BasicAnalyzer.{hpp,cpp}` — Worker-thread Phase 0 DSP (`rmsDb[2]`, `peakDb[2]`, `bandEnergyDb[8]`, `SpectralState`, `nonFiniteSampleCount`).
  - `ITelemetryTransport.hpp`, `UdsTransport.{hpp,cpp}`, `SessionRegistry.{hpp,cpp}`
  - `TrackRuntime.{hpp,cpp}`, `MasterRuntime.{hpp,cpp}`
- **Plugins (`plugins/`):** `common/MixingDoctorPluginUtils.hpp`, `common/MixingDoctorUi.hpp`, `track/TrackPluginProcessor.{hpp,cpp}`, `track/TrackPluginEditor.{hpp,cpp}`, `master/MasterPluginProcessor.{hpp,cpp}`, `master/MasterPluginEditor.{hpp,cpp}`.
- **Scripts (`scripts/`):** `build_step0_3.sh`, `install_step0_3.sh`, `uninstall_step0_3.sh`, `package_zip.sh`.

---

## 3. Formal Audit of Playhead Snapshot C++20 Memory Model (Correction C)

### 3.1 Exact Baseline Code Inspection
Audited files: `core/include/md/SpscAudioRingBuffer.hpp` (lines 16–22, 42–50, 75–90, 112–162, 205–286), `core/src/TrackRuntime.cpp` (lines 502–577, 732–745), `core/src/MasterRuntime.cpp` (lines 212–282), `plugins/common/MixingDoctorPluginUtils.hpp` (lines 26–44), `tests/test_playhead_snapshot.cpp`.

1. **Payload Declaration (`SpscAudioRingBuffer.hpp:16-22`):**
   `PlayheadSnapshot` is a local plain value struct (`double dawTimeSec`, `double bpm`, `uint64_t steadyTimestampNs`, `bool isPlaying`, `bool dawTimeValid`). It is NEVER shared directly across threads.
2. **Shared Storage Inside `SpscAudioRingBuffer` (`SpscAudioRingBuffer.hpp:281-285`):**
   Every concurrent shared field is an independent `std::atomic` verified `is_always_lock_free`:
   - `alignas(64) std::atomic<uint64_t> playheadSeq_{0};`
   - `std::atomic<uint64_t> playheadDawTimeBits_{0};`
   - `std::atomic<uint64_t> playheadBpmBits_{0};`
   - `std::atomic<uint64_t> playheadSteadyNs_{0};`
   - `std::atomic<uint8_t> playheadFlags_{0};`
3. **Writer (`updatePlayheadLockFree`, lines 260–270):**
   Single-producer (audio callback thread under `audioGate_`):
   - `s = playheadSeq_.load(relaxed)`
   - `playheadSeq_.store(s + 1, seq_cst)` (odd)
   - 4 `seq_cst` atomic payload stores (`dawTimeBits`, `bpmBits`, `steadyNs`, `flags`)
   - `playheadSeq_.store(s + 2, seq_cst)` (even)
4. **Reader (`tryReadLatestPlayhead`, lines 231–250):**
   Single-consumer (`TrackRuntime::workerLoop()`):
   - `s1 = playheadSeq_.load(seq_cst)`; if `(s1 & 1) != 0` return `false`.
   - 4 `seq_cst` atomic payload loads into thread-local `copy`.
   - `s2 = playheadSeq_.load(seq_cst)`; if `s1 != s2` return `false`.
   - `out = copy`; return `true`.

### 3.2 Direct Answers to the 6 Formal Questions
1. **Are the shared payload fields atomic or non-atomic?**
   All 5 shared memory locations (`playheadSeq_` and the 4 payload atomics) are `std::atomic` (`is_always_lock_free == true`). Only thread-local copies (`PlayheadSnapshot`) are non-atomic.
2. **Does a data race exist under the C++20 memory model?**
   **[1. Mathematically established]** **No.** Under C++20 `[intro.races]/21`, two conflicting accesses constitute a data race only if at least one is non-atomic and neither happens-before the other. Because all shared accesses are `std::atomic` operations, there is no C++20 data race and no Undefined Behavior.
3. **Is the code defined by the C++20 standard or does it rely on a hardware hypothesis?**
   **[1. Mathematically established]** It is defined by C++20 `[atomics.order]/3–4` (single total modification/coherence order $S$ of `seq_cst` operations): if `s1 == s2 == 2m` without a full $2^{63}$-cycle `uint64_t` wraparound between `s1` and `s2`, every payload read in $S$ sits strictly between $W_m.\text{payload}$ and $W_{m+1}.\text{odd}$ and therefore must read cycle $m$'s exact stored values by coherence-ordered-before. Only the practical impossibility of $2^{63}$ calls occurring during a single `tryReadLatestPlayhead()` read (impossible over any hardware lifetime) is a time-bounded assumption rather than a hardware-ordering assumption.
4. **Is `std::memory_order_seq_cst` sufficient?**
   Yes — *precisely because* the shared payload slots themselves were converted to `std::atomic` in Step 0.3.3. If they had remained non-atomic `double`/`uint64_t` fields, `seq_cst` on `playheadSeq_` alone would STILL have been a C++20 data race (undefined behavior).
5. **Can the existing TSan test (`test_playhead_snapshot`) prove absence of data races?**
   **No.** Dynamic execution under ThreadSanitizer verifies only the observed schedules/interleavings during the test run (`0` races observed across 400k iterations), whereas formal race freedom comes from C++20 `[intro.races]/21` and `[atomics.order]/4`.
6. **Concrete Caller Defect Discovered in `TrackRuntime.cpp:742`:**
   `TrackRuntime.cpp:742` calls:
   ```cpp
   PlayheadSnapshot ph{};
   ...
   (void)ring_.tryReadLatestPlayhead(ph);
   ```
   When `tryReadLatestPlayhead(ph)` returns `false` (contention during an odd sequence), `(void)` discards the failure and passes a **zero-initialized `PlayheadSnapshot{}`** (`isPlaying = false`, `dawTimeSec = 0.0`, `dawTimeValid = false`) to `updateSnapshotFromResult()` and `sendFeatureFrame()`! Under `OD-2`, this would spuriously pause `I`/`LRA` accumulation for a 66 ms tick whenever a concurrent audio block happens to overlap the worker read.

### 3.3 Synchronization Architecture Comparison & Decision
| Mechanism | C++20 Formal Soundness | Progress Guarantees | ARM64 Apple Silicon Cost | RT Safety (0 alloc / 0 lock) | Compatibility |
|---|---|---|---|---|---|
| **Option M1: Existing Atomic `seq_cst` Seqlock + Caller Fix** (`bounded retry` + `lastValidPlayhead_` cache in `TrackRuntime`) | **[1. Mathematically established]** Sound (`[atomics.order]/4`, all fields `std::atomic`) | Writer: **wait-free** (6 `seq_cst` stores, no loops). Reader: **lock-free** (not wait-free; retries on odd/changed seq) | 6 `STLR` stores per `processBlock` (~10–20 ns; **[4. Not yet benchmarked]**) | Yes | 0 changes to validated `SpscAudioRingBuffer.hpp` |
| **Option M2: 3-Slot Wait-Free Triple Buffer** (`3 x PlayheadSnapshot` non-atomic + `atomic<uint8_t>` `exchange(acq_rel)`) | **[1. Mathematically established]** Sound under pure `acquire`/`release` happens-before (`[atomics.order]`) | Writer: **wait-free**. Reader: **wait-free** (zero retries) | 1 `SWPALB`/`LDXR-STXR` per `processBlock` + non-atomic struct write (~32 B) | Yes | Adds ~96 B and requires modifying `SpscAudioRingBuffer.hpp` |

- **Rev 3 Technical Decision & Validation Condition:**
  - **[3. Proposed engineering choice]** Retain the Phase 0.3.3 `SpscAudioRingBuffer` atomic `seq_cst` seqlock (preserving validated 0.3.3 code) AND fix `TrackRuntime.cpp:742` in Phase 0.4.1 by performing a bounded retry (e.g., up to 4 attempts) and falling back to `lastValidPlayhead_` if still `false` so `isPlaying` never glitches to `false`.
  - **Validation condition:** Verify under `-fsanitize=thread` and `-O3` that `test_playhead_snapshot` plus a new `TrackRuntime` contention test never observe `isPlaying` spurious false-drops during continuous playback, and keep `Option M2` (3-slot wait-free triple buffer) as the clean fallback if future profiling shows `seq_cst` overhead at very small buffer sizes (e.g., 32 samples @ 192 kHz).

---

## 4. Confirmed DSP Audit Findings in Phase 0.3.3 Codebase

1. **High-Sample-Rate Band 0 Blindness (`BasicAnalyzer.cpp:11-20, 68-101`, `TrackRuntime.cpp:246`, `MasterRuntime.cpp:179`):**
   `fftSize_` is hardcoded to `2048`. At `176.4 kHz` (`binHz = 86.13 Hz`) and `192 kHz` (`binHz = 93.75 Hz`), `k = 1 > 60.0 Hz`, so Band 0 `[20, 60) Hz` receives **0 FFT bins** (`-120.0 dBFS` always). **[1. Mathematically established]**
2. **Variable Metering Window & 0-Sample Drop (`BasicAnalyzer.cpp:178-216`):**
   `computeResult()` resets `sumSquares_`, `maxAbs_`, and `meterSampleCount_` every ~66 ms worker tick; `meterSampleCount_ == 0` forces `-120.0f` and `isSilent = true`.
3. **Non-Overlapping FFT (`BasicAnalyzer.cpp:166-172`):**
   0% overlap (`fftFillPos_ == fftSize_` → reset to 0) misses or attenuates Hann-boundary transients.
4. **Mono Mirroring Side Effects (`BasicAnalyzer.cpp:157-164`, `TrackRuntime.cpp:924-926,1064-1067`):**
   Mono blocks mirror ch0 into `sumSquares_[1]`/`maxAbs_[1]`. Phase 0.4.1 LUFS and Stereo MUST check `numChannels` / `frameHadCh1_` directly to prevent `+3.01 LU` mono-sum error and synthetic stereo output.
5. **TSan Restriction (`std::atomic_thread_fence`):**
   GCC `-Werror -fsanitize=thread` rejects `std::atomic_thread_fence`. All new DSP modules remain worker-thread-owned under `dspMutex_`.
6. **Dropped Wire Fields (`Protocol.hpp:74-86`):**
   `TrackFeaturePayloadV1` (112 B) omits `spectralState` and `nonFiniteSampleCount`; under `OD-4`, V1 remains untouched in Phase 0.4.1 while Phase 0.4.1 metrics are exposed via `AnalysisResult` and local snapshots/tests, with `Protocol V2` deferred to Phase 0.4.2.
