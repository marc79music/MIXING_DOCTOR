# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT (REV 3.1)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_1`
- **Baseline Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION ONLY — NO IMPLEMENTATION AUTHORIZED**

---

## 1. Established Baseline & Preserved Decisions (`OD-1` .. `OD-6`)

All Phase 0.3.3 validated behaviors (native Apple Silicon `arm64` AUv2 `aufx/Mdtr/MxDr` & `aufx/Mdms/MxDr`, zero-latency pass-through, `TRACK -> MASTER` UDS V1, Session Groups `1..4`, close/reopen, duplication, multi-project isolation) and architectural decisions `OD-1`..`OD-6` remain strictly preserved.

---

## 2. Point Critique A — Formal Audit of Playhead Concurrency (`C++20`)

### 2.1 Code-Level Verification on Baseline `c0a9423a8ff6865d288861754572b57a58e9fdea`

Inspected files:
- `core/include/md/SpscAudioRingBuffer.hpp` (lines `16–22`, `42–50`, `75–90`, `112–162`, `205–286`)
- `core/src/TrackRuntime.cpp` (lines `502–577`, `731–756`, `917–942`, `1055–1070`)
- `core/src/MasterRuntime.cpp` (lines `212–282`, `398–408`)
- `plugins/common/MixingDoctorPluginUtils.hpp` (lines `26–44`)
- `plugins/track/TrackPluginProcessor.cpp` (lines `74–112`) and `plugins/master/MasterPluginProcessor.cpp` (lines `74–112`)

Direct verification of the 5 audit questions:

1. **Are all shared Playhead memory locations atomic?**
   **YES.** In `SpscAudioRingBuffer` (`SpscAudioRingBuffer.hpp:281-285`), the 5 shared locations are:
   - `alignas(64) std::atomic<uint64_t> playheadSeq_{0};`
   - `std::atomic<uint64_t> playheadDawTimeBits_{0};`
   - `std::atomic<uint64_t> playheadBpmBits_{0};`
   - `std::atomic<uint64_t> playheadSteadyNs_{0};`
   - `std::atomic<uint8_t> playheadFlags_{0};`
   All have `static_assert(std::atomic<T>::is_always_lock_free)` (`lines 42-47, 255-258`).
2. **Do all concurrent operations access these atomics properly?**
   **YES.** Concurrent writer `updatePlayheadLockFree()` (`lines 260-270`) uses `playheadSeq_.load(relaxed)` (sole producer) followed by `seq_cst` stores for odd seq, 4 payload atomics, and even seq. Concurrent reader `tryReadLatestPlayhead()` (`lines 231-250`) uses `seq_cst` loads for `s1`, all 4 payload atomics, and `s2`. Only `reset()` (`lines 79-83`) uses `relaxed`, strictly under `prepare()`/`release()` exclusivity when audio gate is disabled and worker is idle (`dspMutex_`).
3. **Are there any indirect or non-atomic shared accesses?**
   **NO.** No `PlayheadSnapshot` object is shared between threads:
   - On the audio thread, `capturePlayhead()` builds a stack-local `PlayheadSnapshot`, passed by `const PlayheadSnapshot&` down to `updatePlayheadLockFree()`.
   - On the worker thread, `tryReadLatestPlayhead()` populates a stack-local `PlayheadSnapshot copy{}` and copies it to caller-local `out = copy` only after `s1 == s2`.
   - Note on `tapAudioDouble()` (`TrackRuntime.cpp:549-576`, `MasterRuntime.cpp:254-281`): loops over `512`-sample chunks calling `ring_.pushBlock(..., playhead)`, meaning `updatePlayheadLockFree()` executes once per chunk using the same immutable stack-local `playhead` snapshot.
4. **Is the local snapshot effectively isolated?**
   **YES.** `PlayheadSnapshot` (`lines 16-22`) is a plain 32-byte value struct accessed solely within a single thread at both ends.
