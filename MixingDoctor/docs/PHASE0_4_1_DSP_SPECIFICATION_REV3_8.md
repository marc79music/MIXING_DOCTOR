# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.8)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_8`
- **Revision / Date:** `REV 3.8` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 files SHA-256 matched against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz` `[EXISTING — SOURCE VERIFIED]`
- **Supported Channels:** Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo `[EXISTING — SOURCE VERIFIED]`
- **Authorization Status:** **SPECIFICATION FREEZE ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Real-Time Audio Boundary, Option A Concurrency Proof & All 9 Edge Cases (`OD-1`, `OD-2`)

### 1.1 Audio-Thread Invariants & `BlockDescriptor` Layout
- **Preserved Phase 0.3.3 Guarantees (`[EXISTING — SOURCE VERIFIED]`):** Zero heap allocation, zero mutexes, zero syscalls, `setLatencySamples(0)`, `audioGate_` lock-free fence (`kAudioEnabledBit = 1ULL << 63`, `TrackRuntime.hpp:125–126`), planar `SpscAudioRingBuffer` (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k).
- **Proposed `BlockDescriptor` (40 B, `[PROPOSED — NOT IMPLEMENTED]`):**

| Field | Type | Offset | Size | Purpose |
|:---|:---|---:|---:|:---|
| `sampleOffset` | `uint64_t` | 0 | 8 B | Monotonic frame index (`0, N_0, N_0+N_1, ...`) |
| `numSamples` | `uint32_t` | 8 | 4 B | Callback frame count (`buffer.getNumSamples()`) |
| `channelCount` | `uint16_t` | 12 | 2 B | Exact active channels (`1` = Mono, `2` = Stereo) |
| `flags` | `uint16_t` | 14 | 2 B | Bits: `isPlaying`, `isBypassed`, `dawTimeValid`, `discontinuityBefore` |
| `dawTimeSec` | `double` | 16 | 8 B | Host timeline position (`seconds`) |
| `bpm` | `double` | 24 | 8 B | Host tempo (`BPM`) |
| `steadyTimestampNs` | `uint64_t` | 32 | 8 B | Monotonic callback timestamp (`steady_clock`) |

- **`descRing_` (`[PROPOSED — NOT IMPLEMENTED]`):** `32,768` (`2^15`) slots = `1,310,720 B` (`1.250 MiB`), SPSC power-of-2 bitmask ring.

### 1.2 Formal Option A SPSC Concurrency Proof (11-Point Verification) `[PROPOSED — NOT IMPLEMENTED]`
Option A eliminates the baseline `kDoubleChunkFrames = 512` truncation defect (`TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281`):
1. **Single-Writer Ownership:** `audioRing_.writePos_` and `descRing_.writePos_` are modified *only* by the audio thread (`store(..., release)`); `readPos_` on both rings is modified *only* by the worker thread (`store(..., release)`), except during quiesced `prepare()`/`reset()` after `disableAudioGateAndWaitForProducers()` confirms zero in-flight producers.
2. **Monotonic Free-Space Pre-Check Proof:** When the audio thread evaluates `hasAudio = (audioRing_.availableToWrite() >= numSamples)` and `hasDesc = (descRing_.availableToWrite() >= 1)`, `w` is constant (owned by audio thread) and `r` (`readPos_.load(acquire)`) can only advance monotonically by the consumer, strictly *increasing* or preserving free space. Concurrent free-space shrinkage is impossible.
3. **Commit-Order Synchronization Across Two SPSC Queues:** Inside the admit branch:
   - Write all `numSamples` into `audioRing_` (`pushBlock` for `float`, inline `pushBlockDouble` casting `double -> float` directly into planar slots with zero stack array).
   - Store `audioWritePos_.store(w + numSamples, memory_order_release)`.
   - Populate `BlockDescriptor` and store `descWritePos_.store(dw + 1, memory_order_release)`.
   Because `audioWritePos_` release-store is sequenced-before `descWritePos_` release-store on the producer thread, acquiring `descWritePos_` on the consumer guarantees prior release-publication of all `numSamples` PCM frames.
4. **Consumer Drain Invariant & Defensive Mismatch Fallback:** Worker acquires `descRing_` **first**, pops `desc`, verifies `audioRing_.availableToRead() >= desc.numSamples`. If a corrupt mismatch ever occurred (`audioAvail < desc.numSamples`), consumer increments `descriptorAudioMismatchCount_`, resets both ring drain state & Strategy A filters, and flags a discontinuity rather than reading out-of-sync frames. For callbacks exceeding `kDrainChunkFrames` (`2048`), the worker loops in `<= 2048`-sample chunks applying `desc.isPlaying`/`desc.isBypassed` across all chunks and firing `desc.discontinuityBefore` on chunk `0` only.
5. **Drop Accounting & Overflow `discontinuityBefore` Handoff:** On overflow (`!hasAudio || !hasDesc`), write `0` audio and `0` descriptors; `droppedSamples_ += numSamples`, `++droppedAudioCallbacks_`, `discontinuityPending_ = true`. `discontinuityPending_` is consumed (`exchange(false)`) *solely* inside the admit branch of a subsequent non-zero callback so consecutive drops never lose the pending discontinuity bit.

### 1.3 Normative Handling of All 9 Audio-Boundary Edge Cases `[PROPOSED — NOT IMPLEMENTED]`

| # | Edge Case | Exact Option A & Worker Handling |
|:---|:---|:---|
| 1 | `0`-length callback (`numSamples == 0`) | Updates live `PlayheadSnapshot` seqlock & `isBypassed_`; latches any Play/Bypass edge into `discontinuityPending_`; writes `0` audio & `0` descriptors (`0` orphans). |
| 2 | Large callback (`N > 4096`) | Admitted atomically if `N <= audioRing_.capacity()` (`<= 131,072`); drained in `<= 2048`-sample worker sub-loops carrying one descriptor. If `N > capacity()`, cleanly dropped as overflow. |
| 3 | Mono (`numChannels == 1`) | `desc.channelCount = 1`; BS.1770 uses $C=1$ (`G_L = 1.0`, NO $+3.01\text{ dB}$ stereo doubling); stereo correlation disabled (`valid=0`); UI RMS/Peak mirrored safely. |
| 4 | Stereo (`numChannels == 2`) | `desc.channelCount = 2`; `G_L = G_R = 1.0`; full stereo & phase analysis active. |
| 5 | Dynamic `Mono <-> Stereo` | `desc.channelCount` tracked per block; channel-mode transitions zero ch1 delay lines on `1 -> 2` transition. |
| 6 | Non-finite (`NaN`, `+-Inf`) | Clamped to `0.0f` before IIR/FIR/STFT on worker thread; increments `nonFiniteSampleCount_`. |
| 7 | Audio ring overflow (`audioFree < N`) | Drop-both atomically; `droppedSamples += N`, `++droppedAudioCallbacks`, `discontinuityPending = true`. |
| 8 | Descriptor ring overflow (`descFree == 0`) | Drop-both atomically; `droppedSamples += N`, `++droppedAudioCallbacks`, `discontinuityPending = true`; zero orphan PCM frames. |
| 9 | Concurrent `prepare()` / `release()` | `lifecycleMutex_` -> `disableAudioGateAndWaitForProducers()` drains in-flight RT callbacks before resetting rings & `discontinuityPending_` under `dspMutex_`. |

---

## 2. Tripartite Historical Eligibility & Strategy A Discontinuity Policy (`OD-2`) `[PROPOSED — NOT IMPLEMENTED]`

- **Historical Block Eligibility:** $\text{eligible} = \text{desc.isPlaying} \land \neg\text{desc.isBypassed} \land \neg\text{bufferCorrupt}$. Evaluated historically per dequeued descriptor (`TRACK` & `MASTER` unified, fixing `MasterRuntime.cpp:216, 232, 376–385`). Missing `dawTimeValid` never gates accumulation (`TIME-02`).
- **Live Freshness (`150 ms`):** Independent UI transport telemetry timeout.
- **Discontinuity Triggers:** `desc.discontinuityBefore` (prior overflow, `isPlaying` `0->1`, `!isBypassed <-> isBypassed` edge, negative DAW jump $\Delta t < 0$, or forward jump $|\Delta t - \Delta t_{\text{exp}}| > 0.5\text{ s}$).

| Component / DSP State | Strategy A Action | Exact Architectural Justification |
|:---|:---|:---|
| **1. Integrated Loudness ($I$ accumulators)** | **PRESERVED UNTOUCHED** | Programme-long loudness accumulates continuously across stops, seeks, and bypass edges. |
| **2. LRA Histogram (`1,800` bins & count)** | **PRESERVED UNTOUCHED** | Long-term dynamic range persists across playback discontinuities. |
| **3. Active Partial `100 ms` Sub-Block** | **DISCARDED & ZEROED** | Prevents mixing discontiguous pre-jump and post-jump energy into a single `100 ms` cell. |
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
- **K-Weighting Pre-Filter (`48 kHz` Tables 1–2 exact vs higher rates `[OFFLINE CALCULATION EXECUTED]`):** At `48 kHz`, BS.1770-4 Tables 1–2 give $b_1 = [1.535124859587, -2.691696189406, 1.198392810853]$, $a_1 = [1, -1.690659293182, 0.732480774216]$ and $b_2 = [1, -2, 1]$, $a_2 = [1, -1.990047454834, 0.990072250366]$. Prewarped bilinear transform across `44.1–192 kHz` exhibits $\le 0.0361\text{ dB}$ deviation from `48 kHz` over `50 Hz..20 kHz` (`20..40 kHz` calibration open under Reservation 3).

### 3.2 Analytical Proof of `LUFS-01` & `LUFS-09` `[MATHEMATICALLY DERIVED]` & `[OFFLINE CALCULATION EXECUTED]`
- **`LUFS-01` (`10s @ -23 + 20s @ -40`, $F_s = 48\text{ kHz}$, $J = 297$):**
  With $p_{-23} = 10^{(-23+0.691)/10}$ and $p_{-40} = 10^{(-40+0.691)/10}$:
  * $j=0 \dots 96$ (`97`): `-23.0000 LUFS`; $j=97$ (`0.75/0.25`): **`-24.2206 LUFS`**; $j=98$ (`0.50/0.50`): **`-25.9245 LUFS`**; $j=99$ (`0.25/0.75`): **`-28.7681 LUFS`**; $j=100 \dots 296$ (`197`): `-40.0000 LUFS`.
  * $L_{\text{ungated}} = \mathbf{-27.6220\text{ LUFS}}$, $\Gamma_{\text{rel}} = \mathbf{-37.6220\text{ LUFS}}$, $|J_{\text{rel}}| = 100$ (all 3 mixed windows retained) $\implies I_0 = \mathbf{-23.0643\text{ LUFS}}$.
  * **Why `+512` @ 48 kHz yields `0.0377 LU`:** Shifting boundary $+512$ samples places `512/19200` of `-23 LUFS` into window $j=100$, raising $l_{100}$ from `-40.0000` to **`-36.3642 LUFS`** $> \Gamma_{\text{rel}}$ (`101` retained windows), pulling $I$ to `-23.1020 LUFS` (`|dI| = 0.0377 LU`).
- **`LUFS-09` Analytical Proof (`0.964772 LU` Shift Invariance):**
  A `100 ms` (`4800`-sample) burst at `-10 LUFS` on a `-40 LUFS` bed intersects **4** `400 ms` windows (`1/4` energy each) when hop-aligned ($\delta = 0$), giving $I_0 = -16.0076\text{ LUFS}$, $\Gamma_{\text{rel}} = -39.4696\text{ LUFS}$. For ANY sub-hop shift $3 \le \delta \le 4797$ samples @ 48 kHz (`512`, `1024`, `4096` all lie inside this interval), the burst straddles **5** `400 ms` windows, and even the smallest edge slice $\ge 3/19200$ exceeds $\Gamma_{\text{rel}}$. Total burst energy is preserved across **5** retained windows instead of **4**: $10\log_{10}(4/5) \approx -0.9691\text{ LU}$ (exact with `-40` bed = **`0.964772 LU` = `0.9648 LU`**, dropping back to `0.0002 LU` at $\delta=1..2$ and `0.0000 LU` at $\delta = 4800$).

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

## 4. Metric D — EBU Tech 3342 v3.0 LRA Independent Re-Audit (`OD-6`)

### 4.1 Algorithm & Gate-Straddling Reconciliation `[MATHEMATICALLY DERIVED]` & `[OFFLINE CALCULATION EXECUTED]`
- **Short-Term & Gating:** `3.0 s` windows (`30` $\times$ `100 ms` sub-blocks), `100 ms` hop; pre-gate raw $S_j > -70.0\text{ LUFS}$ before histogram binning (`1,800` bins over `[-70.0, +20.0]`, width `0.05 LU`, center $c_i = -70.0 + (i+0.5)\cdot 0.05$).
- **Percentile Rule (`EBU Tech 3342 v3.0` order statistics):** Nearest-rank 0-based indices $k_{10} = \lceil 0.10 N \rceil - 1$, $k_{95} = \lceil 0.95 N \rceil - 1$. *(Alternative order statistics `floor(p*(N-1))` and linear interpolation match within `0.05..0.24 LU` for $N \ge 21$, diverging by `0.13..0.18 LU` only at extreme $N=6$ `LRA-13`.)*
- **Gate Consistency Freeze (Resolving `LRA-03` `0.0399` vs `0.0899 LU`):**
  1. **Normative Self-Consistent Histogram Mode (`Gamma_LRA,hist`):** Compute $S_{\text{ungated,hist}}$ from bin centers $c_i$ and test $c_i > \Gamma_{\text{LRA,hist}}$. On `LRA-03`, $\Gamma_{\text{LRA,hist}} = -38.8843\text{ LUFS} < c_{622} (-38.8750)$, retaining all `563` blocks $\implies$ `MaxError = 0.0399 LU`, `RMSError = 0.0219 LU`.
  2. **Hybrid Mode Hazard (`Gamma_LRA,exact` vs `c_i`):** Comparing exact unquantized $\Gamma_{\text{LRA,exact}} = -38.8710\text{ LUFS}$ against quantized `c_i` drops bin `622` (`N_h = 562`), shifting `LRA-03` error to `0.0899 LU` (`RMSE = 0.0298 LU`). REV 3.8 mandates **Mode 1 (`Gamma_LRA,hist`)** while passing `<= 0.10 LU` under both.

| ID | Duration | $N_{\text{ref}}$ | $P_{10}$ | $P_{95}$ | Ref LRA (`NR`) | Floor / Lin Ref | `HistGam` ($N_h$ / LRA / $|\Delta|$) | Hybrid (`N_h` / $|\Delta|$) |
|:---|---:|---:|---:|---:|---:|---:|:---|:---|
| `LRA-01` | 20.0s | 171 | -20.0000 | -20.0000 | **0.0000** | 0.0000 / 0.0000 | 171 / **0.0000** / 0.0000 | 171 / 0.0000 |
| `LRA-02` | 40.0s | 371 | -30.0000 | -15.0000 | **15.0000** | 15.0000 / 15.0000 | 371 / **15.0000** / 0.0000 | 371 / 0.0000 |
| `LRA-03` | 60.0s | 563 | -36.0468 | -12.1069 | **23.9399** | 23.8898 / 23.9249 | 563 / **23.9000** / **0.0399** | **562 / 0.0899** |
| `LRA-04` | 90.0s | 871 | -30.0000 | -12.0000 | **18.0000** | 18.0000 / 18.0000 | 871 / **18.0000** / 0.0000 | 871 / 0.0000 |
| `LRA-05` | 45.0s | 421 | -21.0076 | -18.1471 | **2.8604** | 2.8604 / 2.8604 | 421 / **2.9000** / 0.0396 | 421 / 0.0396 |
| `LRA-06` | 180.0s | 1771 | -12.3896 | -11.2741 | **1.1155** | 1.1155 / 1.1155 | 1771 / **1.1000** / 0.0155 | 1771 / 0.0155 |
| `LRA-07` | 300.0s | 2000 | -22.0000 | -10.0000 | **12.0000** | 12.0000 / 12.0000 | 2000 / **12.0000** / 0.0000 | 2000 / 0.0000 |
| `LRA-08` | 120.0s | 800 | -28.0000 | -14.0000 | **14.0000** | 14.0000 / 14.0000 | 800 / **14.0000** / 0.0000 | 800 / 0.0000 |
| `LRA-09` | 60.0s | 571 | -12.9828 | -12.9828 | **0.0000** | 0.0000 / 0.0000 | 571 / **0.0000** / 0.0000 | 571 / 0.0000 |
| `LRA-10` | 75.0s | 721 | -23.2994 | -17.9159 | **5.3835** | 5.3835 / 5.3835 | 721 / **5.3500** / 0.0335 | 721 / 0.0335 |
| `LRA-11` | 90.0s | 871 | -53.7920 | -35.7053 | **18.0867** | 18.0867 / 18.0867 | 871 / **18.0500** / 0.0367 | 871 / 0.0367 |
| `LRA-12` | 5.0s | 21 | -21.0786 | -18.3031 | **2.7755** | 2.7755 / 2.7755 | 21 / **2.7500** / 0.0255 | 21 / 0.0255 |
| `LRA-13` | 3.5s | 6 | -21.1758 | -20.2935 | **0.8824** | 0.7059 / 0.7500 | 6 / **0.9000** / 0.0176 | 6 / 0.0176 |
| `LRA-14` | 30.0s | 127 | -36.9005 | -22.3678 | **14.5327** | 14.4452 / 14.2887 | 127 / **14.5500** / 0.0173 | 127 / 0.0173 |
| `LRA-15` | 50.0s | 471 | -28.0000 | -12.0000 | **16.0000** | 16.0000 / 16.0000 | 471 / **16.0000** / 0.0000 | 471 / 0.0000 |
| `LRA-16` | 100.0s | 971 | -30.4698 | -16.8436 | **13.6262** | 13.6222 / 13.6242 | 971 / **13.6500** / 0.0238 | 971 / 0.0238 |

---

## 5. True Peak (`OD-5`) & S3 Hybrid LF Spectral Bank (`OD-3`)

### 5.1 True Peak (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`)
- `x(t) = sin(2*pi*(Fs/4)*t + pi/4)` has True Peak `0.0000 dBTP`, Sample Peak `-3.0103 dBFS`, overshoot `+3.0103 dB`. Sample-normalized `{+1,+1,-1,-1}` (`0.0000 dBFS`) yields `+3.0103 dBTP`.
- Polyphase 48-tap 4x FIR: `48/4 = 12` taps/phase $\implies 48\text{ MAC/ch} = \mathbf{96\text{ MAC/stereo frame}} = \mathbf{18.432\text{ M MAC/s}}$ (`36.864 MFLOP/s` @ 192 kHz, Interp A) vs `73.728 M MAC/s` (Interp B $4\times$ overcount). **C++ coding STRICTLY BLOCKED pending official ITU-R BS.1770-4 Table 4 transcription.**

