# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT (REV 3.2)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_2`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Previous Revision:** `MD-PHASE-0.4.1-AUDIT-REV3_1` (REV 3.1)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

### Epistemic Classification Legend
- **[Verified by Source Inspection]** — Observed directly in baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea` source files.
- **[Mathematically Established]** — Proven from C++20 memory model (`[atomics.order]`) or numerical calculation.
- **[Specification Proposal (Not Implemented)]** — Target Phase 0.4.1 design; NOT present in Phase 0.3.3.
- **[Not Yet Validated]** — Requires C++ compilation, TSan/unit tests, or native macOS/Logic Pro 11 execution.

---

## 1. Established Baseline & Preserved Decisions (`OD-1` .. `OD-6`) **[Verified by Source Inspection]**

Baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea` remains 100% intact across all C++/header/CMake/script/test files. Preserved decisions:
- `OD-1`: `I` + `LRA` (and `M` + `S`) on both `TrackRuntime` and `MasterRuntime`.
- `OD-2`: `I` + `LRA` accumulate ONLY when `playhead.isPlaying && !isBypassed`; `M` + `S` live whenever audio flows.
- `OD-3`: S3 Hybrid spectral architecture (rate-scaled STFT `2048/4096/8192` + decimated 6th-order Butterworth LF bank `25..160 Hz`).
- `OD-4`: `Protocol.hpp` V1 (`112 B` `TrackFeaturePayloadV1`) untouched in Phase 0.4.1; V2 deferred to Phase 0.4.2.
- `OD-5`: Uniform 4x True Peak oversampling across all 6 sample rates (`44.1..192 kHz`).
- `OD-6`: Exact BS.1770-4 Tables 1–2 K-weighting @ `48 kHz`; analytical bilinear (`b2 = [1, -2, 1]`) @ `44.1, 88.2, 96, 176.4, 192 kHz`.

---

## 2. Issue B — Playhead Concurrency & Publication Freshness Audit

### 2.1 Verified Baseline Concurrency State (`c0a9423a8ff6865d288861754572b57a58e9fdea`) **[Verified by Source Inspection]**

Inspected files:
- `core/include/md/SpscAudioRingBuffer.hpp` (`lines 16–22, 42–50, 75–90, 112–162, 205–286`)
- `plugins/common/MixingDoctorPluginUtils.hpp` (`lines 16–44`)
- `plugins/track/TrackPluginProcessor.cpp` (`lines 65–113`) & `plugins/master/MasterPluginProcessor.cpp` (`lines 65–113`)
- `core/src/TrackRuntime.cpp` (`lines 502–577, 706–757, 917–943, 1055–1070`)
- `core/src/MasterRuntime.cpp` (`lines 212–282, 373–431`)

Baseline facts:
1. All 5 shared seqlock fields in `SpscAudioRingBuffer` (`playheadSeq_`, `playheadDawTimeBits_`, `playheadBpmBits_`, `playheadSteadyNs_`, `playheadFlags_`) are `std::atomic` with `is_always_lock_free` static assertions (`lines 42–47, 255–258`).
2. `updatePlayheadLockFree()` (`lines 260–270`) uses `seq_cst` stores; `tryReadLatestPlayhead()` (`lines 231–250`) uses `seq_cst` loads (`[atomics.order]/3–4`). No `PlayheadSnapshot` object is shared across threads.
3. `is_always_lock_free` guarantees per-atomic hardware lock freedom, NOT algorithmic wait freedom for the reader: `updatePlayheadLockFree()` is wait-free (`7` fixed atomic ops), whereas a single `tryReadLatestPlayhead()` call is wait-free to *return `bool`* (`6` ops) but NOT guaranteed to succeed if preempted by the writer. Bounded retry (`<= 4` attempts) bounds CPU time (`<= 24` atomic loads).
4. **Baseline `TrackRuntime.cpp:742` defect:** `(void)ring_.tryReadLatestPlayhead(ph);` discards `false` and forwards zeroed `PlayheadSnapshot{}` (`isPlaying = false`), causing false pauses under contention.
5. **Baseline `MasterRuntime.cpp:216, 232, 398–408` defect:** `MasterRuntime` ignores `bool /*isBypassed*/` and never reads playhead state at all, failing `OD-1` + `OD-2`.
6. **Verified baseline timestamp source:** `capturePlayhead()` (`MixingDoctorPluginUtils.hpp:26–44`) sets `snap.steadyTimestampNs = steadyNowNs()` (`line 28`) on **every** audio callback invocation (`processBlock` / `processBlockBypassed`, float & double), regardless of whether `playHead` is null or `dawTimeValid` is false. And `SpscAudioRingBuffer::pushBlock()` calls `updatePlayheadLockFree(playhead)` on every call (`lines 117, 130, 159`).

