# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.9)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_9`
- **Revision / Date:** `REV 3.9` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit ref `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz` `[EXISTING — SOURCE VERIFIED]`
- **Supported Channels:** Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo `[EXISTING — SOURCE VERIFIED]`
- **Authorization Status:** **SPECIFICATION & TECHNICAL AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Real-Time Audio Boundary, Option A C++20 Happens-Before & Edge Cases (`OD-1`, `OD-2`)

### 1.1 Audio-Thread Invariants, `steadyTimestampNs` Audit & `BlockDescriptor` Layout
- **Preserved Phase 0.3.3 Guarantees (`[EXISTING — SOURCE VERIFIED]`):** Zero heap allocation, zero mutexes, `setLatencySamples(0)`, `audioGate_` lock-free fence (`kAudioEnabledBit = 1ULL << 63`, `TrackRuntime.hpp:125–126`), planar `SpscAudioRingBuffer` (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k).
- **Audio-Thread `steadyTimestampNs` Real-Time Safety Finding (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`):**
  In `MixingDoctor/plugins/common/MixingDoctorPluginUtils.hpp:16–28`, `capturePlayhead(...)` executes `steadyNowNs()` $\to$ `std::chrono::steady_clock::now()` directly on the real-time audio callback thread. The C++20 standard does **NOT** guarantee `std::chrono::steady_clock::now()` is lock-free, syscall-free, or bounded-latency across OS/libc implementations. Although Apple macOS/Darwin `libc++` normally lowers `steady_clock` through `clock_gettime_nsec_np(CLOCK_UPTIME_RAW)` / user-space `commpage` without a kernel syscall, relying on an unverified platform implementation is unsafe to certify blindly. Transition to Verdict **A** requires either (a) Darwin disassembly / Xcode Instruments CoreAudio RT verification proving `steadyNowNs()` executes lock-free user-space reads, or (b) fallback to monotonic `sampleOffset` on the audio thread with worker-thread wall-clock anchoring.
- **Proposed `BlockDescriptor` (40 B, `[PROPOSED — NOT IMPLEMENTED]`):**

| Field | Type | Offset | Size | Purpose |
|:---|:---|---:|---:|:---|
| `sampleOffset` | `uint64_t` | 0 | 8 B | Monotonic frame index (`0, N_0, N_0+N_1, ...`) |
| `numSamples` | `uint32_t` | 8 | 4 B | Callback frame count (`buffer.getNumSamples()`) |
| `channelCount` | `uint16_t` | 12 | 2 B | Active channel count (`1` = Mono, `2` = Stereo) |
| `flags` | `uint16_t` | 14 | 2 B | Bits: `isPlaying`, `isBypassed`, `dawTimeValid`, `discontinuityBefore` |
| `dawTimeSec` | `double` | 16 | 8 B | Host timeline position (`seconds`) |
| `bpm` | `double` | 24 | 8 B | Host tempo (`BPM`) |
| `steadyTimestampNs` | `uint64_t` | 32 | 8 B | Callback monotonic timestamp (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`) |

- **`descRing_` (`[PROPOSED — NOT IMPLEMENTED]`):** `32,768` (`2^15`) slots = `1,310,720 B` (`1.250 MiB`), SPSC power-of-2 bitmask ring.

### 1.2 Formal Option A C++20 Happens-Before Proof `[PROPOSED — NOT IMPLEMENTED]`
Option A eliminates the baseline `kDoubleChunkFrames = 512` truncation defect (`TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281`). Because two distinct SPSC queues (`audioRing_` and `descRing_`) cannot form a single hardware multi-word atomic instruction, Option A establishes correctness via strict C++20 *sequenced-before* / *synchronizes-with* publication ordering:
1. **Single-Writer Ownership:** Only the audio thread stores `audioRing_.writePos_` and `descRing_.writePos_` (`memory_order_release`), and only the worker thread stores `readPos_` on both rings (`memory_order_release`), except during quiesced `prepare()`/`reset()` after `disableAudioGateAndWaitForProducers()` guarantees zero active producers.
2. **Monotonic Free-Space Pre-Check:** Audio thread checks `hasAudio = (audioRing_.availableToWrite() >= numSamples)` and `hasDesc = (descRing_.availableToWrite() >= 1)`. Producer owns `w`, and consumer `readPos_.load(acquire)` moves monotonically forward only, so available space cannot shrink concurrently.
3. **C++20 Happens-Before Commit Chain:** Inside the admit branch:
   - Producer writes all `numSamples` into `audioRing_` (`pushBlock` for `float`, inline `pushBlockDouble` converting `double -> float` directly into planar slots with zero temporary array).
   - Producer executes `audioWritePos_.store(w + numSamples, std::memory_order_release)` (*sequenced-before* descriptor publication).
   - Producer writes `BlockDescriptor` and executes `descWritePos_.store(dw + 1, std::memory_order_release)` (single linearizable commit point).
   - Consumer executes `descWritePos_.load(std::memory_order_acquire)` **first**, establishing *synchronizes-with* $\implies$ *happens-before* visibility of both the descriptor AND all `numSamples` PCM frames committed prior to `audioWritePos_.store(release)`.