5. **Is cross-field coherence guaranteed by the sequence protocol?**
   **YES (`[atomics.order]/3–4`).** Under C++20's single total modification/coherence order $S$ for `memory_order_seq_cst`, if `s1 == s2 == 2m` (absent a $2^{63}$-cycle `uint64_t` wraparound during a single worker read, which would require centuries of uninterrupted MHz callbacks), every payload load sits strictly in $S$ after cycle $m$'s stores and before cycle $m+1$'s odd store. Therefore all 4 fields belong to the same cycle $m$; torn or mixed-generation snapshots are mathematically impossible under C++20 regardless of CPU architecture (ARM64 `LDAR`/`STLR` or x86_64).

---

### 2.2 Strict Distinction: `is_always_lock_free` vs Lock-Free vs Wait-Free

Rev 3.1 explicitly corrects any loose terminology:

| Concept | Formal C++20 / Concurrency Definition | Exact Evaluation in `SpscAudioRingBuffer` |
|---|---|---|
| `is_always_lock_free` | Per-object property (`[atomics.lockfree]`): individual `load`/`store` compiles to lock-free CPU instructions without an internal mutex. | **TRUE** (`static_assert` verified for `uint64_t`, `uint8_t`, `size_t`). Does **NOT** by itself make an algorithm wait-free or even lock-free! |
| **Fixed atomic op count** | An operation executes at most $K$ atomic instructions per invocation (with no retry loop). | **Writer (`updatePlayheadLockFree`):** `7` atomic ops (`1` relaxed load + `6` `seq_cst` stores). **Single `tryReadLatestPlayhead()` call:** at most `6` `seq_cst` loads. |
| **Bounded reader iteration count** | Caller caps `tryReadLatestPlayhead()` at $R_{\max} = 4$ attempts, then falls back to `lastValidPlayhead_`. | At most `4 x 6 = 24` atomic loads per tick. Guarantees bounded CPU time on worker, but **does not guarantee a fresh read succeeded**. |
| **Lock-free (algorithm)** | At least one thread makes progress in a finite number of steps (starvation of an individual reader is allowed if writer keeps succeeding). | **Audio Writer:** succeeds every call. **Unbounded retry reader:** technically lock-free *system-wide* because the writer is progressing, yet can starve indefinitely under continuous writer overlap. |
| **Wait-free (algorithm)** | **Every** participating thread completes its **semantic operation** in a fixed, bounded number of steps, independent of scheduling or contention from other threads. | **Audio Writer (`updatePlayheadLockFree`):** **WAIT-FREE** (completes write in fixed 7 ops, 0 loops, 0 dependence on worker). **Reader (`tryReadLatestPlayhead`):** single attempt is wait-free to *return `bool`*, **NOT wait-free to obtain a fresh snapshot**; an unbounded retry loop is **NOT wait-free**. |

- **Behavior under sustained contention:** If an audio thread produces back-to-back blocks at ultra-small buffer size (e.g., `32` samples @ `192 kHz` = `166.7 us` period) and preempts the worker repeatedly during `tryReadLatestPlayhead()`, an unbounded retry loop could spin indefinitely, whereas a 4-attempt bounded loop returns cleanly after $\le 24$ loads (~`100–250 ns` uncontended/low-contended) and uses the Option A validity fallback.

---

### 2.3 Baseline Defects Found in Both `TrackRuntime.cpp` AND `MasterRuntime.cpp`

1. **`TrackRuntime.cpp:742`:**
   `(void)ring_.tryReadLatestPlayhead(ph);` discards `false` and forwards zero-initialized `PlayheadSnapshot{}` (`isPlaying = false`, `dawTimeValid = false`), causing spurious false-pauses of `I` / `LRA` under `OD-2` whenever contention occurs.
2. **`MasterRuntime.cpp:398-408`:**
   `MasterRuntime` already pushes `playhead` into `ring_` in `tapAudioFloat`/`tapAudioDouble` (`lines 225, 243, 279`), **but** `MasterRuntime::workerLoop()` / `refreshSnapshot()` never reads `tryReadLatestPlayhead()` yet! Under `OD-1` + `OD-2`, `MasterRuntime` MUST apply the exact same playhead reader + `lastValidPlayhead_` validity policy as `TrackRuntime` (both during sample drain / gating and snapshot updates).