### 2.2 Critical Bug Identified in REV 3.1 (`MD-PHASE-0.4.1-AUDIT-REV3_1`)

REV 3.1 (`Section 2.5`) specified:
> `Valid`: fresh snapshot just read (`tryReadLatestPlayhead` succeeded within 4 tries); `lastValidPlayhead_ = ph`, **`lastValidSteadyNs_ = steadyNowNs()`**.

**Why REV 3.1's Freshness Logic Fails:**
When the DAW stops invoking `processBlock()` without calling `releaseResources()` (e.g., Logic Pro pauses audio engine, track freeze, host auto-bypass optimization, or unit-test producer stall while the last snapshot had `isPlaying = true`), `playheadSeq_` remains at an **even** number `2m`. On every subsequent worker tick (`15 ms` / `66 ms`), `tryReadLatestPlayhead(ph)` **continues returning `true`** while reading the exact same unchanged snapshot. Setting `lastValidSteadyNs_ = steadyNowNs()` (worker read clock!) refreshes the `150 ms` TTL forever—`ContendedGrace` and `Expired` are never reached, and `isPlaying = true` remains latched indefinitely!

### 2.3 Comparison of Publication Freshness Strategies **[Specification Proposal (Not Implemented)]**

| Criterion | **Strategy A: Anchor on Audio Callback `ph.steadyTimestampNs`** | **Strategy B: Audio `pubGen` / Seqlock Seq + `ph.steadyTimestampNs`** | **Strategy C: Block-Attached `BlockDescriptor` SPSC + Callback Timestamp** |
|---|---|---|---|
| **Freshness Anchor** | `ageNs = nowNs - ph.steadyTimestampNs` (never worker read time!). | Exact `(pubGen != lastPubGen_)` proves new publication + `ageNs = nowNs - lastAudioCallbackSteadyNs_`. | Consumed block stream proves audio callback flow + `steadyTimestampNs` bounds idle age when queue empty. |
| **Detects Stopped Audio Producer (`tryRead == true` on unchanged seqlock)** | **YES**, once `(nowNs - ph.steadyTimestampNs) > 150 ms`. | **YES**, detects unchanged `pubGen` on the very next tick AND enforces `(nowNs - lastAudioCallbackSteadyNs_) > 150 ms`. | **YES**, `0` drained blocks + `(nowNs - lastAudioCallbackSteadyNs_) > 150 ms` expires immediately at `150 ms`. |
| **Sensitivity to Large Host Buffers (`4096` @ `44.1 kHz` = `92.9 ms`)** | Safe (`150 ms > 92.9 ms`). | Safe (`150 ms > 92.9 ms`). | Safe (`150 ms > 92.9 ms`), plus active queued blocks carry exact per-block timestamps. |
| **Same-Timestamp / Mocked-Clock Ambiguity** | Vulnerable only if synthetic unit tests keep `steadyTimestampNs` constant across valid updates. | **Immune:** `pubGen` increments on every callback even if clock resolution coarsens. | **Immune:** `pubGen` + sample cursor advance strictly per `pushBlock`. |
| **Multi-Block Drain Transition Accuracy (Issue C)** | **NO** (latest snapshot only). | **NO** (latest snapshot only). | **YES** (exact sample-aligned boundary split). |
| **Audio-Thread Overhead** | `0` extra ops (`steadyNowNs()` already called). | `+1` monotonic counter increment (`playheadSeq_` already exists!). | `+1` compact SPSC descriptor write (`40 B`, lock-free, `0` alloc). |