4. **Defensive Mismatch Recovery:** Consumer still verifies `audioRing_.availableToRead() >= desc.numSamples`. On any invariant violation (`audioAvail < desc.numSamples`), consumer increments `descriptorAudioMismatchCount_`, resets drain cursors + Strategy A filter states, and triggers a clean discontinuity. Callbacks $> 2048$ frames drain in `<= 2048`-sample worker sub-loops carrying `desc.isPlaying`/`desc.isBypassed` across all chunks and applying `desc.discontinuityBefore` on chunk `0` only.
5. **Drop Accounting & `discontinuityPending_` Preservation:** If `!hasAudio || !hasDesc`, write `0` audio and `0` descriptors; `droppedSamples_ += numSamples`, `++droppedAudioCallbacks_`, `discontinuityPending_ = true`. `discontinuityPending_` is consumed (`exchange(false)`) *solely* inside the admit branch of a subsequent `numSamples > 0` callback so consecutive overflow drops never lose the pending discontinuity flag.

### 1.3 Complete Callback Edge-Case Table (All Boundary Sizes + Dynamic Channels) `[PROPOSED — NOT IMPLEMENTED]`

| # | Case / Boundary Size | Exact Option A & Worker Handling |
|:---|:---|:---|
| 1 | `N == 0` (`numSamples == 0`) | Updates live `PlayheadSnapshot` seqlock & `isBypassed_`; latches any Play/Bypass edge into `discontinuityPending_`; writes `0` audio & `0` descriptors (`0` orphans). |
| 2 | `N == 1` | Admitted atomically (`hasAudio >= 1 && hasDesc >= 1`); drains `1`-sample descriptor cleanly (`descRing_` holds `32,768` descriptors = `0.171 s` @ 192k). |
| 3 | `N == 4096` / `N == 4097` | Admitted atomically (`<= audioRing_.capacity()`); drained in worker sub-loops of `<= 2048` frames (`4096` = `2` chunks; `4097` = `2048+2048+1` chunks, `discontinuityBefore` on chunk `0` only). |
| 4 | `N == 131,072` / `262,144` / `524,288` | Admitted atomically iff `N <= audioRing_.capacity()` at the prepared rate (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k) and ring is empty (`audioFree == capacity`). |
| 5 | `N > audioRing_.capacity()` | Cleanly rejected by Option A (`audioFree < N` always true); `droppedSamples += N`, `++droppedAudioCallbacks`, `discontinuityPending = true`, `0` partial writes. |
| 6 | Mono (`numChannels == 1`) | `SpscAudioRingBuffer.hpp:139–156` zero-fills ch1 in ring; `desc.channelCount = 1`; BS.1770 uses $C=1$ (`G_L=1.0`, NO $+3.01\text{ dB}$ doubling); stereo metrics disabled (`valid=0`). |
| 7 | Stereo (`numChannels == 2`) | `desc.channelCount = 2`; `G_L = G_R = 1.0`; full stereo & phase correlation metrics active. |
| 8 | Dynamic `Mono <-> Stereo` | `desc.channelCount` tracked per descriptor on both TRACK and MASTER; on `1 -> 2` transition, worker zeroes all ch1 IIR/FIR/STFT delay states before processing ch1 audio so stale buffer memory never leaks into analysis. |
| 9 | Non-finite (`NaN`, `+-Inf`) | Clamped to `0.0f` before IIR/FIR/STFT on worker thread; increments `nonFiniteSampleCount_`. |
| 10 | Concurrent `prepare()` / `release()` | `lifecycleMutex_` -> `disableAudioGateAndWaitForProducers()` drains active audio producers before resetting rings & `discontinuityPending_` under `dspMutex_`. |

---

## 2. Tripartite Historical Eligibility & Strategy A Discontinuity Policy (`OD-2`) `[PROPOSED — NOT IMPLEMENTED]`

- **Historical Block Eligibility:** $\text{eligible} = \text{desc.isPlaying} \land \neg\text{desc.isBypassed} \land \neg\text{bufferCorrupt}$. Evaluated historically per dequeued descriptor (`TRACK` & `MASTER` unified, fixing `MasterRuntime.cpp:216, 232, 376–385`). Missing `dawTimeValid` never blocks accumulation (`TIME-02`).
- **Live Freshness (`150 ms`):** Independent UI transport telemetry timeout.
- **Discontinuity Triggers:** `desc.discontinuityBefore` (prior overflow, `isPlaying` `0->1`, `!isBypassed <-> isBypassed` edge, negative DAW jump $\Delta t < 0$, or forward jump $|\Delta t - \Delta t_{\text{exp}}| > 0.5\text{ s}$).