---

### 2.4 Comparison of Fallback Solutions: Option A vs Option B

| Criterion | **Option A: 4-Attempt Bounded Retry + `lastValidPlayhead_` Policy** | **Option B: Wait-Free 3-Slot Triple Buffer (`PlayheadTripleBuffer`)** |
|---|---|---|
| **Mechanism** | Keep `SpscAudioRingBuffer` `seq_cst` seqlock; worker retries `tryReadLatestPlayhead()` up to 4 times, else applies `PlayheadValidityState` policy on `lastValidPlayhead_`. | 3 plain `PlayheadSnapshot` slots (`slots_[3]`); `std::atomic<uint8_t> ctrl_` packing `{readyIdx:2, newBit:1, writerIdx:2}` (writer holds `writerIdx`, reader holds `readerIdx`; swap via `ctrl_.exchange(acq_rel)`). |
| **C++20 Soundness** | **[Est. C++20]** Sound (`[atomics.order]/3–4`). | **[Est. C++20]** Sound via explicit `release`/`acquire` (`[atomics.order]` happens-before): writer writes non-atomically to exclusive `writerIdx` before `exchange(acq_rel)` publishes it to `readyIdx`; reader `exchange(acq_rel)` claims exclusive `readerIdx` before non-atomic read. |
| **Zero Data Race** | Yes (all shared fields `std::atomic`). | Yes (strict disjoint slot ownership invariant `writerIdx != readerIdx` and `readyIdx` only accessed through `ctrl_` ownership handoff). |
| **Zero RT Locks** | Yes. | Yes. |
| **Progress Guarantee** | **Writer:** wait-free (`7` atomic ops). **Reader (fresh value):** opportunistic (`<= 4` tries), wait-free *bounded return* via fallback. | **Writer:** **WAIT-FREE** (`1` `exchange(acq_rel)` + 32 B non-atomic copy). **Reader:** **WAIT-FREE** (`1` `exchange(acq_rel)` + 32 B copy; **zero retries ever**, zero failure return if any frame ever written!). |
| **Memory Cost** | `+32 B` (`lastValidPlayhead_` + `uint8_t state` + `uint64_t lastValidSteadyNs_` in worker). | `+96 B` (`3 x 32 B` slots + `1 B` `ctrl_` in `SpscAudioRingBuffer`) + `32 B` worker local. |
| **CPU Cost** | Writer: `6 seq_cst` (`STLR`) stores. Reader: `6..24 seq_cst` (`LDAR`) loads. | Writer: `1` `SWPALB`/`LDXR-STXR` + 32 B copy (avoids 6 `STLR` per chunk). Reader: `1` `SWPALB` + 32 B copy. |
| **Complexity** | Very low (`~15` lines in `TrackRuntime` / `MasterRuntime`; 0 changes to `SpscAudioRingBuffer.hpp`). | Medium (replaces seqlock inside `SpscAudioRingBuffer.hpp`, requires new formal unit/TSan tests on slot ownership). |
| **Permanent Contention Behavior** | Bounded `<= 4` tries (`O(1)`), then falls back to `lastValidPlayhead_` until TTL expires (`150 ms`), transitioning to `Expired/Unknown`. | **Zero degradation**: reader always obtains the latest complete published snapshot in 1 atomic op regardless of writer rate. |

**Rev 3.1 Engineering Recommendation (`[3. Proposed engineering choice]`):**
- Adopt **Option A** for Phase 0.4.1 to preserve 100% of the validated Phase 0.3.3 `SpscAudioRingBuffer.hpp` implementation and tests (`0` regressions to 0.3.3 core).
- Keep **Option B** cleanly specified as the drop-in replacement if future profiling at `32 samples / 192 kHz` reveals measurable seqlock contention or `seq_cst` cost.

---

### 2.5 Mandatory 10-Case Validity Policy for `lastValidPlayhead_` (Non-Arbitrary Justified TTL)