**REV 3.2 Selected Architecture:** Combine **Strategy B + Strategy C**:
1. Every audio callback updates `pubGen` (monotonic `uint64_t`) and records `steadyTimestampNs` (`capturePlayhead()`).
2. Active audio flow uses the **SPSC `BlockDescriptor` Queue** (Section 3) so every sample drained carries its exact callback `(pubGen, steadyTimestampNs, isPlaying, dawTimeValid, isBypassed, dawTimeSec)`.
3. On idle/empty ticks (or if `tryReadLatestPlayhead` is used as idle fallback after `numSamples == 0`), staleness is evaluated **strictly** from `lastAudioCallbackSteadyNs_ = max(lastAudioCallbackSteadyNs_, ph.steadyTimestampNs)`:
   - **Rule:** Worker read time (`steadyNowNs()`) is **NEVER** stored as `lastAudioCallbackSteadyNs_`.
   - **Transition to `Valid`:** Occurs ONLY if `(pubGen > lastSeenPubGen_)` **AND** `(nowNs - ph.steadyTimestampNs <= 150 ms)` (clamping `nowNs < ph.steadyTimestampNs` to `0` against negligible cross-core clock jitter).
   - **Unchanged Snapshot (`pubGen == lastSeenPubGen_`):** Does NOT reset `lastAudioCallbackSteadyNs_`. If `(nowNs - lastAudioCallbackSteadyNs_) <= 150 ms`, remains `Valid`/`Grace`; as soon as `(nowNs - lastAudioCallbackSteadyNs_) > 150 ms`, transitions to `Expired` (`effective isPlaying = false`).
   - **Justification of `150 ms` TTL:** Exceeds maximum standard DAW audio buffer period (`4096 / 44100 = 92.9 ms`, `2048 / 44100 = 46.4 ms`), spans `2.27 x kFeatureInterval` (`66 ms`), and bounds post-stall overrun to `<= 1.5` LUFS `100 ms` sub-blocks (`0.15 s`).

### 2.4 Complete 13-Row Lifecycle & Transport Freshness Matrix **[Specification Proposal (Not Implemented)]**