| Component / DSP State | Strategy A Action | Exact Architectural Justification |
|:---|:---|:---|
| **1. Integrated Loudness ($I$ accumulators)** | **PRESERVED UNTOUCHED** | Programme-long loudness accumulates continuously across stops, seeks, and bypass edges. |
| **2. LRA Histogram (`1,800` bins & count)** | **PRESERVED UNTOUCHED** | Long-term dynamic range persists across playback discontinuities. |
| **3. Active Partial `100 ms` Sub-Block** | **DISCARDED & ZEROED** | Prevents mixing pre-jump and post-jump energy into one `100 ms` cell. |
| **4. Momentary (`M`, 4-slot) & Short-Term (`S`, 30-slot)** | **RESET / CLEARED** | Sliding windows require 4 / 30 *contiguous* `100 ms` sub-blocks before emitting valid values. |
| **5. K-Weighting IIR (`2` stages/ch)** | **ZERO DELAY LINES** | Eliminates IIR step-response ringing across spliced boundaries. |
| **6. True Peak `4x` FIR (`12` taps/ch, OD-5)** | **ZERO DELAY LINE** | Prevents inter-sample overshoot artifacts across step discontinuities. |
| **7. S3 LPF (`4` biq) + 9 BPFs (`27` biq) + `D` phase** | **ZERO ALL 31 BIQUADS + PHASE** | Prevents narrowband LF resonance artifacts (`25–160 Hz`). |
| **8. STFT Frame & `50%` Overlap Buffer** | **ZERO BUFFER & `fillPos = 0`** | Eliminates cross-splice spectral leakage in FFT bins. |
| **9. Live RMS / Peak / Phase / Transient EMA** | **RESET WINDOW & CLEAR EMA** | Ensures instantaneous telemetry reflects continuous post-jump audio only. |

---

## 3. Normative Loudness Specification (ITU-R BS.1770-4) & Reconciled 10-Scenario Audit

### 3.1 Exact Block Indexing & Boundary Conventions `[MATHEMATICALLY DERIVED]`
- **Sub-block & Window Lengths:** $L_h = \text{round}(0.1 \cdot F_s)$ (`100 ms`), $L_w = 4 L_h$ (`400 ms`). Exact integer across all 6 rates: `4410/17640` (`44.1k`), `4800/19200` (`48k`), `8820/35280` (`88.2k`), `9600/38400` (`96k`), `17640/70560` (`176.4k`), `19200/76800` (`192k`).
- **Left-Aligned Window Indexing:** Block $j \in \{0 \dots J-1\}$ spans $[j L_h,\, j L_h + L_w)$, where $J = \lfloor (N_{\text{total}} - L_w)/L_h \rfloor + 1$ for $N_{\text{total}} \ge L_w$. Any trailing partial block $< L_w$ (`< 400 ms`) is discarded. If $|J_{\text{abs}}| = 0$, $I = -\infty$ (`kMinDb` telemetry display).
- **K-Weighting Pre-Filter (`48 kHz` Tables 1–2 exact vs higher rates `[OFFLINE CALCULATION EXECUTED]`):** At `48 kHz`, BS.1770-4 Tables 1–2 give $b_1 = [1.535124859587, -2.691696189406, 1.198392810853]$, $a_1 = [1, -1.690659293182, 0.732480774216]$ and $b_2 = [1, -2, 1]$, $a_2 = [1, -1.990047454834, 0.990072250366]$. Prewarped bilinear transform across `44.1–192 kHz` exhibits $\le 0.0361\text{ dB}$ deviation from `48 kHz` over `50 Hz..20 kHz` (`20..40 kHz` calibration remains `[UNRESOLVED — IMPLEMENTATION BLOCKED]`).

### 3.2 Analytical Proof of `LUFS-01` & `LUFS-09` `[MATHEMATICALLY DERIVED]` & `[OFFLINE CALCULATION EXECUTED]`
- **`LUFS-01` (`10s @ -23 + 20s @ -40`, $F_s = 48\text{ kHz}$, $J = 297$):**
  With $p_{-23} = 10^{(-23+0.691)/10}$ and $p_{-40} = 10^{(-40+0.691)/10}$:
  $j=0 \dots 96$ (`97`): `-23.0000 LUFS`; $j=97$ (`0.75/0.25`): **`-24.2206 LUFS`**; $j=98$ (`0.50/0.50`): **`-25.9245 LUFS`**; $j=99$ (`0.25/0.75`): **`-28.7681 LUFS`**; $j=100 \dots 296$ (`197`): `-40.0000 LUFS`.
  $L_{\text{ungated}} = \mathbf{-27.6220\text{ LUFS}}$, $\Gamma_{\text{rel}} = \mathbf{-37.6220\text{ LUFS}}$, $|J_{\text{rel}}| = 100 \implies I_0 = \mathbf{-23.0643\text{ LUFS}}$. Shifting $+512$ samples places `512/19200` of `-23 LUFS` into window $j=100$, raising $l_{100}$ from `-40.0000` to **`-36.3642 LUFS`** $> \Gamma_{\text{rel}}$ (`101` retained windows), shifting $I$ by `0.0377 LU`.