### 5.2 S3 Hybrid Spectral Bank (`[MATHEMATICALLY DERIVED]` / `[PROPOSED — NOT IMPLEMENTED]`)
> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

- **Band Definitions & Label Reconciliation:** 9 fractional-octave bands (`m = -16 .. -8`), 6th-order Butterworth BPFs (`3` cascaded bilinear DF2T `double` biquads/band; exact coefficients in `REV3_1.md:185–204`):
  * Exact IEC 61260 base-10 centers ($1000 \cdot 10^{m/10}$): **`25.12, 31.62, 39.81, 50.12, 63.10, 79.43, 100.00, 125.89, 158.49 Hz`** (`"25–160 Hz"` is nominal IEC label shorthand).
  * Overall `-3.01 dB` passband edges ($f_c \cdot 10^{\pm 1/20}$): **`[22.39, 177.83] Hz`** (`22.3872 .. 177.8279 Hz`). Min pole distance `1 - |p| = 0.00273` (`25.12 Hz` @ `3000 Hz`).
- **Anti-Aliasing LPF & Folding-Interval Sweep:** 8th-order Butterworth (`4` biquads/ch, $f_c = 300.0\text{ Hz}$, min `1 - |p| = 0.00191` @ 192k), `500 Hz` attenuation `35.50–35.52 dB`, passband droop `0.000160 dB` @ `158.49 Hz` (`0.001009 dB` @ `177.83 Hz`), folding attenuation across all $k = 1..D/2$ zones (`[k*Fs_lf - 177.83, k*Fs_lf + 177.83]`):
  * `44.1 / 88.2 / 176.4 kHz` (`Fs_lf = 2756.25 Hz`, `D = 16/32/64`): `[2578.42, 2934.08] Hz` attenuation **`150.25–159.47 dB`** (`44.1k`), **`149.67–158.71 dB`** (`88.2k`), **`149.53–158.52 dB`** (`176.4k`).
  * `48 / 96 / 192 kHz` (`Fs_lf = 3000.00 Hz`, `D = 16/32/64`): `[2822.17, 3177.83] Hz` attenuation **`156.54–165.00 dB`** (`48k`), **`155.95–164.25 dB`** (`96k`), **`155.80–164.06 dB`** (`192k`).
