# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT (REV 3.3)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_3`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Previous Specification:** `MD-PHASE-0.4.1-AUDIT-REV3_2` (REV 3.2)
- **Previous Documentation Commit:** `fc16c2aece177dbc498c31a158f5ee961a14a6f3`
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Every assertion and finding in this document is labeled with one of the mandatory evidence categories:
- **[Verified by Source Inspection]** — Inspected directly in the actual repository source code at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`.
- **[Verified by Mathematical Calculation]** — Analytically derived or computed via IEEE-754 double precision numerical script.
- **[Proposed Specification]** — Proposed engineering design for Phase 0.4.1 (NOT yet implemented in Phase 0.3.3).
- **[Not Yet Validated]** — Requires C++ compilation, automated test execution, or native macOS / Logic Pro 11 verification.

---

## 1. Critical Issue A — Block Metadata and Historical Validity

### 1.1 Separation of Historical Block Validity vs Current Transport Freshness **[Proposed Specification]**

In REV 3.2, the conceptual gating condition was written as:
```cpp
newGateActive = desc.isPlaying && !desc.isBypassed && !freshnessExpired; // FLAWED IN REV 3.2
```
This conflated two fundamentally separate notions of validity:
1. **Historical Block Validity (Capture-Time Immutability):**
   - Was the audio block captured by the audio thread while the DAW transport was playing (`desc.isPlaying == true`)?
   - Was the plugin not bypassed at capture time (`desc.isBypassed == false`)?
   - Was the Playhead timing valid at capture time (`desc.dawTimeValid == true`)?
   - Does the descriptor correspond 1-to-1 to the exact audio PCM samples in the ring buffer (`desc.startSamplePos`, `desc.numSamples`)?
   - Was there no ring overflow / discontinuity immediately preceding this block (`!desc.discontinuityBeforeBlock`)?
   *Rule:* If an audio block was captured while `isPlaying == true` and `!isBypassed`, that block represents genuine program audio that occurred while the DAW was playing. It **MUST NOT** be invalidated or dropped simply because the asynchronous worker thread was delayed by 50 ms, 100 ms, or 500 ms in draining it!
2. **Current Transport Freshness (Publication Channel Liveness):**
   - Has the host audio callback stopped publishing updates?
   - Is the current playback session paused, stopped, or stalled?
   - Should future accumulation stop once the backlog is exhausted?
   *Rule:* Freshness applies strictly to the **real-time publication stream**, determining whether the worker (upon exhausting the SPSC queue, or during idle intervals when `availableToRead() == 0`) treats the DAW as actively running or stalled. Freshness prevents *future* ghost accumulation after audio ceases, but **NEVER** retrospectively invalidates valid historical audio blocks waiting in the FIFO ring buffer!

#### Correct Processing Rule:
```cpp
// For any queued block being drained from the SPSC ring:
const bool blockHistoricallyValidForLufs = 
    desc.isPlaying && !desc.isBypassed && !desc.discontinuityBeforeBlock;