| # | Scenario | Exact Policy & Worker State Transition | Prevents |
|---|---|---|---|
| **1** | **`4` consecutive seqlock read failures within `150 ms`** | Worker caps retries at `4`; if `hasValid && (nowNs - lastAudioCallbackSteadyNs_) <= 150 ms`, enters `ContendedGrace` and retains `lastValidPlayhead_`; if `> 150 ms` or `!hasValid`, enters `Expired`/`Unknown` (`isPlaying = false`). | Spurious pauses on micro-contention (`OD-2`). |
| **2** | **Audio thread stopped / stalled while seqlock remains even & valid (`isPlaying` was `true`)** | `tryReadLatestPlayhead` returns `true` with `pubGen == lastSeenPubGen_` and stale `ph.steadyTimestampNs`. `lastAudioCallbackSteadyNs_` is **NOT** updated. At `(nowNs - lastAudioCallbackSteadyNs_) > 150 ms`, state flips to `Expired`, halting `I`/`LRA` while preserving accumulated totals. | **Fixes REV 3.1 infinite TTL reset bug.** |
| **3** | **DAW startup before any audio block (`Unknown`)** | Initial state after `prepare()`/`reset()`: `hasValid = false`, `effectiveIsPlaying = false`, `dawTimeValid = false`. Zero `I`/`LRA` accumulation; `M`/`S` only active if samples exist. | Pre-playback garbage entering `I`/`LRA`. |
| **4** | **Maximum stale grace TTL (`150 ms`)** | Hard upper bound `(nowNs - lastAudioCallbackSteadyNs_) <= 150,000,000 ns`. At `> 150 ms`, unconditional transition to `Expired` (`isPlaying = false`). | Unbounded stale `isPlaying = true` leakage. |
| **5** | **Playback Stop (`isPlaying: true -> false`)** | Audio callback emits `BlockDescriptor` with `isPlaying = false`. Worker processes pre-stop blocks under `true`, hits boundary, immediately flushes partial `100 ms`/`400 ms`/`3 s` LUFS sliding windows, freezes & preserves `I`/`LRA` totals. | Stop tail bleed & history wipe on pause. |
| **6** | **Playback Start (`isPlaying: false -> true`)** | Audio callback emits `BlockDescriptor` with `isPlaying = true`. Worker flushes pre-start sliding windows at boundary, transitions cleanly to `Valid` (`isPlaying = true`), begins fresh `100 ms` accumulation. | Pre-start audio contamination (`OD-2`). |
| **7** | **Project Close / Reopen** | `releaseResources()` + `prepareToPlay()` calls `release()`/`prepare()`, resetting `analyzer_`, `BlockDescriptor` queue, `lastSeenPubGen_ = 0`, `lastAudioCallbackSteadyNs_ = 0`, `state = Unknown`. | Cross-session `I`/`LRA` carryover. |
| **8** | **Project Switch (two consecutive projects)** | Host destroys/re-prepares plugin instances; `prepare()`/`reset()` zeroes all DSP states, ring buffers, descriptors, and `PlayheadValidityState`. | Cross-project loudness leakage. |
| **9** | **Loop Wrap (`dawTimeSec` backward jump at loop boundary)** | Detected at the exact `BlockDescriptor` boundary (`dawTimeSec < prevEndDawTimeSec - eps` while `dawTimeValid && isPlaying`): sets `kAudioDiscontinuity`, resets True Peak FIR delay lines and partial `100 ms`/`400 ms`/`3 s` LUFS sliding windows, **preserves** `I`/`LRA` histograms across clean loop repeats. | Splice-boundary transient spikes / corrupted `400 ms` blocks. |
| **10** | **Seek / Timeline Scrub (`dawTimeSec` forward/backward jump)** | Any discontinuity `|currDawTime - expectedDawTime| > 0.250 s` (when both `dawTimeValid`) resets True Peak FIR delay lines + partial LUFS sliding windows at exact block boundary; `I`/`LRA` stay frozen if paused (`!isPlaying`) or preserve history without splicing pre/post-seek windows if playing. | Blending discontinuous audio regions in `400 ms`/`3 s` windows. |
| **11** | **Ring Overflow / Dropped Audio (`droppedAudioSamples` delta `> 0`)** | Audio producer marks `pendingDiscontinuity_ = true` on drop; next accepted `BlockDescriptor` sets `kDiscontinuityBeforeBlock`. Worker resets TP FIR + partial sliding LUFS windows at that exact sample position while preserving `I`/`LRA` histograms. | Corrupted derivative/FIR state across missing audio. |
| **12** | **Sample Rate Change (`prepare(newFs, ...)`) & Explicit `reset()`** | Reallocates audio + descriptor rings, reconfigures `DspAnalysisEngine`, resets `PlayheadValidityState = Unknown`, `lastSeenPubGen_ = 0`, `lastAudioCallbackSteadyNs_ = 0`. | Cross-rate filter / window corruption. |
| **13** | **Plugin Bypass & Reactivation (`processBlockBypassed` $\leftrightarrow$ `processBlock`)** | Exact per-block `isBypassed` flag in `BlockDescriptor` triggers clean `OD-2` boundary split on both `TrackRuntime` and `MasterRuntime`: entering bypass flushes partial LUFS sliding windows and halts `I`/`LRA` (keeping `M`/`S` pass-through live); leaving bypass resumes clean `100 ms` accumulation. | Bypassed audio entering `I`/`LRA` or non-bypassed audio lost in same drain pass. |