- **Reduction Ratio @ 192 kHz:** `51.840 M MAC/s` (undecimated BPFs) $\div$ (`7.680 M LPF + 0.810 M BPFs = 8.490 M MAC/s`) = **`6.1060x` (`6.11x`)**.

---

## 6. Frozen 39-Parameter Cross-Document Consistency Matrix
*(Identical verbatim across all 7 REV 3.8 files — see `PHASE0_4_1_REPOSITORY_AUDIT_REV3_8.md` Section 5 for full 39-row table; key frozen values: `LUFS-01 = -23.0643 LUFS`, `LUFS-09 = 0.9648 LU`, `LRA MaxError = 0.0399 / 0.0899 LU`, `STFT Dual-LUT = 51.840 MFLOP/s`, `Active Worker = 39.411 M MAC-eq/s`, `Total RAM = 5,823,520 B = 5.554 MiB`, `Verdict = B`.)*

*(Full 39-Row Matrix)*

| # | Parameter | Authoritative Reconciled Value (REV 3.8) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (64/64 ZIP SHA-256) | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Host Shell Env | `.git` absent (`exit 128`); container GNU bash `5.2.15` (no Apple Bash `3.2.57`) | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`1..4096+`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 7 | Callback Duration Extremes (78-Cell) | Logic live max `23.2200 ms` (`1024@44.1k`); offline `92.8798 ms` (`4096@44.1k`) | ms | `[MATHEMATICALLY DERIVED]` |
| 8 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 runtime traces (`min/max/histogram` specified only) | Status | `[NOT TESTED]` |
| 9 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 10 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 11 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16`) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 13 | `BlockDescriptor` Struct Size | `40` (`u64+u32+u16+u16+f64+f64+u64`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 14 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` on next admit) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | SPSC Ring Ordering & Mismatch Guard | Producer `release` audio before `desc`; consumer `acquire` `desc` first; defensive reset on mismatch | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | Discontinuity Strategy (`Strategy A`) | Clear K-wt, S3 (`31` biquads + phase), STFT (`fillPos=0`), TP delay, M/S, partial `100 ms`, EMA; keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 18 | Live Transport Freshness Timeout | `150` (UI playhead TTL, orthogonal to historical eligibility) | ms | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 21 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 22 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 23 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 24 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 25 | LRA Window, Hop & Relative Gate | `3.0 s` (`30` sub-blocks) / `100 ms` / `S_ungated - 20.0 LU` (EBU Tech 3342 v3.0) | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 26 | LRA Percentile & Histogram Norm | `ceil(p*N)-1`; `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, `Gamma_LRA,hist` bin-consistent | Index / Bins | `[MATHEMATICALLY DERIVED]` |
| 27 | LRA 16-Scenario Reconciled Bounds | `HistGam`: `MaxError=0.0399 LU`, `RMSE=0.0219 LU`; Hybrid straddling (`LRA-03`): `0.0899 LU` (`<=0.10 LU`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 28 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 48 literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 29 | True Peak Complexity (Interp A vs B) | Interp A (48-tap 4-phase): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); Interp B overcount `73.728 M` | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 30 | S3 Frequency Span & BPF Bank (`OD-3`) | 9 bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 31 | S3 Decimation, LPF & Aliasing Bounds | `D in {16,32,64}`; 8th-ord Butter `300 Hz`; `k=1` `[2578.42,2934.08]`/`[2822.17,3177.83]` atten `>=149.53 dB`; `min(1-|p|)=0.00273` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 32 | S3 LF CPU Reduction Ratio | `6.1060x` -> `6.11x` @ 192k (`51.840 M` vs `7.680 M + 0.810 M = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 33 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 34 | STFT Architecture & First Principles | Dual-ch LUT 50%: `51.840 MFLOP/s` (`25.920 M MAC-eq/s`); Packed `L+iR` 50%: `27.648 MFLOP/s`; Baseline `0.3.3`: `35.135 MFLOP/s` | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 35 | Total Active Worker DSP (@ 192 kHz) | `39.411 M MAC-eq/s` (`78.822 MFLOP/s`); `+TP Interp A = 57.843 M MAC-eq/s` (`27.315 M MAC-eq/s` packed) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 36 | Memory Budget Cat A / B / C (@ 192k) | Cat A: `4,259,848 B`; Cat B: `1,555,480 B`; Cat C: `8,192 B` | Bytes | `[MATHEMATICALLY DERIVED]` |
| 37 | Total RAM & 65-Inst Scaling (@ 192k) | `5,823,520 B` (`5.824 MB` / `5.554 MiB`); 65-inst `378,528,800 B` (`360.99 MiB`, `2.204%` / 16 GiB) | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 38 | Build & Install Script Audit Status | 4 scripts SHA-256 verified (`bash -n` rc 0 GNU 5.2.15); `install:172,263` logged; Apple Bash 3.2 & `SH-01..08` unrun | Shell | `[NOT EXECUTED]` |
| 39 | Hardware/Compliance & Final Verdict | Native arm64, Logic Pro 11, EBU WAV `[NOT TESTED]`; Apple Silicon CPU unmeasured; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF DSP SPECIFICATION REV 3.8**