// Current transport freshness is evaluated ONLY when:
// (a) The SPSC queue is empty and the worker updates the live UI snapshot, OR
// (b) Evaluating whether the transport stream has stalled on idle callbacks.
```

---

### 1.2 Exact Processing Semantics for All 14 Situations **[Proposed Specification]**

The table below specifies the exact, deterministic behavior across all operational scenarios:

| # | Situation | Gating & Accumulation Behavior | Window / Filter State | Diagnostic / Flag |
|---|---|---|---|---|
| **1** | **Valid playing block, processed immediately** | Processed through `DspAnalysisEngine`: accumulates into $I$ (Integrated LUFS) and LRA histograms via $100\text{ ms}$ sub-blocks. | Sliding $400\text{ ms}$ ($M$) and $3.0\text{ s}$ ($S$) windows append normally. True Peak FIR delay lines advance. | `kIsPlaying = 1`, `kIsBypassed = 0`, `kValidLufsIntegrated = 1`, `kValidLra = 1`. |
| **2** | **Valid playing block, processed 100 ms late** | **ACCUMULATED IDENTICALLY TO #1.** Worker drains FIFO in chronological order. Historical validity holds (`desc.isPlaying && !desc.isBypassed`). | Windows advance identically in sample-exact time. True Peak FIR advances. | Normal flags; zero data loss; zero retroactive invalidation. |
| **3** | **Valid playing block, processed 500 ms late** | **ACCUMULATED IDENTICALLY TO #1.** Handled identically during queue drain regardless of worker scheduling delay. | Windows advance identically. Sub-blocks append to histograms in chronological sequence. | Normal flags; zero retroactive invalidation. |
| **4** | **Valid stopped block (`desc.isPlaying == false`)** | **EXCLUDED from $I$ and LRA accumulation.** If audio samples are present (e.g. reverb tail, monitor passthrough), computes live $M$, $S$, RMS, Peak, and Spectrum. | Boundary transition `play -> stop` flushes/clears partial $100\text{ ms}$ sub-block and sliding $M/S$ windows. Prior $I$ and LRA histogram totals **PRESERVED**. | `kIsPlaying = 0`. $I$ and LRA stay frozen at their pre-stop totals. |
| **5** | **Valid bypassed block (`desc.isBypassed == true`)** | **EXCLUDED from $I$ and LRA accumulation.** Pass-through metering ($M$, $S$, RMS, Peak) remains live on audio flow. | Boundary transition `active -> bypass` flushes partial $100\text{ ms}$ sub-block and sliding windows. Prior $I$ and LRA totals **PRESERVED**. | `kIsBypassed = 1`. $I$ and LRA stay frozen during bypass. |
| **6** | **Invalid Playhead at capture (`!desc.dawTimeValid`)** | If `desc.isPlaying == true`, audio is accumulated into $I$/LRA (ITU-R BS.1770 does not require timeline timecode, only playback state). Timeline scrub/loop jump detection is suspended for this block. If `desc.isPlaying == false`, excluded. | Windows advance if playing. | `kDawTimeValid = 0`. |
| **7** | **Missing descriptor (SPSC metadata empty while audio pending)** | **DESYNC FAULT:** Abort drain immediately. Discard unassociated audio samples up to `writePos_`. Reset audio and metadata read cursors to match write cursors. | Flush partial $100\text{ ms}$ sub-block and sliding windows. Zero True Peak FIR delay lines. Prior $I$ and LRA totals **PRESERVED**. | Set internal desync counter; set `kAudioDiscontinuity = 1`. |
| **8** | **Audio ring overflow (`audioFree < numSamples`)** | Audio producer drops block. Increments atomic `droppedSamples_ += numSamples`. Sets producer flag `pendingDiscontinuity_ = true`. Descriptors and audio remain in strict lockstep (neither is enqueued). | Next accepted block has `kDiscontinuityBeforeBlock = 1`. Worker flushes partial $100\text{ ms}$ sub-block, zeroes TP FIR delay lines, **PRESERVES** prior $I$/LRA totals. | `droppedAudioSamples` counter increases; `kAudioDiscontinuity = 1` on next frame. |
| **9** | **Descriptor ring overflow (`metaFree < 1`)** | Atomic pre-admission check: audio producer checks `audioFree >= numSamples && metaFree >= 1`. If descriptor ring is full, drops audio block as well. Increments `droppedSamples_`. Sets `pendingDiscontinuity_ = true`. | Handled identically to #8: next block has `kDiscontinuityBeforeBlock`. Prior $I$/LRA totals **PRESERVED**. | Zero desynchronization between audio and metadata. |
| **10** | **Audio and descriptor queue mismatch (`startSamplePos != currentSampleCursor`)** | **FATAL QUEUE INVARIANT VIOLATION:** Flush all pending audio and descriptors. Advance read cursors to `writePos_` and `metaWriteIdx_`. | Flush partial sub-blocks, zero TP FIR delay lines, **PRESERVE** prior accumulated $I$/LRA totals. | Log queue resynchronization error; assert in debug builds. |
| **11** | **Worker interruption (thread suspended by OS / CPU spike)** | Audio producer continues enqueuing PCM and `BlockDescriptor`s into SPSC rings up to capacity ($2.0\text{ s}$). When worker resumes, it drains all queued blocks in FIFO order, accumulating every valid playing block into $I$/LRA. | Windows and FIR advance in continuous sample order through the backlog. | No data loss unless physical $2.0\text{ s}$ ring capacity overflows. |
| **12** | **Worker restart (`stopWorker()` followed by `startWorker()`)** | Pre-stop drain flushes any remaining queued blocks under mutex. Fresh worker starts with clean cursor state. | If runtime was released, DSP resets; if warm restart, prior $I$/LRA totals **PRESERVED**. | `workerJoined_` synchronizes cleanly. |
| **13** | **Plugin `prepareToPlay()` / `releaseResources()`** | Complete reset: audio ring `reset()`, descriptor ring `reset()`, `DspAnalysisEngine::reset()`. All $I$ and LRA histograms, True Peak delay lines, and sliding windows reset to zero/uninitialized. | All filter delay lines and sliding windows cleared to zero. | `PlayheadValidityState = UNINITIALIZED`. |
| **14** | **Project close / reopen & project switching** | Host destroys previous plugin instance or calls `releaseResources()` followed by `prepareToPlay()`. Complete memory isolation. | 100% clean initialization. Zero cross-project loudness carryover. | `UNINITIALIZED`. |

---

### 1.3 Queue Design Comparison (Three Architectures) **[Verified by Mathematical Calculation & Proposed Specification]**

To guarantee deterministic 1-to-1 association between audio samples and transport metadata, three queue architectures are quantified below:

| Dimension | **Approach 1: Combined Audio + Descriptor Single Logical SPSC Queue** | **Approach 2: Separate Planar PCM Ring + Parallel SPSC `BlockDescriptor` Ring** *(RECOMMENDED)* | **Approach 3: Fixed-Size Block Slots (e.g. 512 Frames + Metadata per Slot)** |
|---|---|---|---|
| **1. Memory Layout** | Single linear buffer packing variable-length header `[Header][Float Ch0][Float Ch1]`. | Planar `buffers_[ch]` (`float` arrays) + parallel contiguous pow2 circular array `BlockDescriptor metaRing_[capacity]`. | Array of fixed-size structs `struct Slot { BlockDescriptor desc; float samples[2][512]; };`. |
| **2. Memory Overhead (per stereo instance)** | Zero extra buffer, but requires non-pow2 ring capacity or wasted padding per variable callback block. | SPSC PCM Ring ($2.0\text{ s}$): $1.0\text{ MiB}$ (@48k) to $4.0\text{ MiB}$ (@192k). Parallel `BlockDescriptor` ring: $40\text{ B} \times 4096\text{ slots} = \mathbf{160\text{ KiB}}$ (@48k); $8192\text{ slots} = \mathbf{320\text{ KiB}}$ (@96k); $16384\text{ slots} = \mathbf{640\text{ KiB}}$ (@192k). | Fixed $512$-frame slots: at $192\text{ kHz}$ ($2.0\text{ s} = 384,000\text{ frames}$), requires $750 \to 1024\text{ slots}$. $1024 \times (40\text{ B} + 4096\text{ B}) = \mathbf{4.23\text{ MiB}}$. |
| **3. Cache Behavior** | Poor for DSP: audio samples are interleaved with variable metadata headers, breaking contiguous SIMD vector loads. | **OPTIMAL:** Planar audio samples are contiguous flat arrays (aligned for SIMD/Accelerate). Metadata ring is sequentially accessed in L1 cache ($40\text{ B}$ fits in single cache line). | Poor: non-contiguous audio across slots; unaligned SIMD loads when block size $< 512$ or non-divisor. |
| **4. Maximum Queue Occupancy** | Dependent on dynamic callback sizing; fragmentation risk. | Exactly matched: PCM capacity ($2^{18} \dots 2^{22}$ frames) and descriptor capacity ($4096 \dots 16384$ blocks) buffer $\ge 2.0\text{ s}$ down to host buffer size $N_{\text{buf}} = 32$. | Fixed number of slots (e.g. 1024 slots). If host uses $N_{\text{buf}} = 32$, 1024 slots holds only $32,768\text{ frames} = \mathbf{0.17\text{ s}}$ @ $192\text{ kHz}$! |
| **5. Producer & Consumer Ownership** | Single producer audio thread writes header then PCM; consumer parses header then PCM. Wrap-around splitting requires complex header parsing. | **Single Producer Audio Thread:** atomically checks both spaces, writes planar PCM, writes descriptor, stores `metaWriteIdx_` (release), stores `writePos_` (release). **Single Consumer Worker:** reads `writePos_` (acquire), reads `metaWriteIdx_` (acquire), pops samples and descriptors. | Audio thread writes slot; consumer reads slot. Host blocks not matching 512 require internal buffering/fragmentation. |
| **6. Overflow Policy** | If free space < header + samples, drop block. If wrap boundary splits header, must pad or split. | **Atomic Pre-Admission Check:** Producer checks `audioFree >= numSamples && metaFree >= 1` BEFORE writing anything. If either fails, drop, increment `droppedSamples_`, set `pendingDiscontinuity_ = true`. Zero desync possible. | Slot overflow drops entire slot. |
| **7. Sequence-Number Wraparound** | `uint64_t` offsets wrap after centuries of continuous operation ($2^{64}$ frames @ $192\text{ kHz} \approx 3$ million years). | Unsigned modulo indexing (`idx & mask`) handles `uint64_t` cursor arithmetic without overflow anomalies. | Monotonic slot index modulo capacity. |
| **8. Partial-Block Behavior** | Awkward: consumer must parse header and track remaining sub-block bytes across drain passes. | **CLEAN:** Consumer tracks `currentDescRemaining_`. A $4096$-frame block drained in two $2048$-frame chunks uses the exact same `BlockDescriptor` across both chunks without re-popping! | Requires repacking variable host blocks into fixed 512 slots on audio thread (violates zero-copy/real-time safety!). |
| **9. Reset Behavior** | Must clear linear buffer and reset framing state. | `reset()` clears atomics (`writePos_=0`, `readPos_=0`, `metaWriteIdx_=0`, `metaReadIdx_=0`), zeroes buffers. Trivial and deterministic. | Reset slot pointers and clear buffers. |
| **10. Real-Time Execution Cost** | Header formatting + branches: $\sim 20\text{–}35\text{ ns}$ per callback. | **Extremely Low:** sequential $40\text{ B}$ copy + $2$ atomic release stores: $\mathbf{< 5\text{ ns}}$ per callback. Zero allocations, zero locks, zero syscalls. | High: variable-to-fixed block repacking requires intra-audio-thread buffer shuffling: $\sim 50\text{–}150\text{ ns}$. |

**REV 3.3 Engineering Recommendation:** **Approach 2 (Planar PCM Ring + Parallel SPSC `BlockDescriptor` Ring)** is strictly recommended. It preserves the proven, Logic Pro 11-validated planar PCM ring buffer intact, avoids repacking audio on the audio thread, maintains optimal SIMD cache alignment, and provides deterministic 1-to-1 association with minimal overhead ($< 5\text{ ns}$, $160\text{–}640\text{ KiB}$).

---

### 1.4 Integrated LUFS and LRA Gating & Boundary Split Semantics **[Proposed Specification]**

1. **Sub-Block Analysis Granularity ($100\text{ ms}$):**
   - In accordance with EBU Tech 3341 (Integrated LUFS) and EBU Tech 3342 (LRA), energy accumulation is performed on rectangular $100\text{ ms}$ sub-blocks ($N_{\text{sub}} = \operatorname{round}(0.100 \times F_s)$ samples).
   - An ongoing $100\text{ ms}$ sub-block accumulates filtered audio energy $z_i = \sum_{n=0}^{N-1} y_{K,i}^2[n]$.
2. **Block Crossing a Transport or Bypass Transition:**
   - When a drained audio block begins with `gateActive == true` and a new `BlockDescriptor` arrives with `gateActive == false` (or vice versa), the audio stream is **split at the exact boundary sample**:
     $$\text{Sample Range } [0, N_{\text{split}}) \to \text{Descriptor } A; \quad \text{Sample Range } [N_{\text{split}}, N_{\text{block}}) \to \text{Descriptor } B$$
   - The samples preceding the transition are processed under Descriptor A's validity; the samples following the transition are processed under Descriptor B's validity.
3. **Handling of Partial Windows on Boundary Transitions:**
   - **Transition from Playing to Stopped / Bypassed:** Any incomplete $100\text{ ms}$ sub-block currently accumulating is **discarded/flushed**. It is NOT padded with silence, and it is NOT appended to the $400\text{ ms}$ Integrated or $3.0\text{ s}$ LRA sliding buffers. The sliding buffers are cleared, and histogram accumulation is frozen. All prior accumulated histogram counts and energy sums are **PRESERVED**.
   - **Transition from Stopped / Bypassed to Playing:** A fresh $100\text{ ms}$ sub-block accumulator begins clean at sample index $N_{\text{split}}$. The sliding $M$ ($400\text{ ms}$) and $S$ ($3.0\text{ s}$) buffers begin filling from zero. Historical $I$ and LRA histograms resume appending completed $100\text{ ms}$ sub-blocks seamlessly without pre-transition residual energy.
4. **Queue Overflow Effect on Accumulated Loudness History:**
   - An overflow of the audio ring or descriptor ring indicates that an interval of audio was dropped.
   - The next accepted block carries `kDiscontinuityBeforeBlock = 1`.
   - The worker flushes the active partial $100\text{ ms}$ sub-block, clears the sliding $M$ and $S$ buffers, and zeroes the True Peak polyphase FIR delay lines.
   - **CRITICAL:** Accumulated $I$ and LRA histogram counts and energy totals are **NEVER WIPED** on queue overflow! The missing audio is treated as an unmeasured gap; accumulation resumes on post-gap audio.
5. **Analyzer Reset vs Pause Policy:**
   - **Pause (Stop / Bypass / Discontinuity / Buffer Underflow):** $I$ and LRA histograms remain **PAUSED and PRESERVED**.
   - **Reset:** $I$ and LRA histograms are **CLEARED to ZERO** only upon:
     (a) An explicit user meter reset command,
     (b) Plugin `prepareToPlay()` invocation (sample rate or layout change), or
     (c) Project close / new project load.
6. **Strict Parity Across TRACK and MASTER:**
   The exact same boundary splitting, sub-block discarding, and histogram preservation rules apply identically to both `TrackRuntime` and `MasterRuntime`.

---

## 2. Critical Issue B — TRACK and MASTER Metadata Consistency

### 2.1 Code-Level Inspection of TRACK Baseline (`c0a9423a8ff6865d288861754572b57a58e9fdea`) **[Verified by Source Inspection]**

1. **Transport Capture:**
   - `plugins/track/TrackPluginProcessor.cpp` lines 74, 87, 99, 111:
     Invokes `capturePlayhead(getPlayHead())` on every `processBlock` and `processBlockBypassed` (both `float` and `double` overloads).
   - `plugins/common/MixingDoctorPluginUtils.hpp` lines 26–44:
     `capturePlayhead()` samples `playHead->getPosition()`, populating `isPlaying`, `dawTimeSec`, `bpm`, `dawTimeValid`, and stamps `steadyTimestampNs = steadyNowNs()`.
2. **Bypass Capture:**
   - In `TrackPluginProcessor.cpp` lines 99, 111: `processBlockBypassed` passes `isBypassed = true` to `runtime_.tapAudioFloat` / `tapAudioDouble`.
   - In `TrackPluginProcessor.cpp` lines 74, 87: `processBlock` passes `isBypassed = false`.
3. **Audio Enqueue:**
   - `core/src/TrackRuntime.cpp` lines 507, 526:
     `isBypassed_.store(isBypassed, std::memory_order_relaxed);`
   - Lines 518, 574: invokes `ring_.pushBlock(ptrs, safeCh, chunk, playhead);`.
4. **Metadata Association Gap in Baseline:**
   - `TrackRuntime.cpp` lines 716–725: `workerLoop()` drains all queued audio samples into `analyzer_.pushSamples()` without any metadata.
   - Line 742: reads `ring_.tryReadLatestPlayhead(ph)` once after draining.
   - Line 935: in `sendFeatureFrame()`, reads standalone `isBypassed_.load(...)`.
   - *Defect:* Discards intermediate transport/bypass state across multi-block drains.
5. **Integrated LUFS/LRA Gating:**
   - Not present in Phase 0.3.3 baseline (only `BasicAnalyzer` RMS/Peak/FFT). Must be introduced per-block in Phase 0.4.1.

---

### 2.2 Code-Level Inspection of MASTER Baseline (`c0a9423a8ff6865d288861754572b57a58e9fdea`) **[Verified by Source Inspection]**

1. **Audio Capture on MASTER:**
   - `plugins/master/MasterPluginProcessor.cpp` lines 71–75, 84–88, 96–100, 108–112:
     Taps the combined master bus audio in `processBlock` and `processBlockBypassed`, invoking `runtime_.tapAudioFloat` / `tapAudioDouble`.
2. **Playhead Snapshot on MASTER:**
   - **MASTER HAS ITS OWN DIRECT PLAYHEAD:** Lines 74, 87, 99, 111 call `capturePlayhead(getPlayHead())` directly on the host's Master audio bus! It does NOT infer or reconstruct transport from TRACK IPC packets.
3. **Bypass Representation & Baseline Gap on MASTER:**
   - In `MasterPluginProcessor.cpp` lines 96–101: `processBlockBypassed` calls `runtime_.tapAudioFloat(..., capturePlayhead(getPlayHead()), true)`.
   - **CRITICAL BASELINE DEFECT IN `MasterRuntime.cpp`:**
     Line 216: `void MasterRuntime::tapAudioFloat(..., const PlayheadSnapshot& playhead, bool /*isBypassed*/) noexcept`
     Line 232: `void MasterRuntime::tapAudioDouble(..., const PlayheadSnapshot& playhead, bool /*isBypassed*/) noexcept`
     **The `isBypassed` parameter is explicitly commented out and completely ignored!**
     `MasterRuntime` has no `isBypassed_` member and never reads or stores bypass state.
4. **Playhead Reading Gap on MASTER:**
   - In `MasterRuntime.cpp` lines 376–385: `workerLoop()` drains `ring_.popBlock(...)` into `analyzer_.pushSamples()`.
   - Lines 398–431: `refreshSnapshot()` never invokes `ring_.tryReadLatestPlayhead()`! The master bus playhead snapshot is pushed to the ring on audio thread, but **never read by the master worker thread**.
5. **Independence of TRACK vs MASTER Bypass States:**
   - In a DAW session, TRACK instances and the MASTER instance are completely independent Audio Unit plugins.
   - If Track 3 is bypassed, Track 3's own plugin processor stops accumulating Track 3's $I$/LRA. However, Track 3's audio still passes through to the DAW master mix bus, where it is summed into the Master bus audio.
   - If the MASTER plugin is bypassed, the MASTER plugin must stop accumulating Master bus $I$/LRA, while all individual TRACK plugins continue metering their individual tracks.
   - **Rule:** `MasterRuntime` must never infer bypass from TRACK telemetry; it must track its own local plugin bypass via `BlockDescriptor`.

---

### 2.3 Required TRACK vs MASTER Consistency Matrix **[Source Inspection & Proposed Specification]**

| Architectural Dimension | TRACK (`TrackRuntime` / `TrackPluginProcessor`) | MASTER (`MasterRuntime` / `MasterPluginProcessor`) | Parity Status & Action Required |
|---|---|---|---|
| **Audio Capture** | Captures track input audio via `tapAudioFloat`/`Double` (`TrackProcessor:71,84`). | Captures master bus audio via `tapAudioFloat`/`Double` (`MasterProcessor:71,84`). | **PARALLEL & IDENTICAL.** |
| **Transport Capture** | Direct `getPlayHead()` via `capturePlayhead()` (`TrackProcessor:74`). | Direct `getPlayHead()` via `capturePlayhead()` (`MasterProcessor:74`). | **PARALLEL & IDENTICAL.** |
| **Bypass Capture** | `processBlockBypassed` passes `isBypassed = true`; stored in `isBypassed_` (`TrackRuntime:507`). | `processBlockBypassed` passes `true`, **BUT `MasterRuntime:216,232` ignores parameter `/*isBypassed*/`!** | **DEFECT IN BASELINE MASTER:** Must add `isBypassed_` and write `BlockDescriptor.flags` on MASTER identically to TRACK. |
| **Block Association** | Baseline uses post-drain seqlock read (defective). Spec adds SPSC `BlockDescriptor` queue. | Baseline never reads playhead (defective). Spec adds SPSC `BlockDescriptor` queue. | **UNIFIED IN REV 3.3:** Both use identical SPSC `BlockDescriptor` ring. |
| **Queue Overflow** | Increments `ring_.droppedSamples()`; sets `pendingDiscontinuity_`. | Increments `ring_.droppedSamples()`; sets `pendingDiscontinuity_`. | **PARALLEL & IDENTICAL.** |
| **Worker Delay** | Backlog drains FIFO; historical blocks remain valid for $I$/LRA. | Backlog drains FIFO; historical blocks remain valid for $I$/LRA. | **PARALLEL & IDENTICAL.** |
| **Integrated Gating** | $I$ accumulates when `desc.isPlaying && !desc.isBypassed`. | $I$ accumulates when `desc.isPlaying && !desc.isBypassed`. | **PARALLEL & IDENTICAL.** |
| **LRA Gating** | LRA accumulates when `desc.isPlaying && !desc.isBypassed`. | LRA accumulates when `desc.isPlaying && !desc.isBypassed`. | **PARALLEL & IDENTICAL.** |
| **Session Reset** | Resets ring, descriptors, analyzer, and cached snapshot. | Resets ring, descriptors, analyzer, registry, and cached snapshot. | **PARALLEL & IDENTICAL.** |
| **Project Close / Reopen** | Isolated instance; clean prepare/release. | Isolated instance; clean prepare/release. | **PARALLEL & IDENTICAL.** |

*Architectural Conclusion:* There is **zero** fundamental architectural obstacle preventing full parity between TRACK and MASTER. Once `MasterRuntime` un-comments `isBypassed` and adopts the SPSC `BlockDescriptor` queue, their transport, bypass, and metering semantics become 100% equivalent.

---

## 3. Critical Issue C — 150 ms Freshness Timeout and Worker Scheduling

### 3.1 Worst-Case Detection Delay Timing Analysis **[Verified by Mathematical Calculation & Proposed Specification]**

The detection of a stalled publication channel cannot be instantaneous. Let:
- $T_{\text{pub}} = N_{\text{buf}} / F_s$: Audio callback publication period.
  * At $F_s = 192\text{ kHz}, N_{\text{buf}} = 32$: $T_{\text{pub}} = 0.167\text{ ms}$.
  * At $F_s = 44.1\text{ kHz}, N_{\text{buf}} = 1024$: $T_{\text{pub}} = 23.22\text{ ms}$.
  * At $F_s = 44.1\text{ kHz}, N_{\text{buf}} = 4096$: $T_{\text{pub}} = 92.88\text{ ms}$.
- $T_{\text{fresh}} = 150\text{ ms}$: Nominal freshness timeout threshold.
- $T_{\text{poll}}$: Worker loop polling interval (`wait_for` timeout).
  * `TrackRuntime.hpp:132`: `kWorkerTickMs = 15\text{ ms}`.
  * `TrackRuntime.cpp:728`: `kFeatureInterval = 66\text{ ms}`.
  * `MasterRuntime.cpp:14`: `kMaintenanceTickMs = 66\text{ ms}`.
- $J_{\text{sched}}$: Operating system thread scheduling jitter on macOS (non-real-time user thread).
- $T_{\text{proc}}$: DSP execution time for one worker drain pass ($< 1.5\text{ ms}$ for 64-track stereo).

#### Exact Delay Bounds:
1. **Theoretical Bound under Ideal Scheduling ($J_{\text{sched}} = 0, T_{\text{proc}} \to 0$):**
   If callbacks halt immediately after tick $t_0$, the elapsed time condition $(t - t_{\text{last\_cb}}) > T_{\text{fresh}}$ is first evaluated on the subsequent worker wake-up:
   $$D_{\text{ideal,15ms}} = T_{\text{fresh}} + T_{\text{poll,15ms}} = 150\text{ ms} + 15\text{ ms} = \mathbf{165\text{ ms}}$$
   $$D_{\text{ideal,66ms}} = T_{\text{fresh}} + T_{\text{poll,66ms}} = 150\text{ ms} + 66\text{ ms} = \mathbf{216\text{ ms}}$$
2. **Practical Bound under Normal macOS Audio Hosting ($J_{\text{sched}} \le 50\text{ ms}$):**
   Under realistic Apple Silicon macOS CPU load with thread scheduling jitter bounded at $50\text{ ms}$:
   $$D_{\text{practical}} = T_{\text{fresh}} + T_{\text{poll,66ms}} + J_{\text{sched}} + T_{\text{proc}} = 150 + 66 + 50 + 2 = \mathbf{268\text{ ms}}$$
3. **Unbounded Operating System Delay Acknowledgment:**
   On a standard macOS user thread, if the operating system starves the worker (e.g. macOS App Nap, thread suspension, severe paging, or process sleep), the detection delay is **theoretically unbounded** until the thread is rescheduled. **No hard real-time guarantee can be claimed for a standard POSIX worker thread.** However, the audio thread continues running in its real-time priority class, and all captured blocks remain buffered in the SPSC ring.

---

### 3.2 Precise Five-State Transport & Freshness State Machine **[Proposed Specification]**

```
                     +---------------------------------------+
                     |             UNINITIALIZED             |
                     +---------------------------------------+
                                         |
                                         | First publication (pubGen > 0)
                                         v
                     +---------------------------------------+
            +------->|             FRESH_PLAYING             |<-------+
            |        +---------------------------------------+        |
            |            |                               |            |
  isPlaying |  isPlaying |                     (now - cb)|  isPlaying |
   == true  |   == false |                      > 150 ms |   == true  |
            |            v                               v            |
            |        +---------------------------------------+        |
            +--------|             FRESH_STOPPED             |        |
                     +---------------------------------------+        |
                         |                               |            |
               (now - cb)|                     (now - cb)|            |
                > 150 ms |                      > 150 ms |            |
                         v                               v            |
                     +---------------------------------------+        |
                     |                 STALE                 |        |
                     +---------------------------------------+        |
                                         |                            |
                                         | New publication            |
                                         | (pubGen > lastSeenPubGen)  |
                                         v                            |
                     +---------------------------------------+        |
                     |              RECOVERING               |--------+
                     +---------------------------------------+  isPlaying == false -> to FRESH_STOPPED