---

## 3. Issue C — Audio Block, Playhead & Bypass Association Architecture

### 3.1 Verified Baseline Gap (`TrackRuntime.cpp` & `MasterRuntime.cpp`) **[Verified by Source Inspection]**

1. **`TrackRuntime.cpp:507, 526, 716–745, 935`:**
   - `tapAudioFloat()` / `tapAudioDouble()` write `isBypassed_.store(isBypassed, relaxed)` asynchronously and push samples to `ring_`.
   - `workerLoop()` drains **all** available blocks (`lines 716–724`) into `analyzer_.pushSamples()` in `2048`-sample chunks without per-block metadata.
   - Only **after** the entire drain loop finishes does `workerLoop()` read `ring_.tryReadLatestPlayhead(ph)` (`line 742`) once and `isBypassed_.load(relaxed)` inside `sendFeatureFrame()` (`line 935`).
2. **`MasterRuntime.cpp:216, 232, 376–384, 398–408`:**
   - `MasterRuntime` does not store `isBypassed` at all (`bool /*isBypassed*/`) and never reads playhead state.
3. **Failure Mode Under Multi-Block Drain:**
   At `66 ms` feature cadence (or under thread scheduling jitter), one `workerLoop()` pass regularly drains `2..100+` host callbacks (`e.g., 32..512` frames each). If transport (`isPlaying`), bypass (`isBypassed`), or timeline (`dawTimeSec` seek/loop) flips mid-queue, baseline `TrackRuntime` retroactively applies the *final* post-drain state to *all* earlier drained audio blocks—violating `OD-2` and corrupting `400 ms`/`3 s` boundary blocks.

### 3.2 Evaluation of Three Deterministic Association Strategies **[Specification Proposal (Not Implemented)]**

| Dimension | **Strategy 1: Inline Metadata Embedded in Audio Ring** | **Strategy 2: Fixed-Size Lock-Free SPSC `BlockDescriptor` Queue Synchronized by Sample Cursor** *(Selected)* | **Strategy 3: Coalesced SPSC Transition-Event Log + Seqlock** |
|---|---|---|---|
| **1. Memory Layout** | Mixes control headers + variable PCM padding inside `buffers_[ch]`. | Unchanged planar `float` `buffers_[ch]` + parallel contiguous power-of-2 array `std::vector<BlockDescriptor>` (`40 B/slot`). | Unchanged planar PCM + `256`-slot transition queue (`40 B/slot`) + seqlock. |
| **2. RAM Footprint (per stereo instance)** | `0 B` extra buffer, but breaks `pow2` frame capacity unless over-allocated. | `@44.1/48k` (`4096` slots): **`160 KiB`**; `@88.2/96k` (`8192`): **`320 KiB`**; `@176.4/192k` (`16384`): **`640 KiB`**. (`64` tracks @ `48k` = `10 MiB`, `@192k` = `40 MiB` — or `4096` slots with coalescing = `10 MiB` @ all rates). | **`10 KiB`** (`256` slots; `64` tracks = `640 KiB`). |
| **3. Audio-Thread Heap / Lock Safety** | Zero alloc, zero lock. | **Zero alloc, zero lock, wait-free bounded write (`1` slot write + `1` release store).** | Zero alloc, zero lock, wait-free write when unchanged. |
| **4. Audio-Thread CPU Overhead** | Variable framing + alignment branches in `memcpy`. | `~40 B` sequential copy + `1` atomic `release` store (`< 5 ns`). | Branch comparison + conditional write + seqlock store. |
| **5. Worker Drain Complexity** | Complex partial-frame parsing & unaligned reads. | **Simple cursor loop:** `toPop = min(kDrainChunk, nextDescriptorRemaining)`. | Must merge transition cursor with continuous seqlock timeline checks. |
| **6. Multi-Block Transition Accuracy** | Exact. | **Exact** (1:1 per-callback descriptor bound to `[startSamplePos, endSamplePos)`). | Exact for state flips; weaker for continuous per-block `dawTimeSec` drift/scrub detection. |
| **7. Overflow / Drop Handling** | Header/PCM desync risk if partial write fails. | Atomic admission check: audio ring AND descriptor ring checked **before** writing either; if either full, drop newest + set `pendingDiscontinuity_`. **Zero desync possible.** | If transition queue fills during rapid automation, must degrade to coarse discontinuity flag. |
| **8. `tapAudioDouble()` 512-Chunking Compatibility** | Awkward chunking headers. | Clean: emits 1 descriptor covering full `numSamples` (with `pendingDiscontinuity_` on chunk 0 only) OR 1 per chunk with incremented `startSamplePos`. | Clean if emitted once per `tapAudioDouble` invocation. |
| **9. `0`-Sample & Null-Audio Callbacks** | Cannot write `0`-sample frame cleanly without marker. | `0`-sample callback skips descriptor ring and updates latest seqlock (`pubGen`, `steadyTimestampNs`, `isPlaying`, `isBypassed`), keeping idle freshness live! | Updates seqlock directly. |
| **10. Verification & Determinism** | Hardest to unit-test (`memcpy` framing). | **Trivial invariant:** `sum(consumed descriptor.numSamples) == audioRing.readPos_`. | Requires dual-source state reconstruction tests. |
| **11. Impact on Phase 0.3.3 Validated Ring** | High refactor of `SpscAudioRingBuffer` PCM layout. | **Zero change to PCM layout/logic**; additive lock-free SPSC metadata ring. | Low, but higher worker state complexity. |