- **`LUFS-09` Analytical Proof (`0.964772 LU` Shift Invariance):**
  A `100 ms` (`4800`-sample) burst at `-10 LUFS` on a `-40 LUFS` bed intersects **4** `400 ms` windows at $\delta = 0$ ($I_0 = -16.0076\text{ LUFS}$, $\Gamma_{\text{rel}} = -39.4696\text{ LUFS}$). For ANY shift $3 \le \delta \le 4797$ samples @ 48 kHz (`512`, `1024`, `4096` all lie inside this interval), the burst straddles **5** `400 ms` windows with all edge slices $> \Gamma_{\text{rel}}$, giving $10\log_{10}(4/5)$ energy split = **`0.964772 LU` (`0.9648 LU`)**.

### 3.3 Reconciled 10-Scenario Table with Explicit `(Fs, N_block)` Labeling `[OFFLINE CALCULATION EXECUTED]`

| ID | Profile | $I_0$ (`48k`) | `512@48k` (`±N` max) | `1024@48k` (`±N` max) | `1024@44.1k` (`±N` max) | `4096@48k` (`±N` max) | Sweep Max `|δ|<=N` | Exact Cause of Deviation |
|:---|:---|---:|---:|---:|---:|---:|---:|:---|
| `LUFS-01` | 10s@-23 + 20s@-40 | **-23.0643** | **0.0377 LU** (`+N`) | 0.0331 LU (`+N`) | 0.0323 LU (`+N`) | 0.0370 LU (`-N`) | 0.0403 LU (`44.1k`) | $W_{100}$ crosses $\Gamma_{\text{rel}}$ when `+δ >= 288` |
| `LUFS-02` | 10s@-23 + 20s@-36 | **-27.3753** | 0.0041 LU | 0.0081 LU | 0.0088 LU | 0.0326 LU | 0.0355 LU (`44.1k`) | Linear energy ratio change (`J_rel=297`) |
| `LUFS-03` | 10s@-40 + 20s@-23 | **-23.0320** | 0.0023 LU | 0.0167 LU | 0.0162 LU | 0.0030 LU | 0.0173 LU | Boundary block crosses $\Gamma_{\text{rel}}$ |
| `LUFS-04` | 2s@-40 + 3s@-23 | **-23.2182** | 0.0159 LU | **0.1077 LU** (`-N`) | **0.1049 LU** (`-N`) | 0.0140 LU | 0.1263 LU (`44.1k`) | Short clip (`J_rel=30`); `-N` drops boundary blk |
| `LUFS-05` | 1s@-23 + 1s@-40 | **-23.6905** | 0.0536 LU | **0.2989 LU** (`+N`) | **0.2897 LU** (`+N`) | **0.4481 LU** (`-N`) | 0.4699 LU (`44.1k`) | Very short (`J_rel=10`); large relative gate weight shift |
| `LUFS-06` | 5.0s@-23 + 5.0s@-40 | **-23.1296** | 0.0094 LU | 0.0656 LU | 0.0639 LU | 0.0755 LU | 0.0770 LU (`44.1k`) | Mixed block inclusion (`50 <-> 51`) |
| `LUFS-07` | 5.05s@-23 + 4.95s@-40 | **-23.1702** | 0.0093 LU | 0.0186 LU | 0.0202 LU | 0.0095 LU | 0.0516 LU (`44.1k`) | Sub-hop offset moves across 100 ms cell |
| `LUFS-08` | 5.025s@-23 + 4.975s@-40 | **-23.1920** | 0.0093 LU | 0.0648 LU | 0.0635 LU | 0.0716 LU | 0.0732 LU (`44.1k`) | Quarter-hop offset triggers 1-block gate flip |
| `LUFS-09` | 5s@-40 + 0.1s@-10 + 4.9s@-40 | **-16.0076** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | Single 100ms burst split (`4 -> 5` retained windows) |
| `LUFS-10` | 5s@-23 + 0.1s@-60 + 4.9s@-23 | **-23.0450** | 0.0000 LU | 0.0000 LU | 0.0000 LU | 0.0000 LU | 0.0000 LU | Total energy invariant inside `-23` bed (`J_rel=97`) |