#### Justification of `T_stale_max` from Publication Frequency & Transport Semantics
1. **Publication cadence:** Host `processBlock()` invokes `tapAudio*()` $\to$ `pushBlock()` every buffer duration $T_{\text{buf}} = N_{\text{blk}} / F_s$:
   - Typical Logic Pro 11 buffers (`32..1024` samples @ `44.1..192 kHz`): $T_{\text{buf}} \in [0.17\text{ ms}, 23.2\text{ ms}]$ (`43 Hz .. 6000 Hz`).
   - Worker wake interval: `kWorkerTickMs = 15 ms` (`TrackRuntime.hpp:132`), feature emission interval: `kFeatureInterval = 66 ms` (`~15 Hz`), LUFS sub-block step: `100 ms`.
2. **Contention duration:** One contended `tryReadLatestPlayhead()` window lasts only the execution time of `updatePlayheadLockFree()` on the audio thread (`< 1 us`), and 4 sequential failures require 4 consecutive overlaps within `< 2 us` or ultra-rapid callback preemption. By the next `15 ms` worker loop (or `66 ms` tick), multiple fresh snapshots have normally been published.
3. **Derived Maximum Stale Grace Duration (`T_stale_max`):**
   $$T_{\text{stale,max}} = 2 \times kFeatureInterval = 132\text{ ms} \quad (\text{or } 150\text{ ms} \approx 10 \times T_{\text{workerTick}} \approx 1.5 \times T_{\text{lufsHop}})$$
   Anchored against `steadyNowNs() - lastValidSteadyNs_` (using monotonic `steady_clock`, completely immune to DAW timeline jumps or `dawTimeSec` wraps).
   - **Why `150 ms` (`~2` feature frames) and no longer:**
     - **Lower bound ($\ge 66\text{..}150\text{ ms}$):** Must survive 1–2 contended worker ticks (`66 ms` each) during brief host CPU spikes without creating a false pause in `I`/`LRA`.
     - **Upper bound ($\le 150\text{ ms}$):** Equals `1.5` LUFS `100 ms` sub-blocks. If no valid playhead read succeeds for $> 150\text{ ms}$ (e.g., host stopped calling `processBlock`, track frozen/disabled, or sustained pathological starvation), maintaining `isPlaying = true` indefinitely would accumulate stale energy after host activity ceased. Setting `150 ms` bounds worst-case overrun to at most ~1 LUFS sub-block (`0.1 s`), negligible on $\ge 3\text{ s}$ programs while preventing ghost accumulation.

#### Explicit Worker-Local State Machine: `PlayheadValidityState`
- `Unknown` (initial state after `prepare()` / `reset()` / sample-rate change): no valid snapshot received yet (`hasValid = false`).
- `Valid`: fresh snapshot just read (`tryReadLatestPlayhead` succeeded within 4 tries); `lastValidPlayhead_ = ph`, `lastValidSteadyNs_ = steadyNowNs()`.
- `ContendedGrace`: 4 retries failed on current tick, `hasValid == true`, and `(nowNs - lastValidSteadyNs_) <= T_stale_max` (`150 ms`). Wait: if the audio ring **also drained zero new samples** AND `(nowNs - lastAudioProgressNs_) > T_stale_max`, host callbacks have stopped $\to$ transition immediately to `Expired`.
- `Expired`: `(nowNs - lastValidSteadyNs_) > T_stale_max` without a successful read. Effective policy: treat `isPlaying = false` for `I`/`LRA` accumulation (halt new accumulation without resetting prior `I`/`LRA` totals!), while keeping `M`/`S` active only if fresh audio samples were actually drained.

#### Exact Behavior Across the 10 Mandatory Cases