**REV 3.2 Engineering Choice:** **Strategy 2 (SPSC `BlockDescriptor` Queue with Identical-State Coalescing Option + Latest Seqlock Fallback for `0`-sample / idle calls)**.
Note on RAM optimization: sizing `BlockDescriptor` capacity to **`4096` slots (`160 KiB`)** while allowing same-state sequential coalescing (coalesce into the *tail* only? NO—tail slot may concurrently be read by consumer once committed! Instead: keep non-coalesced `16384` slots `@ 176.4/192 kHz` = `640 KiB`, or `8192` slots = `320 KiB` across all rates since `44.1..192 kHz` `2 s` ring @ `64`-sample block = `6000` blocks -> `8192` slots suffices for `2.0 s` down to `24` samples @ `96k` and `64` samples @ `192k`; **`16384` slots at `176.4/192 kHz` (`640 KiB`)** guarantees descriptor exhaustion cannot occur even at `32`-sample buffers for the full `2 s` ring!). Let's explicitly specify rate-scaled `4096 / 8192 / 16384` slots (`160 / 320 / 640 KiB`) so audio ring and descriptor ring share identical worst-case `2 s` buffering down to `32` samples/block!

### 3.3 Exact `BlockDescriptor` Layout & Admission Protocol **[Specification Proposal (Not Implemented)]**

```cpp
namespace md {
namespace BlockMetaFlags {
    inline constexpr uint8_t kIsPlaying                 = 1u << 0;
    inline constexpr uint8_t kDawTimeValid              = 1u << 1;
    inline constexpr uint8_t kIsBypassed                = 1u << 2;
    inline constexpr uint8_t kDiscontinuityBeforeBlock  = 1u << 3;
}

struct BlockDescriptor { // 40 bytes, trivially copyable
    uint64_t startSamplePos = 0;     // Monotonic SPSC writePos_ at block start
    uint64_t pubGen = 0;             // Monotonic audio callback generation
    uint64_t steadyTimestampNs = 0;  // capturePlayhead() steady_clock timestamp
    double   dawTimeSec = 0.0;       // Host timeline position at block start
    uint32_t numSamples = 0;         // Frames written to audio ring for this block
    uint8_t  flags = 0;              // BlockMetaFlags bitmask
    uint8_t  reserved[3]{};
};
static_assert(sizeof(BlockDescriptor) == 40);
static_assert(std::is_trivially_copyable_v<BlockDescriptor>);
}
```