---

## 4. Metric D — EBU Tech 3342 v3.0 LRA Normative vs. Proposed Separation (`OD-6`)

### 4.1 Normative Standard Requirements vs. Proposed Engineering Choices
REV 3.9 removes the inaccurate REV 3.8 phrase `"Normative HistGam"` and separates standard rules from MIXING DOCTOR design choices:
- **EBU Tech 3342 v3.0 Core (`[MATHEMATICALLY DERIVED]`):** `3.0 s` sliding blocks (`30` $\times$ `100 ms` sub-blocks), `<= 0.1 s` step (`100 ms`), `-70.0 LUFS` absolute gate, relative gate $\Gamma_{\text{LRA}} = S_{\text{ungated}} - 20.0\text{ LU}$, and $\text{LRA} = P_{95} - P_{10}$ over the surviving relative-gated block distribution.
- **MIXING DOCTOR Proposed Engineering Choices (`[PROPOSED — NOT IMPLEMENTED]`):**
  1. Nearest-rank 0-based order-statistic indexing $k_p = \lceil p \cdot N \rceil - 1$ (selected over `floor(p*(N-1))` and continuous linear interpolation; sensitivity `<= 0.24 LU` at `LRA-14` and `0.13..0.18 LU` at extreme $N_{\text{rel}} = 6$ `LRA-13`).
  2. Fixed-memory `1,800`-bin `0.05 LU` histogram (`[-70.0, +20.0]`, `28,800 B`, bin center $c_i = -70.0 + (i+0.5)\cdot 0.05$), fed with blocks pre-gated at $S_j > -70.0\text{ LUFS}$.
  3. **Self-Consistent Proposed Histogram Mode (`HistGam`):** Computes $\Gamma_{\text{LRA,hist}}$ from bin centers $c_i$ rather than comparing quantized $c_i$ against unquantized $\Gamma_{\text{LRA,exact}}$ (Hybrid mode drops bin `622` on `LRA-03` shifting error from `0.0399 LU` to `0.0899 LU`). Normative EBU compliance cannot be claimed until official `seq-3342-*.wav` vectors execute and pass (`[NOT TESTED]`).

### 4.2 Reconciled 16-Scenario LRA Table with Explicit 3-Stage Counts ($N_{\text{total}}, N_{\text{abs}}, N_{\text{rel}}$) `[OFFLINE CALCULATION EXECUTED]`

*(Resolving `LRA-07` `2971 vs 2000`, `LRA-08` `1171 vs 800`, and `LRA-14` `271 vs 129 vs 127`:)*

| ID | Duration | $N_{\text{total}}$ | $N_{\text{abs}}$ | $N_{\text{rel}}$ | $P_{10}$ | $P_{95}$ | Ref (`NR`) | `Floor` / `Lin` | Proposed `HistGam` ($N_h$ / LRA / $|\Delta|$) | Hybrid ($N_h$ / $|\Delta|$) |
|:---|---:|---:|---:|---:|---:|---:|---:|---:|:---|:---|
| `LRA-01` | 20.0s | 171 | 171 | 171 | -20.0000 | -20.0000 | **0.0000** | 0.0000 / 0.0000 | 171 / **0.0000** / 0.0000 | 171 / 0.0000 |
| `LRA-02` | 40.0s | 371 | 371 | 371 | -30.0000 | -15.0000 | **15.0000** | 15.0000 / 15.0000 | 371 / **15.0000** / 0.0000 | 371 / 0.0000 |
| `LRA-03` | 60.0s | 571 | 571 | 563 | -36.0468 | -12.1069 | **23.9399** | 23.8898 / 23.9249 | 563 / **23.9000** / **0.0399** | **562 / 0.0899** |
| `LRA-04` | 90.0s | 871 | 871 | 871 | -30.0000 | -12.0000 | **18.0000** | 18.0000 / 18.0000 | 871 / **18.0000** / 0.0000 | 871 / 0.0000 |
| `LRA-05` | 45.0s | 421 | 421 | 421 | -21.0076 | -18.1471 | **2.8604** | 2.8604 / 2.8604 | 421 / **2.9000** / 0.0396 | 421 / 0.0396 |
| `LRA-06` | 180.0s | 1771 | 1771 | 1771 | -12.3896 | -11.2741 | **1.1155** | 1.1155 / 1.1155 | 1771 / **1.1000** / 0.0155 | 1771 / 0.0155 |
| `LRA-07` | 300.0s | **2971** | **2971** | **2000** | -22.0000 | -10.0000 | **12.0000** | 12.0000 / 12.0000 | 2000 / **12.0000** / 0.0000 | 2000 / 0.0000 |
| `LRA-08` | 120.0s | **1171** | **1171** | **800** | -28.0000 | -14.0000 | **14.0000** | 14.0000 / 14.0000 | 800 / **14.0000** / 0.0000 | 800 / 0.0000 |
| `LRA-09` | 60.0s | 571 | 571 | 571 | -12.9828 | -12.9828 | **0.0000** | 0.0000 / 0.0000 | 571 / **0.0000** / 0.0000 | 571 / 0.0000 |
| `LRA-10` | 75.0s | 721 | 721 | 721 | -23.2994 | -17.9159 | **5.3835** | 5.3835 / 5.3835 | 721 / **5.3500** / 0.0335 | 721 / 0.0335 |
| `LRA-11` | 90.0s | 871 | 871 | 871 | -53.7920 | -35.7053 | **18.0867** | 18.0867 / 18.0867 | 871 / **18.0500** / 0.0367 | 871 / 0.0367 |
| `LRA-12` | 5.0s | 21 | 21 | 21 | -21.0786 | -18.3031 | **2.7755** | 2.7755 / 2.7755 | 21 / **2.7500** / 0.0255 | 21 / 0.0255 |
| `LRA-13` | 3.5s | 6 | 6 | 6 | -21.1758 | -20.2935 | **0.8824** | 0.7059 / 0.7500 | 6 / **0.9000** / 0.0176 | 6 / 0.0176 |
| `LRA-14` | 30.0s | **271** | **129** | **127** | -36.9005 | -22.3678 | **14.5327** | 14.4452 / 14.2887 | 127 / **14.5500** / 0.0173 | 127 / 0.0173 |
| `LRA-15` | 50.0s | 471 | 471 | 471 | -28.0000 | -12.0000 | **16.0000** | 16.0000 / 16.0000 | 471 / **16.0000** / 0.0000 | 471 / 0.0000 |
| `LRA-16` | 100.0s | 971 | 971 | 971 | -30.4698 | -16.8436 | **13.6262** | 13.6222 / 13.6242 | 971 / **13.6500** / 0.0238 | 971 / 0.0238 |

