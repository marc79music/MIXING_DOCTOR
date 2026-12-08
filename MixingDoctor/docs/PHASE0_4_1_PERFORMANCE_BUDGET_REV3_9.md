# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE BUDGET & OPERATION-COUNT AUDIT (REV 3.9)

- **Document ID:** `MD-PHASE-0.4.1-BUDGET-REV3_9`
- **Revision / Date:** `REV 3.9` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit ref `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Target Platform:** macOS Apple Silicon (arm64 AUv2), Logic Pro 11 (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. First-Principles STFT Operation-Count Reconciliation `[MATHEMATICALLY DERIVED]` & `[OFFLINE CALCULATION EXECUTED]`

### 1.1 Operation-Counting Convention (`1 MAC-eq = 2 FLOPs`)
Every floating-point addition, subtraction, and multiplication counts as **1 FLOP**. Reporting **`MAC-eq/s = FLOP/s / 2`** provides a unified comparison currency alongside **transcendental calls** (`sqrt`, `log1p`, `log10`) and **non-arithmetic branch checks** (`!std::isfinite`), which are tabulated separately rather than disguised as zero cost.

### 1.2 Why `10 FLOPs/butterfly` vs `16 FLOPs/butterfly` Differ (`REV 3.8` Contradiction Resolved)
1. **Baseline `BasicAnalyzer.cpp:31–64` (`[EXISTING — SOURCE VERIFIED]`):**
   - Executes `radix2FftInPlace` at `Nfft = 2048`, `0%` overlap (`fps = Fs / 2048 = 93.75 Hz` @ 192 kHz), `2` channels $\implies 2 \times 1024 \times 11 \times 93.75 = \mathbf{2.112\text{ M butterflies/s}}$.
   - Inner loop (`lines 55–61`) executes `v = a[i+j+half]*w` (`6` FLOPs) + `u+v` (`2`) + `u-v` (`2`) + **`w *= wLen` (`6` FLOPs)** unconditionally = **`16 FLOPs/butterfly`** $\implies 33.792\text{ MFLOP/s}$ FFT @ 192 kHz.
   - Adding Hann window (`2 * 2048 * 93.75 = 0.384 MFLOP/s`) and 8-band accumulation (`BasicAnalyzer.cpp:228–236`: `213` active bins inside `[20, 20000) Hz` * `6` FLOPs * `2` ch * `93.75` = `0.240 MFLOP/s`) yields **`34.416 MFLOP/s`** (`17.208 M MAC-eq/s`). Including `pushSamples` per-sample RMS (`2` FLOPs/sample/ch = `0.768 MFLOP/s`) yields **`35.184 MFLOP/s`** (`17.592 M MAC-eq/s`) @ 192 kHz (correcting REV 3.8's `35.135 MFLOP/s` minor rounding drift).
2. **Proposed Phase 0.4.1 LUT STFT (`50%` Hann overlap, `Nfft in {2048, 4096, 8192}` `[PROPOSED — NOT IMPLEMENTED]`):**
   - Uses a precomputed twiddle LUT (`Cat B2`), eliminating `w *= wLen` completely. Applying `16 FLOPs/bfly` (`4.992M * 16 = 79.872 MFLOP/s`) was a mixed-model fallacy; generic LUT butterflies execute **`4 mul + 6 add = 10 FLOPs/butterfly`**.
   - **Generic Dual-Ch LUT Core (Conservative Budget):** `2 * Fs * log2(N) * 10` FFT (`49.920 MFLOP/s` @ 192k) + `4 * Fs` Hann (`0.768 M`) + `2 * (N/2 + 1) * 3 * fps` mag-sq (`1.152 M`) = **`51.840 MFLOP/s` (`25.920 M MAC-eq/s`)**.
   - **Trivial-Twiddle-Optimized Lower Bound:** Stage 1 (`len=2`, $w=1$) and Stage 2 (`len=4`, $w \in \{1, -j\}$) require only `0 mul + 4 add = 4 FLOPs/bfly`, saving `6 FLOPs/bfly` on `2 / log2(N)` of stages $\implies$ **`47.232 MFLOP/s` (`23.616 M MAC-eq/s`)** @ 192 kHz. Generic `10 FLOPs/bfly` remains the conservative upper bound until C++ trivial-stage unrolling exists.
   - **Packed `L+iR` LUT (`50%` overlap):** `Fs * log2(N) * 10` FFT (`24.960 M` generic / `22.656 M` trivial-opt) + `4*Fs` Hann (`0.768 M`) + `4*Fs` unpack (`0.768 M`) + `6*Fs` mag-sq (`1.152 M`) = **`27.648 MFLOP/s` (`13.824 M MAC-eq/s`)** generic (`25.344 M` lower bound; `55.297 MFLOP/s` at `75%` overlap).
   - **Post-FFT Spectral Band Accumulation & Descriptors (Explicitly Separated):** `0.5*(L+R)` stereo average + `8` legacy bands + `21` mid/high 1/3-octave bands (`200 Hz..20 kHz`) + Transient Spectral Flux (`[40 Hz, min(18k, 0.45 Fs)]`) + Spectral Centroid/Rolloff/Flatness/Slope = **`1.716 MFLOP/s` (`0.858 M MAC-eq/s`)** arithmetic + **`~0.193 M` `sqrt/log` transcendental calls/s** @ 192 kHz.

| Rate (`Hz`) | $N_{\text{fft}}$ | Dual-Ch Generic (`MFLOP/s` / `MAC-eq`) | Dual-Ch Trivial-Opt (`MFLOP/s`) | Post-FFT Bands+Desc (`MFLOP/s` / `MAC-eq`) | Packed `L+iR` 50% (`MFLOP/s` / `MAC-eq`) | Baseline `0.3.3` STFT / +RMS (`MFLOP/s`) |
|:---|---:|---:|---:|---:|---:|---:|
| `44,100` | `2048` | **10.143 / 5.072 M** | 9.085 M | 0.680 / **0.340 M** | 5.468 / 2.734 M | 8.090 / 8.266 M |
| `48,000` | `2048` | **11.040 / 5.520 M** | 9.888 M | 0.708 / **0.354 M** | 5.952 / 2.976 M | 8.784 / 8.976 M |
| `88,200` | `4096` | **22.050 / 11.025 M** | 19.933 M | 0.989 / **0.495 M** | 11.819 / 5.909 M | 15.939 / 16.292 M |
| `96,000` | `4096` | **24.000 / 12.000 M** | 21.696 M | 1.044 / **0.522 M** | 12.864 / 6.432 M | 17.328 / 17.712 M |
| `176,400` | `8192` | **47.628 / 23.814 M** | 43.395 M | 1.607 / **0.803 M** | 25.402 / 12.701 M | 31.639 / 32.345 M |
| `192,000` | `8192` | **51.840 / 25.920 M** | 47.232 M | 1.716 / **0.858 M** | 27.648 / 13.824 M | 34.416 / 35.184 M |

---

## 2. Complete Itemized Worker Thread DSP Ledger (`0` Hidden Items) `[MATHEMATICALLY DERIVED]`

Resolves REV 3.8's `39.411 M` vs `34.410 M` presentation gap (explicitly displaying `K-wt + 100ms + RMS + LRA = 5.001 M` @ 192k) AND adds the previously omitted **Post-FFT Bands/Descriptors (`0.858 M`)** and **Stereo Cross-Term `sum(L*R)` (`0.192 M`)**. All displayed rows sum directly to the totals (`±0.001 M` 3-decimal rounding noted where unrounded sum carries `.xxx6`):

| DSP Subsystem | Closed-Form Formula (`MAC-eq/s`) | 44.1 kHz | 48.0 kHz | 88.2 kHz | 96.0 kHz | 176.4 kHz | 192.0 kHz |
|:---|:---|---:|---:|---:|---:|---:|---:|
| **1. K-Weighting Pre-Filter** | $2\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.882 M | 0.960 M | 1.764 M | 1.920 M | 3.528 M | 3.840 M |
| **2. 100 ms Energy Accum** | $1\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.088 M | 0.096 M | 0.176 M | 0.192 M | 0.353 M | 0.384 M |
| **3. LUT STFT Core (Dual-Ch 50%)** | $(20 F_s \log_2 N + 4 F_s + \text{magsq})/2$ | 5.072 M | 5.520 M | 11.025 M | 12.000 M | 23.814 M | 25.920 M |
| **4. Post-FFT 29 Bands & Descriptors** | $(2(N/2+1)+a_8+a_{21}+8a_{\text{flux}}+2.5N)\text{fps}/2$ | **0.340 M** | **0.354 M** | **0.495 M** | **0.522 M** | **0.803 M** | **0.858 M** |
| **5. S3 Anti-Aliasing LPF** | $4\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 1.764 M | 1.920 M | 3.528 M | 3.840 M | 7.056 M | 7.680 M |
| **6. S3 9 Decimated BPFs** | $27\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_{s,\text{lf}}$ | 0.744 M | 0.810 M | 0.744 M | 0.810 M | 0.744 M | 0.810 M |
| **7. RMS, Sample Peak & Crest** | $2\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.176 M | 0.192 M | 0.353 M | 0.384 M | 0.706 M | 0.768 M |
| **8. Stereo Cross-Term (`sum L*R`)** | $1\text{ MAC} \times F_s$ (reuses $E_L,E_R$; $E_M+E_S=E_L+E_R$) | **0.044 M** | **0.048 M** | **0.088 M** | **0.096 M** | **0.176 M** | **0.192 M** |
| **9. LRA Histogram Updates** | $10\text{ hops/s} \times 1800\text{ ops} \div 2$ | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M |
| *Subtotal matching REV 3.8 scope* | *Items 1+2+3+5+6+7+9 (omitted 4 & 8)* | *8.735 M* | *9.507 M* | *17.600 M* | *19.155 M* | *36.210 M* | *39.411 M* |
| **TOTAL ACTIVE (w/o TP, Dual-Ch)** | **Sum of Items 1..9 (`MAC-eq/s`)** | **9.119 M** | **9.909 M** | **18.182 M** | **19.773 M** | **37.189 M** | **40.461 M** |
| **TOTAL ACTIVE (w/o TP, MFLOP/s)** | **$2 \times \text{Total Active MAC-eq/s}$** | **18.238** | **19.818** | **36.365** | **39.546** | **74.379** | **80.922** |
| *10. True Peak Polyphase (Interp A)* | $96\text{ MAC} \times F_s$ `[UNRESOLVED — IMPLEMENTATION BLOCKED]` | 4.234 M | 4.608 M | 8.467 M | 9.216 M | 16.934 M | 18.432 M |
| **TOTAL w/ TP Interp A (Dual-Ch)** | **Items 1..10 (`MAC-eq/s`)** | **13.353 M** | **14.517 M** | **26.650 M** | **28.989 M** | **54.124 M** | **58.893 M** |
| **TOTAL w/ TP Interp A (MFLOP/s)** | **$2 \times \text{Total w/ TP}$** | **26.705** | **29.034** | **53.299** | **57.978** | **108.247** | **117.786** |
| *Alternative Packed `L+iR` Total (no TP / +TP)* | *Replacing Item 3 with Packed 50%* | 6.782/11.016M | 7.365/11.973M | 13.067/21.534M | 14.205/23.421M | 26.076/43.010M | **28.365/46.797M** |
| **S3 LF Bank Reduction Ratio** | `Undecimated BPF / (LPF + BPF)` | **4.75x** | **4.75x** | **5.57x** | **5.57x** | **6.11x** | **6.11x** |

- **Non-MAC Overheads Explicitly Logged:** Sample sanitization executes $2 F_s$ `!std::isfinite` checks/s (`384,000`/s @ 192k); Momentary/Short-term circular index updates execute $< 1,000$ scalar ops/s (`< 0.001 M`).

---

## 3. Reconciled Memory Budget (`48 kHz` Bug Fixed, Categories A / B / C Separated)

Fixes REV 3.8 error (`2,677,792 B` at 48 kHz wrongly reused 192k's `Cat B = 1,555,480 B` instead of 48k's `Cat B = 1,383,448 B`):

| Category & Buffer | Exact Sizing Formula | @ 48 kHz (`N=2048`) | @ 192 kHz (`N=8192`) | Epistemic Tag |
|:---|:---|---:|---:|:---|
| **Cat A1:** `SpscAudioRingBuffer` | `131,072` (48k) / `524,288` (192k) `frames * 2 * 4 B` | 1,048,576 B | 4,194,304 B | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A2:** `drainL_ + drainR_` | `2,048 frames * 2 ch * 4 B` (`Track/MasterRuntime.cpp`) | 16,384 B | 16,384 B | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A3:** `BasicAnalyzer` (`Nfft=2048`) | `2*2048*4 + 2048*4 + 2048*8 + 1025*8` (`hpp:84-87`) | 49,160 B | 49,160 B | `[EXISTING — SOURCE VERIFIED]` |
| **SUBTOTAL CAT A** | **Existing Baseline Footprint** | **1,114,120 B** | **4,259,848 B** | `[EXISTING — SOURCE VERIFIED]` |
| **Cat B1:** `descRing_` Queue | `32,768 entries * 40 B` | 1,310,720 B | 1,310,720 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B2:** STFT Upgrade + Twiddle LUT | `8,192 B` (`1k*8 B` @ 48k) / `180,224 B` (`229,384 - 49,160` @ 192k) | 8,192 B | 180,224 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B3:** S3 Decimated Buffer | `4,096 frames * 2 ch * 4 B` | 32,768 B | 32,768 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B4:** S3 31 IIR Biquads | `31 * (2ch*2st*8B + 5coeff*8B = 72 B)` | 2,232 B | 2,232 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B5:** BS.1770 K-Weight + Accum | `2 stages * 72 B + 16 B` | 160 B | 160 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B6:** BS.1770 30-Slot Ring | `30 slots * 2 ch * 8 B` | 480 B | 480 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B7:** LRA Histogram | `1,800 bins * 16 B` | 28,800 B | 28,800 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B8:** True Peak FIR History | `2 ch * 12 taps * 4 B` | 96 B | 96 B | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| **SUBTOTAL CAT B** | **All Proposed Phase 0.4.1 Buffers** | **1,383,448 B** | **1,555,480 B** | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat C:** Scalar Structs & Padding | Provisional runtime fields/padding estimate (**not `sizeof`-measured**) | **8,192 B** | **8,192 B** | `[PROPOSED — NOT IMPLEMENTED]` |
| **TOTAL PER INSTANCE (A+B+C)** | **Single Stereo Plugin Instance** | **2,505,760 B** (`2.390 MiB`) | **5,823,520 B** (`5.554 MiB`) | **`[MATHEMATICALLY DERIVED]`** |

### Multi-Instance Session Memory Scaling (`[MATHEMATICALLY DERIVED]`)
- **@ 192 kHz (`5,823,520 B` = `5.554 MiB`/inst):** `1` inst = `5.55 MiB`; `17` (`16+1`) = `94.41 MiB`; `33` (`32+1`) = `183.27 MiB`; `65` (`64+1`) = **`378,528,800 B` (`378.53 MB` / `360.99 MiB`, `2.203%` of 16 GiB)**.
- **@ 48 kHz (`2,505,760 B` = `2.390 MiB`/inst):** `1` inst = `2.39 MiB`; `65` (`64+1`) = **`162,874,400 B` (`162.87 MB` / `155.33 MiB`, `0.948%` of 16 GiB)**.

---

## 4. Apple Silicon Real-Time & Benchmark Status `[UNRESOLVED — IMPLEMENTATION BLOCKED]`

Zero heap allocations, zero mutexes, and `setLatencySamples(0)` are verified in Phase 0.3.3 audio callbacks (`[EXISTING — SOURCE VERIFIED]`), while `steadyNowNs()` (`MixingDoctorPluginUtils.hpp:16–28`) lacks C++ standard RT lock-freedom guarantees (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`). Physical Apple Silicon M1 Pro CPU load, memory bandwidth, and CoreAudio RT timing have NOT been profiled (`[NOT TESTED]` / `[UNRESOLVED — IMPLEMENTATION BLOCKED]`).

---

## 5. Frozen 50-Parameter Cross-Document Consistency Matrix (REV 3.9)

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
**END OF PERFORMANCE BUDGET REV 3.9**