#### Atomic Admission & Edge-Case Rules (Single Producer Audio Thread, Single Consumer Worker)
1. **`numSamples == 0`:** Do NOT push to `BlockDescriptor` ring; clear nothing; update `latestPlayhead_` seqlock (`pubGen`, `steadyTimestampNs`, `isPlaying`, `dawTimeValid`, `isBypassed`) so idle transport changes (`play -> stop` with 0 frames) remain observable within `<= 150 ms`.
2. **Overflow / Drop (Audio Space OR Metadata Space Insufficient):**
   - Check BOTH `audioFree >= numSamples` AND `metaFree >= 1` **before** mutating `buffers_` or `metaRing_`.
   - If either is insufficient: increment `droppedSamples_ += numSamples`, set audio-thread-local `pendingDiscontinuity_ = true`, update `latestPlayhead_` seqlock, and return `false` (`0` partial audio written, `0` descriptor written — **strictly preserves `startSamplePos + numSamples` lockstep invariant!**).
3. **Normal Admission (`numSamples > 0`):**
   - Write planar PCM into `buffers_[ch]`.
   - Populate `BlockDescriptor`: `startSamplePos = w`, `pubGen = ++audioPubGen_`, `steadyTimestampNs = playhead.steadyTimestampNs`, `dawTimeSec = playhead.dawTimeSec`, `numSamples`, `flags = ... | (pendingDiscontinuity_ ? kDiscontinuityBeforeBlock : 0)`. Clear `pendingDiscontinuity_ = false`.
   - Store descriptor into `metaRing_[metaW & metaMask_]`, then `metaWriteIdx_.store(metaW + 1, release)` **followed by** `writePos_.store(w + numSamples, release)`, and update `latestPlayhead_` seqlock.
   - *(Ordering Proof: Worker loads `writePos_(acquire)` and `metaWriteIdx_(acquire)`; any audio frame visible via `writePos_` already has its matching `BlockDescriptor` committed via `metaWriteIdx_` because `metaWriteIdx_` is released strictly before `writePos_` in producer program order!)*
4. **Partial Drain (`kDrainChunkFrames = 2048` vs Large Host Block `e.g. 4096`):**
   - Worker maintains cursor `currentDesc_` and `currentDescRemaining_`.
   - Each drain step pops `toPop = min({available, kDrainChunkFrames, currentDescRemaining_})`. Only when `currentDescRemaining_` reaches `0` does the worker advance `metaReadIdx_` (`release`) and peek the next descriptor. Thus a `4096`-sample host block drained in two `2048`-sample chunks applies the identical `BlockDescriptor` metadata to both halves without re-popping or splitting state falsely!
5. **`tapAudioDouble()` (`512`-sample chunking):**
   - Check total audio space `>= numSamples` and `metaFree >= ceil(numSamples / 512)` (or push `numSamples` in 512-sample float chunks using one shared `pubGen`, setting `kDiscontinuityBeforeBlock` ONLY on chunk `0`, and advancing `dawTimeSec` by `offset / sampleRate` per chunk if `dawTimeValid` so intra-block `512`-chunk boundaries never look like a timeline jump!).
6. **`MasterRuntime` Alignment (`OD-1` + `OD-2`):**
   - `MasterRuntime` uses the exact same `SpscAudioRingBuffer` + `BlockDescriptor` queue + `DspAnalysisEngine::pushSamplesBlock()` gate logic, fixing `MasterRuntime.cpp:216, 232` (`isBypassed` currently ignored) and `398–408` (playhead never read).