- **Exact Summary (`[OFFLINE CALCULATION EXECUTED]`):** Proposed self-consistent `HistGam`: `MaxError = 0.0399 LU`, `RMSE = 0.0219 LU`; Hybrid straddling (`LRA-03`): `MaxError = 0.0899 LU`, `RMSE = 0.0298 LU`. Why `LRA-07` has `N_total = 2,971` and `N_rel = 2,000`: $S_{\text{ung}} = -14.5101\text{ LUFS} \implies \Gamma_{\text{LRA}} = -34.5101\text{ LUFS}$ gates out all `971` pure `-35.0 LUFS` windows (`j = 0..970`) while retaining all `29` `-35/-22` transition windows + `1,971` higher-level windows = `2,000`. Similarly on `LRA-08`, $\Gamma_{\text{LRA}} = -38.4951\text{ LUFS}$ gates out all `371` pure `-42.0 LUFS` windows (`1171 -> 800`).

---

## 5. True Peak (`OD-5`) & S3 Hybrid LF Spectral Bank (`OD-3`)

### 5.1 True Peak (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`)
- `x(t) = sin(2*pi*(Fs/4)*t + pi/4)` gives True Peak `0.0000 dBTP`, Sample Peak `-3.0103 dBFS`, overshoot `+3.0103 dB`; sample-normalized `{+1,+1,-1,-1}` (`0.0000 dBFS`) yields `+3.0103 dBTP`.
- Polyphase 48-tap 4x FIR: `48/4 = 12` taps/phase $\implies 48\text{ MAC/ch} = \mathbf{96\text{ MAC/stereo frame}} = \mathbf{18.432\text{ M MAC/s}}$ (`36.864 MFLOP/s` @ 192 kHz, Interp A) vs `73.728 M MAC/s` (Interp B $4\times$ overcount). **C++ coding STRICTLY BLOCKED pending official ITU-R BS.1770-4 Table 4 transcription.**

### 5.2 S3 Hybrid Spectral Bank (`[MATHEMATICALLY DERIVED]` / `[OFFLINE CALCULATION EXECUTED]` / `[NOT TESTED]`)
> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