| # | Scenario | Exact Policy & Behavior | Prevents |
|---|---|---|---|
| **1** | **4 read attempts fail (`tryReadLatestPlayhead` returns `false` × 4)** | If `hasValid && (nowNs - lastValidSteadyNs_) <= 150 ms`: enter `ContendedGrace`, reuse `lastValidPlayhead_` for this tick (`isPlaying` preserved). If `> 150 ms` or `!hasValid`: enter `Expired`/`Unknown`, force effective `isPlaying = false` for `I`/`LRA`. | Avoids passing zeroed `PlayheadSnapshot{}` (`false` pause) AND avoids unbounded stale reuse. |
| **2** | **No valid snapshot received yet (`Unknown`, e.g. startup before 1st audio block)** | Effective `isPlaying = false`, `dawTimeValid = false`. Do NOT accumulate `I`/`LRA`. Still compute `M`/`S` if any audio samples were drained. Never invent `isPlaying = true`. | Prevents pre-playback startup garbage from entering `I`/`LRA`. |
| **3** | **Maximum duration stale snapshot may be used** | **`150 ms`** (`2 x kFeatureInterval` + margin, measured via monotonic `steady_clock` since last successful `tryReadLatestPlayhead`). Immediately transitions to `Expired` at `> 150 ms`. | Eliminates indefinite `isPlaying = true` retention. |
| **4** | **Transport just stopped (`isPlaying: true -> false`)** | Audio callback receives `isPlaying = false` on that exact `processBlock` and writes it via `updatePlayheadLockFree`. On read, state updates immediately to `Valid` with `isPlaying = false`: freeze `I`/`LRA` histograms immediately, **preserve** accumulated `I`/`LRA` values, and flush/clear partial `100 ms` sub-block + `400 ms`/`3 s` sliding ring so stopping decay tails don't bleed into the next start! | Zero post-stop `I`/`LRA` accumulation; zero data wipe on pause. |
| **5** | **Transport just started (`isPlaying: false -> true`)** | Immediately transitions to `Valid` with `isPlaying = true`; partial LUFS step/sliding ring starts clean from current playback audio; histograms resume appending `400 ms` / `3 s` blocks seamlessly. | Clean boundary start without pre-stop residual energy. |
| **6** | **Project change / DAW closes & opens another project** | Host calls `releaseResources()` + `prepareToPlay()` (and/or creates new processor instance). `prepare()`/`reset()` zeroes `analyzer_`, resets `lastValidPlayhead_ = {}` and `state = Unknown`, isolating projects 100%. | Zero cross-project LUFS/LRA bleed. |
| **7** | **Transport discontinuity (loop wrap, punched drop, SPSC ring overflow `droppedAudioSamples` delta > 0)** | On `droppedAudioSamples` delta $> 0$ OR non-monotonic `dawTimeSec` jump (`|dawTime - expectedDawTime| > 2 * T_block` while `dawTimeValid` & `isPlaying`): set `kAudioDiscontinuity`, reset True Peak FIR delay lines and partial `100 ms` / `400 ms` / `3 s` sliding LUFS windows, **preserve** `I`/`LRA` histograms and `lastValidPlayhead_` (`Valid`). | Prevents bogus interpolation/gating spikes across jumps while preserving cumulative session `I`/`LRA`. |
| **8** | **Seek / Timeline scrub while stopped or playing** | Treated identically to transport discontinuity (#7): if `dawTimeValid` jumps (`< 0` delta or forward jump $> 250\text{ ms}$ beyond drained sample duration), reset sliding $M/S$ / partial $100\text{ ms}$ step + True Peak FIR delay lines; if `isPlaying == false` (scrub paused), `I`/`LRA` stay frozen; if `isPlaying == true`, `I`/`LRA` preserve prior history without blending pre-seek and post-seek blocks inside one `400 ms`/`3 s` window. | Prevents corrupted `400 ms` / `3 s` splice blocks across timeline seeks. |
| **9** | **Sample rate change (`prepare()` with new `sampleRate`)** | Full `DspAnalysisEngine::prepare()` reconfiguration (`N_fft`, K-weighting, S3 decimation/BPF, True Peak delay lines) + reset `lastValidPlayhead_` to `Unknown` (and reset LUFS/LRA accumulators unless explicit cross-rate continuity is added later, because sample-grid timebases change). | Prevents cross-rate filter/block corruption. |
| **10** | **Explicit `reset()` (runtime `release()` or user meter reset)** | Clears `ring_`, `analyzer_`, `I`/`LRA` histograms, `lastValidPlayhead_ = {}`, `lastValidSteadyNs_ = 0`, `state = Unknown`. | Clean deterministic reset. |