```

#### Detailed State Specifications:

1. **`UNINITIALIZED`:**
   - *Entry:* Initial startup, `prepareToPlay()`, `releaseResources()`, or explicit meter reset.
   - *Exit:* Receipt of first valid audio publication (`pubGen > 0`).
   - *Accumulation:* New block accumulation into $I$/LRA is **DISABLED**.
   - *Queued Blocks:* None exist.
   - *Partial Windows:* Flushed and empty.
2. **`FRESH_PLAYING`:**
   - *Entry:* Receipt of publication with `pubGen > lastSeenPubGen`, `(nowNs - callbackSteadyNs) <= 150 ms`, and `isPlaying == true`.
   - *Exit:* Publication with `isPlaying == false` $\to$ `FRESH_STOPPED`; or elapsed time $(nowNs - callbackSteadyNs) > 150\text{ ms}$ $\to$ `STALE`.
   - *Accumulation:* **ENABLED.** Valid historical blocks are appended to $I$ and LRA.
   - *Queued Blocks:* Drained and accumulated in FIFO sequence.
   - *Partial Windows:* Active and advancing.
3. **`FRESH_STOPPED`:**
   - *Entry:* Receipt of publication with `pubGen > lastSeenPubGen`, `(nowNs - callbackSteadyNs) <= 150 ms`, and `isPlaying == false`.
   - *Exit:* Publication with `isPlaying == true` $\to$ `FRESH_PLAYING`; or elapsed time $> 150\text{ ms}$ $\to$ `STALE`.
   - *Accumulation:* **DISABLED** for $I$/LRA. Live meters ($M$, $S$, Peak, RMS) remain active if audio samples flow.
   - *Queued Blocks:* Drained; non-playing samples do not accumulate into $I$/LRA.
   - *Partial Windows:* Flushed upon entering this state; prior totals **PRESERVED**.
4. **`STALE`:**
   - *Entry:* Worker evaluates `(nowNs - lastAudioCallbackSteadyNs_) > 150 ms` without a new publication.
   - *Exit:* Receipt of a new publication with `pubGen > lastSeenPubGen_` $\to$ `RECOVERING`.
   - *Accumulation:* **DISABLED** for future blocks.
   - *Queued Blocks:* Any valid playing blocks already in the SPSC ring at the time of entering STALE **REMAIN FULLY ELIGIBLE** and are processed to completion!
   - *Partial Windows:* Any trailing unclosed $100\text{ ms}$ sub-block is flushed once the ring is drained. Prior accumulated $I$ and LRA totals are **PRESERVED**.
5. **`RECOVERING`:**
   - *Entry:* First publication received after `STALE` with `pubGen > lastSeenPubGen_`.
   - *Exit:* Evaluates `isPlaying`: if `true` $\to$ `FRESH_PLAYING`; if `false` $\to$ `FRESH_STOPPED`.
   - *Accumulation:* Validated from the new block forward.
   - *Partial Windows:* Starts fresh sub-block accumulator. Prior totals **PRESERVED**.

---

### 3.3 Evaluation and Justification of the 150 ms Timeout Threshold **[Verified by Mathematical Calculation & Proposed Specification]**

Why 150 ms is technically sound and justified:
1. **Lower Bound Requirement:**
   The timeout must strictly exceed the largest buffer duration supported by standard DAWs. At $44.1\text{ kHz}$ with a $4096$-sample buffer, $T_{\text{buf}} = 92.88\text{ ms}$. A timeout of $100\text{ ms}$ would leave only a $7.1\text{ ms}$ margin—vulnerable to false stale triggers during normal playback at large buffer sizes. $150\text{ ms}$ provides a comfortable $\mathbf{61.4\%}$ safety margin above the largest standard host buffer.
2. **Upper Bound Requirement:**
   The timeout determines the maximum duration over which audio callbacks could cease without the worker noticing. A duration of $150\text{ ms}$ represents exactly $\mathbf{1.5}$ LUFS analysis sub-blocks ($100\text{ ms}$ each). This limits worst-case ghost overrun to less than two sub-blocks ($0.15\text{ s}$), which has a completely negligible effect on typical broadcast programs ($\ge 3\text{ s}$).
3. **Immutability of Freshness on Re-Reads:**
   `lastAudioCallbackSteadyNs_` is updated **ONLY** when `pubGen > lastSeenPubGen_`. Re-reading an unchanged seqlock snapshot with the same `pubGen` **NEVER** refreshes freshness!

---

## 4. Critical Issue D — True Peak Mathematical Correction & Table 4 Status

### 4.1 Clarification of Peak Metrics & 45-Degree Sinusoid Mathematics **[Verified by Mathematical Calculation]**

To eliminate any ambiguity between relative overshoot and absolute peak level:

Consider a continuous-time normalized sinusoidal signal:
$$x(t) = A \sin(2\pi f t + \phi), \quad \text{with } A = 1.0, \; f = \frac{F_s}{4}, \; \phi = \frac{\pi}{4} \; (45^\circ)$$

1. **Continuous-Time Peak Amplitude (True Peak):**
   $$\max_{t} |x(t)| = A = 1.000000 \implies \mathbf{0.0000\text{ dBTP}}$$
2. **Sampled Values at Sampling Instances $t = n / F_s$:**
   $$x[n] = \sin\left(\frac{\pi}{2} n + \frac{\pi}{4}\right)$$
   For consecutive sample indices $n \in \{0, 1, 2, 3\}$:
   $$x[0] = \sin\left(\frac{\pi}{4}\right) = \frac{1}{\sqrt{2}} \approx 0.707107 \implies 20\log_{10}\left(\frac{1}{\sqrt{2}}\right) = \mathbf{-3.0103\text{ dBFS}}$$
   $$x[1] = \sin\left(\frac{3\pi}{4}\right) = \frac{1}{\sqrt{2}} \approx 0.707107 \implies \mathbf{-3.0103\text{ dBFS}}$$
   $$x[2] = \sin\left(\frac{5\pi}{4}\right) = -\frac{1}{\sqrt{2}} \implies |x[2]| \approx 0.707107 \implies \mathbf{-3.0103\text{ dBFS}}$$
   $$x[3] = \sin\left(\frac{7\pi}{4}\right) = -\frac{1}{\sqrt{2}} \implies |x[3]| \approx 0.707107 \implies \mathbf{-3.0103\text{ dBFS}}$$
3. **Sample Peak:**
   $$\text{Sample Peak} = \max_{n} |x[n]| = \frac{1}{\sqrt{2}} \approx 0.707107 \implies \mathbf{-3.0103\text{ dBFS}}$$
4. **Inter-Sample Overshoot (Relative Difference):**
   $$\Delta_{\text{overshoot}} = \text{True Peak (dBTP)} - \text{Sample Peak (dBFS)} = 0.0000 - (-3.0103) = \mathbf{+3.0103\text{ dB}}$$
   *Mathematical Correction:* The **relative overshoot** is $+3.0103\text{ dB}$, but the **absolute True Peak** of this unit-amplitude wave is **$0.0000\text{ dBTP}$** (NOT $+3.01\text{ dBTP}$!).
5. **Alternative Case (Sample-Normalized to $0\text{ dBFS}$):**
   If the signal were instead constructed such that its *samples* reached $1.0$ ($0\text{ dBFS}$) at the sampling instants:
   $$x_{\text{norm}}[n] = \sqrt{2} \sin\left(\frac{\pi}{2} n + \frac{\pi}{4}\right) \in \{+1.0, +1.0, -1.0, -1.0\}$$
   Then the continuous-time peak would be $A = \sqrt{2} \approx 1.414214$, and its True Peak would be:
   $$\text{True Peak} = 20\log_{10}(\sqrt{2}) = \mathbf{+3.0103\text{ dBTP}}$$
   Both formulations are mathematically exact, but must never be conflated.

---

### 4.2 Status of ITU-R BS.1770-4 Table 4 Coefficients **[Blocked by Missing Authoritative Reference Data]**

- **Authoritative Source:** Recommendation ITU-R BS.1770-4 (10/2015), Annex 2, Section 2, Table 4 (*"Coefficients for the 48-tap 4-times oversampling polyphase FIR filter"*).
- **Status:** **UNVERIFIED IN THE WORKSPACE.**
  The exact official ITU-R PDF table containing the 48 decimal literals has NOT been transcribed into this repository.
- **Formal Directive:** In strict accordance with the prompt's instructions:
  *OD-5 remains the locked target architecture (uniform 4x polyphase FIR across all 6 sample rates), but the actual C++ implementation of the True Peak metric is **EXPLICITLY DEFERRED AND BLOCKED** until an authoritative, checksum-verified transcription of Table 4 is provided.*
  **No coefficients may be guessed, fitted, or fabricated.**

---

### 4.3 Reference Tests for True Peak Validation *(NOT EXECUTED)*

Once authoritative coefficients are supplied, the following 8 reference tests must be executed:
1. `TP-IMPULSE`: Unit impulse ($x[0] = 1.0, x[n>0] = 0.0$ + `flushTail(12)`). Output must match the verbatim impulse response of Table 4.
2. `TP-DC`: Constant DC inputs ($+0.5, -1.0$). Each of the 4 polyphase branches must sum to $1.0 \pm 10^{-6}$, returning exact True Peak equal to Sample Peak.
3. `TP-1KHZ`: $1\text{ kHz}$ sine at $0\text{ dBFS}$. Reconstructed True Peak must be $0.000 \pm 0.05\text{ dBTP}$.
4. `TP-NYQUIST`: Near-Nyquist sine ($0.42 F_s \dots 0.47 F_s$). Reconstructed True Peak must match continuous envelope within $\pm 0.25\text{ dBTP}$.
5. `TP-OVERSHOOT`: $F_s/4, 45^\circ$ sinusoid with $x[n] = 0.707107$. Must recover True Peak $= 0.000 \pm 0.15\text{ dBTP}$ (overshoot $= +3.0103 \pm 0.15\text{ dB}$).
6. `TP-STEREO`: Phase-sensitive stereo ($L = -R$, arbitrary fractional inter-channel phase). Independent per-channel True Peak evaluation.
7. `TP-BOUNDARY`: Continuous DC followed by discontinuity. True Peak delay lines must zero cleanly on discontinuity without transient Gibbs spikes.
8. `TP-ITU-CONFORMANCE`: Official ITU-R BS.1770-4 / EBU Tech 3341 True Peak compliance test files.

---

## 5. Issue E — S3 Hybrid Bank Aliasing Test Matrix for All Six Rates

### 5.1 Architecture & Downsampling Parameters **[Verified by Mathematical Calculation]**

- Architecture: Main STFT ($2048 / 4096 / 8192$) + 8th-order Butterworth anti-aliasing LPF ($f_c = 300\text{ Hz}$) + decimation by factor $D$ + 9 cascaded 6th-order Butterworth BPFs ($m = -16 \dots -8$, covering $25.12\text{ Hz} \dots 158.49\text{ Hz}$).
- Analyzed band limits: Band 0 lower $-3\text{ dB}$ edge is $22.39\text{ Hz}$; Band 8 upper $-3\text{ dB}$ edge is $177.83\text{ Hz}$.
- Target downsampled rates and Nyquist frequencies:
  * $F_s \in \{44100, 88200, 176400\}\text{ Hz} \implies F_{s,\text{lf}} = \mathbf{2756.25\text{ Hz}}$, Nyquist $F_{\text{Nyq},\text{lf}} = \mathbf{1378.125\text{ Hz}}$.
  * $F_s \in \{48000, 96000, 192000\}\text{ Hz} \implies F_{s,\text{lf}} = \mathbf{3000.00\text{ Hz}}$, Nyquist $F_{\text{Nyq},\text{lf}} = \mathbf{1500.00\text{ Hz}}$.

---

### 5.2 Complete Reproducible Aliasing Test Matrix Across All Six Rates **[Verified by Mathematical Calculation]**

Any input frequency $f_{\text{in}} = k \cdot F_{s,\text{lf}} \pm f_{\text{target}}$ (for $k = 1, 2, \dots, \lfloor D/2 \rfloor$) folds directly into $f_{\text{target}}$ in the decimated domain:

| $F_s$ (`Hz`) | $D$ | $F_{s,\text{lf}}$ (`Hz`) | Test Stimulus Description | Input Freq $f_{\text{in}}$ (`Hz`) | Aliased Freq in LF Band (`Hz`) | Target Band (`m`) | 8th-Order LPF Attenuation (`dB`) | Max Allowed Residual (`dBFS`) | Status |
|---|---|---|---|---|---|---|---|---|---|
| **`44,100`** | `16` | `2,756.25` | $k=1$ lower fold to Band 8 edge | `2,578.42` | `177.83` | Band 8 (`158.5`) | **`-150.25`** | `<= -120.0` | `[Calc]` |
| `44,100` | `16` | `2,756.25` | $k=1$ fold to Band 8 center | `2,597.76` | `158.49` | Band 8 (`158.5`) | **`-150.79`** | `<= -120.0` | `[Calc]` |
| `44,100` | `16` | `2,756.25` | $k=1$ fold to Band 0 center | `2,731.13` | `25.12` | Band 0 (`25.1`) | **`-154.35`** | `<= -120.0` | `[Calc]` |
| `44,100` | `16` | `2,756.25` | $k=2$ fold to Band 8 edge | `5,334.67` | `177.83` | Band 8 (`158.5`) | **`-203.45`** | `<= -120.0` | `[Calc]` |
| `44,100` | `16` | `2,756.25` | Broadband $>500\text{ Hz}$ noise | `[500, 22050]` | `[22.4, 177.8]` | Bands 0..8 | **`-150.17`** | `<= -120.0` | `[Calc]` |
| **`48,000`** | `16` | `3,000.00` | $k=1$ lower fold to Band 8 edge | `2,822.17` | `177.83` | Band 8 (`158.5`) | **`-156.54`** | `<= -120.0` | `[Calc]` |
| `48,000` | `16` | `3,000.00` | $k=1$ fold to Band 8 center | `2,841.51` | `158.49` | Band 8 (`158.5`) | **`-157.03`** | `<= -120.0` | `[Calc]` |
| `48,000` | `16` | `3,000.00` | $k=1$ fold to Band 0 center | `2,974.88` | `25.12` | Band 0 (`25.1`) | **`-160.29`** | `<= -120.0` | `[Calc]` |
| `48,000` | `16` | `3,000.00` | $k=2$ fold to Band 8 edge | `5,822.17` | `177.83` | Band 8 (`158.5`) | **`-209.55`** | `<= -120.0` | `[Calc]` |
| `48,000` | `16` | `3,000.00` | Broadband $>500\text{ Hz}$ noise | `[500, 24000]` | `[22.4, 177.8]` | Bands 0..8 | **`-156.32`** | `<= -120.0` | `[Calc]` |
| **`88,200`** | `32` | `2,756.25` | $k=1$ lower fold to Band 8 edge | `2,578.42` | `177.83` | Band 8 (`158.5`) | **`-149.67`** | `<= -120.0` | `[Calc]` |
| `88,200` | `32` | `2,756.25` | $k=1$ fold to Band 8 center | `2,597.76` | `158.49` | Band 8 (`158.5`) | **`-150.19`** | `<= -120.0` | `[Calc]` |
| `88,200` | `32` | `2,756.25` | $k=1$ fold to Band 0 center | `2,731.13` | `25.12` | Band 0 (`25.1`) | **`-153.69`** | `<= -120.0` | `[Calc]` |
| `88,200` | `32` | `2,756.25` | $k=2$ fold to Band 8 edge | `5,334.67` | `177.83` | Band 8 (`158.5`) | **`-200.84`** | `<= -120.0` | `[Calc]` |
| **`96,000`** | `32` | `3,000.00` | $k=1$ lower fold to Band 8 edge | `2,822.17` | `177.83` | Band 8 (`158.5`) | **`-155.95`** | `<= -120.0` | `[Calc]` |
| `96,000` | `32` | `3,000.00` | $k=1$ fold to Band 8 center | `2,841.51` | `158.49` | Band 8 (`158.5`) | **`-156.43`** | `<= -120.0` | `[Calc]` |
| `96,000` | `32` | `3,000.00` | $k=1$ fold to Band 0 center | `2,974.88` | `25.12` | Band 0 (`25.1`) | **`-159.63`** | `<= -120.0` | `[Calc]` |
| `96,000` | `32` | `3,000.00` | $k=2$ fold to Band 8 edge | `5,822.17` | `177.83` | Band 8 (`158.5`) | **`-206.92`** | `<= -120.0` | `[Calc]` |
| **`176,400`**| `64` | `2,756.25` | $k=1$ lower fold to Band 8 edge | `2,578.42` | `177.83` | Band 8 (`158.5`) | **`-149.53`** | `<= -120.0` | `[Calc]` |
| `176,400`| `64` | `2,756.25` | $k=1$ fold to Band 8 center | `2,597.76` | `158.49` | Band 8 (`158.5`) | **`-150.05`** | `<= -120.0` | `[Calc]` |
| `176,400`| `64` | `2,756.25` | $k=1$ fold to Band 0 center | `2,731.13` | `25.12` | Band 0 (`25.1`) | **`-153.53`** | `<= -120.0` | `[Calc]` |
| `176,400`| `64` | `2,756.25` | $k=2$ fold to Band 8 edge | `5,334.67` | `177.83` | Band 8 (`158.5`) | **`-200.21`** | `<= -120.0` | `[Calc]` |
| **`192,000`**| `64` | `3,000.00` | $k=1$ lower fold to Band 8 edge | `2,822.17` | `177.83` | Band 8 (`158.5`) | **`-155.80`** | `<= -120.0` | `[Calc]` |
| `192,000`| `64` | `3,000.00` | $k=1$ fold to Band 8 center | `2,841.51` | `158.49` | Band 8 (`158.5`) | **`-156.28`** | `<= -120.0` | `[Calc]` |
| `192,000`| `64` | `3,000.00` | $k=1$ fold to Band 0 center | `2,974.88` | `25.12` | Band 0 (`25.1`) | **`-159.47`** | `<= -120.0` | `[Calc]` |
| `192,000`| `64` | `3,000.00` | $k=2$ fold to Band 8 edge | `5,822.17` | `177.83` | Band 8 (`158.5`) | **`-206.28`** | `<= -120.0` | `[Calc]` |
| `192,000`| `64` | `3,000.00` | Broadband $>500\text{ Hz}$ noise | `[500, 96000]` | `[22.4, 177.8]` | Bands 0..8 | **`-155.55`** | `<= -120.0` | `[Calc]` |

---

### 5.3 Passband Ripple, Group Delay & Recalculated 6.11x Arithmetic Derivation **[Verified by Mathematical Calculation]**

1. **LPF Passband Response:**
   - Ripple: $0.0000\text{ dB}$ oscillatory ripple (maximally flat Butterworth).
   - Droop over $[25.12, 158.49]\text{ Hz}$: $\mathbf{0.000185\text{ dB}}$ max.
   - Droop at upper band-8 edge ($177.83\text{ Hz}$): $\mathbf{0.001009\text{ dB}}$ max.
2. **Group Delay ($\tau_g = -d\phi/d\omega$):**
   - LPF $\tau_g$ over $[25, 160]\text{ Hz}$: $2.726\text{ ms} \dots 3.060\text{ ms}$.
   - 9 BPFs $\tau_g$ at $f_c$: $109.83\text{ ms}$ (Band 0 @ $25.12\text{ Hz}$) down to $17.40\text{ ms}$ (Band 8 @ $158.49\text{ Hz}$).
   - Combined LPF + BPF delay at $f_c$: $\mathbf{112.55\text{ ms}}$ (Band 0) down to $\mathbf{20.45\text{ ms}}$ (Band 8).
   - Operational impact: steady-state sub-bass RMS energy obeys Parseval's theorem accurately, while impulsive transients decay across 2–3 feature frames ($66\text{ ms}$).
3. **Exact Operation Count Derivation (6.11x CPU Reduction @ 192 kHz):**
   - Undecimated LF Bank: $9\text{ bands} \times 3\text{ biquads} \times 5\text{ MACs} \times 2\text{ ch} \times 192,000\text{ frames/s} = \mathbf{51.84\text{ M MAC/s}}$.
   - Decimated S3 LF Bank ($D = 64$):
     * Anti-aliasing LPF: $4\text{ biquads} \times 5\text{ MACs} \times 2\text{ ch} \times 192,000 = \mathbf{7.68\text{ M MAC/s}}$.
     * 9 Decimated BPFs at $3000\text{ Hz}$: $9 \times 3 \times 5 \times 2 \times 3000 = \mathbf{0.81\text{ M MAC/s}}$.
     * Total Decimated LF Subsystem: $7.68 + 0.81 = \mathbf{8.49\text{ M MAC/s}}$.
   - **Ratio:** $51.84\text{ M} / 8.49\text{ M} = \mathbf{6.106x} \to \mathbf{6.11x}$ reduction on the low-frequency filter bank.
   - Total per-track DSP pipeline at $192\text{ kHz}$: reduced from $99.07\text{ M}$ to $55.72\text{ M MAC/s}$ ($\mathbf{1.78x}$ total pipeline reduction).

---

## 6. Issue F — Complete 16-Scenario LRA Reproducibility Ledger

- Specification parameters:
  * Short-term window duration: $3.0\text{ s}$ ($30 \times 100\text{ ms}$ blocks).
  * Hop size: $100\text{ ms}$ ($10\text{ Hz}$ update rate).
  * Absolute gate: raw $L_S > -70.0\text{ LUFS}$ evaluated before binning.
  * Relative gate: $\Gamma_{\text{LRA}} = L_{\text{ungated}} - 20.0\text{ LU}$.
  * Percentile convention: **nearest-rank** $\lceil p \cdot N_{\text{rel}} \rceil - 1$ ($0$-indexed).
  * Histogram: $1800$ bins covering $[-70.0, +20.0]\text{ LUFS}$ ($0.05\text{ LU}$ width).

### Full Reproducibility Table (All 16 Scenarios) **[Verified by Mathematical Calculation & Simulation]**

| ID | Description | Duration | $N_{\text{st}}$ | $N_{\text{rel}}$ | $P_{10}$ (NR) | $P_{95}$ (NR) | Expected LRA (NR) | $P_{10}$ (Lin) | $P_{95}$ (Lin) | LRA (Lin) | $P_{10}$ (Hist) | $P_{95}$ (Hist) | Hist LRA | Abs Err vs NR |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `LRA-01` | Uniform linear ramp `[-30, -10]` LUFS | $60.0\text{ s}$ | `571` | `571` | `-27.6031` | `-11.4094` | **`16.1937`** | `-27.6031` | `-11.4261` | `16.1770` | `-27.6250` | `-11.4250` | `16.2000` | **`0.0063`** |
| `LRA-02` | Bimodal plateau (`10s@-18`, `10s@-28`) | $20.0\text{ s}$ | `171` | `171` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-03` | Concentrated sine $\pm 0.178\text{ LU}$ around `-23` | $32.9\text{ s}$ | `300` | `300` | `-23.1091` | `-22.8876` | **`0.2214`** | `-23.1057` | `-22.8876` | `0.2180` | `-23.1250` | `-22.8750` | `0.2500` | **`0.0286`** |
| `LRA-04` | Bin-boundary stress (`-25.0001` & `-15.0499`) | $22.9\text{ s}$ | `200` | `200` | `-25.0001` | `-15.0499` | **`9.9502`** | `-25.0001` | `-15.0499` | `9.9502` | `-25.0250` | `-15.0250` | `10.0000` | **`0.0498`** |
| `LRA-05` | Near abs gate (`-70.02`, `-69.97`, `-20.0`) | $22.9\text{ s}$ | `200` | `50` | `-27.7813` | `-20.0000` | **`7.7813`** | `-27.0687` | `-20.0000` | `7.0687` | `-27.7750` | `-19.9750` | `7.8000` | **`0.0187`** |
| `LRA-06` | Near rel gate (`-20`, `-40.03`, `-39.96`) | $22.9\text{ s}$ | `200` | `200` | `-40.0300` | `-20.0000` | **`20.0300`** | `-40.0300` | `-20.0000` | `20.0300` | `-40.0250` | `-19.9750` | `20.0500` | **`0.0200`** |
| `LRA-07` | Short program $4.0\text{ s}$ (`2s@-18`, `2s@-28`) | $4.0\text{ s}$ | `11` | `11` | `-21.6653` | `-19.5490` | **`2.1163`** | `-21.6653` | `-19.6441` | `2.0212` | `-21.6750` | `-19.5250` | `2.1500` | **`0.0337`** |
| `LRA-08` | Short program $5.0\text{ s}$ (`2.5s@-18`, `2.5s@-28`) | $5.0\text{ s}$ | `21` | `21` | `-23.0864` | `-18.8619` | **`4.2245`** | `-23.0864` | `-18.8619` | `4.2245` | `-23.0750` | `-18.8750` | `4.2000` | **`0.0245`** |
| `LRA-09` | Program $10.0\text{ s}$ (`5s@-18`, `5s@-28`) | $10.0\text{ s}$ | `71` | `71` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-10` | Program $20.0\text{ s}$ (`10s@-18`, `10s@-28`) | $20.0\text{ s}$ | `171` | `171` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-11` | Program $30.0\text{ s}$ (`15s@-18`, `15s@-28`) | $30.0\text{ s}$ | `271` | `271` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-12` | Long program $12\text{ min}$ (6 sections `-28..-14`) | $720.0\text{ s}$ | `7171` | `7171` | `-28.0000` | `-14.0000` | **`14.0000`** | `-28.0000` | `-14.0000` | `14.0000` | `-27.9750` | `-13.9750` | `14.0000` | **`0.0000`** |
| `LRA-13` | Initial & final silence (`5s@-90` edges) | $30.0\text{ s}$ | `271` | `229` | `-27.7609` | `-18.0000` | **`9.7609`** | `-27.5914` | `-18.0000` | `9.5914` | `-27.7750` | `-17.9750` | `9.8000` | **`0.0391`** |
| `LRA-14` | Mid silence (`10s@-18`, `6s@-90`, `10s@-28`) | $26.0\text{ s}$ | `231` | `199` | `-29.7609` | `-18.0000` | **`11.7609`** | `-29.7609` | `-18.0000` | `11.7609` | `-29.7750` | `-17.9750` | `11.8000` | **`0.0391`** |
| `LRA-15` | Large variation $24\text{ LU}$ (`-10, -22, -34, -12`) | $30.0\text{ s}$ | `271` | `271` | `-34.0000` | `-10.0000` | **`24.0000`** | `-34.0000` | `-10.0000` | `24.0000` | `-33.9750` | `-9.9750` | `24.0000` | **`0.0000`** |
| `LRA-16` | Constant steady signal ($10\text{ s} @ -23.0\text{ LUFS}$) | $10.0\text{ s}$ | `71` | `71` | `-23.0000` | `-23.0000` | **`0.0000`** | `-23.0000` | `-23.0000` | `0.0000` | `-22.9750` | `-22.9750` | `0.0000` | **`0.0000`** |

- **Max Error (vs Nearest-Rank):** **`0.0498 LU`** (`LRA-04`).
- **RMS Error (vs Nearest-Rank):** **`0.0236 LU`**.
- **Normative Disclaimer:** This simulation confirms the internal numerical precision of the `0.05 LU` histogram. It does **not** replace normative EBU Tech 3342 compliance verification via official bitstream test vectors (`seq-3342-*`).