- **Transfer Equations (`[MATHEMATICALLY DERIVED]`):** Decimation $D \in \{16, 32, 64\}$ to $F_{s,\text{lf}} \in \{2756.25, 3000.0\}\text{ Hz}$; 8th-order Butterworth anti-aliasing LPF ($4$ bilinear DF2T `double` biquads, $f_c = 300.0\text{ Hz}$); 9 6th-order Butterworth BPFs (`3` DF2T `double` biquads/band, $m = -16 \dots -8$, $f_c = 1000 \cdot 10^{m/10}$: exact centers `25.12, 31.62, 39.81, 50.12, 63.10, 79.43, 100.00, 125.89, 158.49 Hz`; `-3 dB` span `[22.39, 177.83] Hz`).
- **Dual Pole Margins (`[OFFLINE CALCULATION EXECUTED]`):**
  - **LPF (`300 Hz`):** `min(1 - |p|) = 0.001913` @ `192 kHz` (`0.008302` @ 44.1k, `0.007630` @ 48k, `0.004160` @ 88.2k, `0.003823` @ 96k, `0.002082` @ 176.4k).
  - **BPF (`25.12 Hz`):** `min(1 - |p|) = 0.002729` (`0.00273` @ `3000 Hz`; `0.002970` @ `2756.25 Hz`).
- **`k=1` Folding Attenuation & Droop (`[OFFLINE CALCULATION EXECUTED]`):** Passband droop `0.000160 dB` @ `158.49 Hz` (`0.001009 dB` @ `177.83 Hz`); `[2578.42, 2934.08] Hz` attenuation `>= 150.25 dB` (`44.1k`), `>= 149.67 dB` (`88.2k`), `>= 149.53 dB` (`176.4k`); `[2822.17, 3177.83] Hz` attenuation `>= 156.54 dB` (`48k`), `>= 155.95 dB` (`96k`), `>= 155.80 dB` (`192k`). C++ runtime filter execution remains **`[NOT TESTED]`**.
- **Reduction Ratio @ 192 kHz:** `51.840 M MAC/s` $\div$ (`7.680 M + 0.810 M = 8.490 M MAC/s`) = **`6.1060x` (`6.11x`)**.

---

## 6. Frozen 50-Parameter Cross-Document Consistency Matrix (REV 3.9)

| # | Parameter | Authoritative Reconciled Value (REV 3.9) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (referenced, not locally verified); `64/64` ZIP SHA-256 matched | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Provenance Separation | `.git` absent (`exit 128`); `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.` | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Host Shell Environment | Container `GNU bash 5.2.15(1)-release (x86_64-pc-linux-gnu)`; Apple Bash `3.2.57` absent | Shell | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Dynamic Mono ↔ Stereo Rule | Zero-fill ch1 in `SpscAudioRingBuffer`; zero ch1 IIR/FIR/STFT delay on `1->2`; disable stereo metrics on `1` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 7 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 8 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`32..1024` is user I/O menu setting only) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 9 | Mathematical Callback Endpoints | `1024@44.1k = 23.2200 ms`; `4096@44.1k = 92.8798 ms` (theoretical test endpoints, not observed traces) | ms | `[MATHEMATICALLY DERIVED]` |
| 10 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 empirical runtime traces collected (`min/max/histogram` specified only) | Status | `[NOT TESTED]` |
| 11 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 13 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 14 | Large Buffer Admission Ceiling | `N <= audioRing_.capacity()` (`131,072` / `262,144` / `524,288` rate-scaled); `N > capacity()` dropped atomically | Frames | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16` @ 192k) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | `BlockDescriptor` Struct Size & Layout | `40` (`sampleOffset+numSamples+channelCount+flags+dawTimeSec+bpm+steadyTimestampNs`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | `steadyTimestampNs` RT Safety | `std::chrono::steady_clock::now()` (`MixingDoctorPluginUtils.hpp:16-28`); NOT C++ guaranteed lock-free; Darwin audit needed | Status | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 18 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock/edge latch only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` consumed only on admitted `N>0`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | C++20 SPSC Ordering & Mismatch Guard | `audioWritePos_(release)` sequenced-before `descWritePos_(release)` synchronizes-with `descWritePos_(acquire)`; reset on mismatch | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 21 | Discontinuity Strategy (`Strategy A`) | Clear 9 components (K-wt, S3 `31` biquads+phase, STFT `fillPos=0`, TP delay, M/S, partial `100 ms`, EMA); keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 22 | Live Transport Freshness Timeout | `150` (UI playhead TTL, orthogonal to historical eligibility) | ms | `[PROPOSED — NOT IMPLEMENTED]` |
| 23 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 24 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 25 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 26 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 27 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 28 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 29 | LRA Normative Core (EBU Tech 3342 v3.0) | `3.0 s` (`30` sub-blocks) / `<= 0.1 s` hop / `-70.0 LUFS` abs gate / `S_ungated - 20.0 LU` rel gate / `P95 - P10` | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 30 | LRA Engineering Choices (Non-Normative) | `ceil(p*N)-1`; `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, self-consistent `Gamma_LRA,hist` | Index / Bins | `[PROPOSED — NOT IMPLEMENTED]` |
| 31 | LRA 3-Stage Counts (`LRA-07/08/14`) | `LRA-07`: `N_total=2971, N_abs=2971, N_rel=2000`; `LRA-08`: `1171/1171/800`; `LRA-14`: `271/129/127` | Counts | `[OFFLINE CALCULATION EXECUTED]` |
| 32 | LRA 16-Scenario Reconciled Bounds | `HistGam`: `MaxError=0.0399 LU`, `RMSE=0.0219 LU`; Hybrid straddling (`LRA-03`): `0.0899 LU`, `RMSE=0.0298 LU` | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 33 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 `48` double literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 34 | True Peak Complexity (`Interp A` vs `B`) | Interp A (48-tap 4-phase): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); legacy Interp B overcount `73.728 M` | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 35 | S3 Frequency Span & BPF Bank (`OD-3`) | `9` bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 36 | S3 Decimation & 8th-Order LPF | `D in {16,32,64}`; `Fs_lf in {2756.25, 3000.0} Hz`; 8th-ord Butter `300 Hz`, droop `0.000160 dB` @ `158.49 Hz` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 37 | S3 `k=1` Aliasing & Dual Pole Margins | `k=1` atten `>=149.53 dB` (`176.4k`) / `>=155.80 dB` (`192k`); `min(1-|p|) LPF = 0.001913 @ 192k`, `BPF = 0.002729 @ 3k` | dB / Margin | `[MATHEMATICALLY DERIVED]` |
| 38 | S3 LF CPU Reduction Ratio | `6.1060x -> 6.11x` @ 192k (`51.840 M` vs `7.680 M LPF + 0.810 M BPF = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 39 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 40 | Baseline `BasicAnalyzer` Exact Op Count | `0.3.3`: `2.112 M bfly/s * 16 FLOP (w*=wLen)` + Hann + `213` bands = `34.416 MFLOP/s` (`35.184 M` w/ `pushSamples` @ 192k) | MFLOP/s | `[OFFLINE CALCULATION EXECUTED]` |
| 41 | Proposed STFT Dual-Ch LUT (`50%` Hann) | `51.840 MFLOP/s` (`25.920 M MAC-eq/s`) @ 192k generic `10 FLOP/bfly`; `47.232 MFLOP/s` trivial-twiddle lower bound | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 42 | Proposed STFT Packed `L+iR` (`50%`/`75%`) | `50%`: `27.648 MFLOP/s` (`13.824 M MAC-eq/s`) generic / `25.344 M` lower bound; `75%`: `55.297 MFLOP/s` @ 192k | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 43 | Post-FFT Spectral Bands & Descriptors | `8 legacy + 21 mid/high 1/3-oct + Transient Flux + Centroid/Rolloff/Flatness/Slope = 0.858 M MAC-eq/s` (`1.716 MFLOP/s` @ 192k) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 44 | Stereo Cross-Term & Sanitization | `sum(L*R) = 0.192 M MAC-eq/s` (`0.384 MFLOP/s` @ 192k); `!std::isfinite` = `384,000` checks/s | MAC-eq / Checks | `[MATHEMATICALLY DERIVED]` |
| 45 | Total Reconciled Worker DSP (@ 192k, no TP) | `Dual-Ch LUT: 40.461 M MAC-eq/s (80.922 MFLOP/s)` [REV 3.8 `39.411 M` + Post-STFT `0.858 M` + Stereo `0.192 M`]; Packed `28.365 M` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 46 | Total Reconciled Worker DSP (@ 192k, +TP A) | `Dual-Ch LUT + TP Interp A: 58.893 M MAC-eq/s (117.786 MFLOP/s)`; Packed + TP: `46.797 M MAC-eq/s` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 47 | Memory Budget Cat A / B / C (@ 192k) | Cat A: `4,259,848 B` `[EXISTING — SOURCE VERIFIED]`; Cat B: `1,555,480 B` (Proposed); Cat C: `8,192 B` (Provisional estimate) | Bytes | `[MATHEMATICALLY DERIVED]` |
| 48 | Total RAM & 65-Inst Scaling (48k vs 192k) | `@ 192k: 5,823,520 B (5.554 MiB), 65x=378,528,800 B (360.99 MiB, 2.203%/16 GiB); @ 48k: 2,505,760 B (2.390 MiB), 65x=155.33 MiB` | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 49 | Build & Install Script Audit Status | `4` scripts SHA-256 verified (`bash -n` rc 0 GNU 5.2.15); `install:172,263` logged; Apple Bash 3.2 & `SH-01..08` unrun | Shell | `[NOT EXECUTED]` |
| 50 | Hardware/Compliance Blockers & Verdict | Table 4, EBU WAV, HF K-wt, `steadyNowNs` Darwin RT, Logic 11, arm64 CPU blocked/unexecuted; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF DSP SPECIFICATION REV 3.9**
