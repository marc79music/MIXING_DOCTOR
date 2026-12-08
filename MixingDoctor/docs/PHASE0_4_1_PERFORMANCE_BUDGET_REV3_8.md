# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE BUDGET & CPU / MEMORY RECONCILIATION (REV 3.8)

- **Document ID:** `MD-PHASE-0.4.1-BUDGET-REV3_8`
- **Revision / Date:** `REV 3.8` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Target Platform:** macOS Apple Silicon (arm64 AUv2), Logic Pro 11 (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`)
- **Authorization Status:** **SPECIFICATION FREEZE ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. First-Principles STFT Complexity Reconciliation `[MATHEMATICALLY DERIVED]` & `[OFFLINE CALCULATION EXECUTED]`

### 1.1 Exact Operation Conventions (`1 MAC = 2 FLOPs`)
- **Complex Radix-2 Butterfly (twiddle LUT):** 1 complex mul (`4 mul + 2 add`) + 2 complex adds/subs (`4 add`) = **`4 mul + 6 add = 10 FLOPs/butterfly`**. An $N$-point complex FFT executes $\frac{N}{2}\log_2 N$ butterflies. Note: `BasicAnalyzer.cpp:31–64` does *not* use a twiddle LUT; it executes `w *= wLen` inside the butterfly loop (`+1 complex mul = 4 mul + 2 add`), raising cost to **`8 mul + 8 add = 16 FLOPs/butterfly`**.
- **STFT Variants Resolved (All `REV 3.0–3.7` Discrepancies Accounted):**
  1. **Normative Conservative Budget — Dual-Channel Scalar LUT Complex Radix-2 (`50%` Hann overlap, `hop = N/2`, `fps = 2 Fs / N`):**
     * Butterflies/s (2 ch): $2 \times \frac{2 F_s}{N} \times \frac{N}{2}\log_2 N = \mathbf{2 F_s \log_2 N}$ (`4.992 M bfly/s` @ 192 kHz, $N=8192$).
     * FFT FLOPs/s: $10 \times 2 F_s \log_2 N = 20 F_s \log_2 N$ (`49.920 MFLOP/s` @ 192k).
     * Hann window (stereo): $2 \times \frac{2 F_s}{N} \times N = 4 F_s$ muls/s (`0.768 MFLOP/s` @ 192k).
     * Magnitude-squared ($N/2 + 1$ bins, 2 ch): $2 \times \frac{2 F_s}{N}(N + 2)$ muls/s $+ \frac{2 F_s}{N}(N + 2)$ adds/s (`1.152 MFLOP/s` @ 192k).
     * **Total Dual-Channel LUT STFT @ 192 kHz:** **`51.840 MFLOP/s` (`21.504 M mul + 30.336 M add`) = `25.920 M MAC-eq/s`**.
  2. **Packed-Stereo Optimization Option ($L + iR$ in ONE $N$-pt Complex FFT, `50%` overlap — `REV 3.0–3.3` kernel at `hop = N/2`):**
     * Butterflies/s: $\frac{2 F_s}{N} \times \frac{N}{2}\log_2 N = \mathbf{F_s \log_2 N}$ (`2.496 M bfly/s` @ 192k) $\implies 24.960\text{ MFLOP/s}$ FFT + $4 F_s$ Hann muls + $4 F_s$ Hermitian unpack adds + $6 F_s$ mag-sq = **`27.648 MFLOP/s` (`13.824 M MAC-eq/s`)** (`46.7%` savings). Note that running Packed $L+iR$ at `75%` overlap (`hop = N/4`, original `REV 3.3` table) doubles butterflies back to $2 F_s \log_2 N$ = **`55.297 MFLOP/s` (`27.648 M MAC-eq/s`)**.
  3. **Correction to `REV 3.7` Baseline `BasicAnalyzer` Note:**
     * `PERFORMANCE_BUDGET_REV3_7.md:34` erroneously stated Phase 0.3.3 `BasicAnalyzer` (`BasicAnalyzer.cpp:31–64, 218–260`, `Nfft=2048`, `0%` overlap, `w *= wLen`) runs at `7.745 MFLOP/s @ 192 kHz`. Exact first-principles calculation (`fps = 93.75 Hz`, `2.112 M bfly/s` $\times$ `16 FLOPs` + Hann + 1023-bin accum) yields **`35.135 MFLOP/s` (`17.855 M mul + 17.280 M add`)** @ 192 kHz (or `22.463 MFLOP/s` even excluding `w *= wLen`). Thus Phase 0.4.1 LUT STFT with $4\times$ larger `8192`-pt FFT and $2\times$ (`50%`) overlap costs only `1.475x` Phase 0.3.3 `BasicAnalyzer`!

| Sample Rate | $N_{\text{fft}}$ | Dual-Ch LUT 50% (bfly/s) | Dual-Ch LUT 50% (`MFLOP/s` / `MAC-eq`) | Packed `L+iR` 50% (`MFLOP/s` / `MAC-eq`) | Packed `L+iR` 75% (`MFLOP/s`) | Baseline `BasicAnalyzer` (`N=2048`, `0%`, `w*=wLen`) |
|:---|---:|---:|---:|---:|---:|---:|
| `44,100 Hz` | `2048` | 0.970 M | **10.143 / 5.072 M** | 5.469 / 2.734 M | 10.937 M | 8.070 MFLOP/s |
| `48,000 Hz` | `2048` | 1.056 M | **11.040 / 5.520 M** | 5.952 / 2.976 M | 11.905 M | 8.784 MFLOP/s |
| `88,200 Hz` | `4096` | 2.117 M | **22.050 / 11.025 M** | 11.819 / 5.910 M | 23.638 M | 16.140 MFLOP/s |
| `96,000 Hz` | `4096` | 2.304 M | **24.000 / 12.000 M** | 12.864 / 6.432 M | 25.729 M | 17.568 MFLOP/s |
| `176,400 Hz` | `8192` | 4.586 M | **47.628 / 23.814 M** | 25.402 / 12.701 M | 50.804 M | 32.280 MFLOP/s |
| `192,000 Hz` | `8192` | 4.992 M | **51.840 / 25.920 M** | 27.648 / 13.824 M | 55.297 M | 35.135 MFLOP/s |

---

## 2. Reconciled Worker Thread DSP Budget Across All 6 Sample Rates `[MATHEMATICALLY DERIVED]`

*(Normative Conservative Dual-Ch LUT STFT Upper Bound; 1 MAC = 2 FLOPs)*

| DSP Subsystem | Closed-Form Formula | 44.1 kHz | 48.0 kHz | 88.2 kHz | 96.0 kHz | 176.4 kHz | 192.0 kHz |
|:---|:---|---:|---:|---:|---:|---:|---:|
| **K-Weighting Pre-Filter** | $2\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.882 M | 0.960 M | 1.764 M | 1.920 M | 3.528 M | 3.840 M |
| **100 ms Energy Accum** | $1\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.088 M | 0.096 M | 0.176 M | 0.192 M | 0.353 M | 0.384 M |
| **LUT STFT (Dual-Ch 50%)** | `MFLOP/s / 2` (`MAC-eq/s`) | 5.072 M | 5.520 M | 11.025 M | 12.000 M | 23.814 M | 25.920 M |
| **S3 Anti-Aliasing LPF** | $4\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 1.764 M | 1.920 M | 3.528 M | 3.840 M | 7.056 M | 7.680 M |
| **S3 9 Decimated BPFs** | $27\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_{s,\text{lf}}$ | 0.744 M | 0.810 M | 0.744 M | 0.810 M | 0.744 M | 0.810 M |
| **RMS, Sample Peak & Crest** | $2\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.176 M | 0.192 M | 0.353 M | 0.384 M | 0.706 M | 0.768 M |
| **LRA Histogram Updates** | $10\text{ hops/s} \times 1800\text{ ops} \div 2$ | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M |
| **TOTAL ACTIVE (MAC-eq/s)** | **OD-5 True Peak BLOCKED** | **8.735 M** | **9.507 M** | **17.600 M** | **19.155 M** | **36.210 M** | **39.411 M** |
| **TOTAL ACTIVE (MFLOP/s)** | **$2 \times \text{MAC-eq/s}$** | **17.471** | **19.014** | **35.199** | **38.310** | **72.419** | **78.822** |
| *True Peak Polyphase (Interp A)* | $96\text{ MAC} \times F_s$ `[UNRESOLVED — IMPLEMENTATION BLOCKED]` | 4.234 M | 4.608 M | 8.467 M | 9.216 M | 16.934 M | 18.432 M |
| **Total w/ TP Interp A (MAC-eq/s)** | Active + TP Interp A (`27.315M` active if packed STFT) | **12.969 M** | **14.115 M** | **26.067 M** | **28.371 M** | **53.144 M** | **57.843 M** |
| **Total w/ TP Interp A (MFLOP/s)** | $2 \times (\text{Active} + \text{TP}_A)$ | **25.938** | **28.230** | **52.133** | **56.742** | **106.288** | **115.686** |
| *True Peak Interp B Overcount* | $384 \times F_s$ (legacy REV 3.1/3.2 error) | 16.934 M | 18.432 M | 33.869 M | 36.864 M | 67.738 M | 73.728 M |
| **S3 LF Bank Reduction Ratio** | `Undecimated BPF / (LPF + BPF)` | **4.75x** | **4.75x** | **5.57x** | **5.57x** | **6.11x** | **6.11x** |

---

## 3. Reconciled Memory Budget (Separated Categories A / B / C @ 192 kHz Stereo)

| Category & Buffer | Exact Sizing Formula | Exact Bytes | Decimal MB | Binary MiB | Epistemic Tag |
|:---|:---|---:|---:|---:|:---|
| **Cat A1:** `SpscAudioRingBuffer` | `524,288 frames * 2 ch * 4 B` (`1,048,576 B` @ 48k) | 4,194,304 B | 4.194 MB | 4.000 MiB | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A2:** `drainL_ + drainR_` | `2,048 frames * 2 ch * 4 B` (`Track/MasterRuntime.cpp`) | 16,384 B | 0.016 MB | 0.016 MiB | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A3:** `BasicAnalyzer` (`Nfft=2048`) | `2*2048*4 + 2048*4 + 2048*8 + 1025*8` | 49,160 B | 0.049 MB | 0.047 MiB | `[EXISTING — SOURCE VERIFIED]` |
| **SUBTOTAL CAT A (@ 192k)** | *(@ 48 kHz = `1,114,120 B` = `1.063 MiB`)* | **4,259,848 B** | **4.260 MB** | **4.063 MiB** | `[EXISTING — SOURCE VERIFIED]` |
| **Cat B1:** `descRing_` Queue | `32,768 entries * 40 B` | 1,310,720 B | 1.311 MB | 1.250 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B2:** STFT Upgrade (`8192` + LUT) | `229,384 B` (frame+Hann+FFT+4k twiddle+map) `- 49,160 B` | 180,224 B | 0.180 MB | 0.172 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B3:** S3 Decimated Buffer | `4,096 frames * 2 ch * 4 B` | 32,768 B | 0.033 MB | 0.031 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B4:** S3 31 IIR Biquads | `31 * (2ch*2st*8B + 5coeff*8B = 72 B)` | 2,232 B | 0.002 MB | 0.002 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B5:** BS.1770 K-Weight + Accum | `2 stages * 72 B + 16 B` | 160 B | 0.000 MB | 0.000 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B6:** BS.1770 30-Slot Ring | `30 slots * 2 ch * 8 B` | 480 B | 0.000 MB | 0.000 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B7:** LRA Histogram | `1,800 bins * 16 B` | 28,800 B | 0.029 MB | 0.027 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B8:** True Peak FIR History | `2 ch * 12 taps * 4 B` | 96 B | 0.000 MB | 0.000 MiB | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| **SUBTOTAL CAT B (@ 192k)** | All Phase 0.4.1 incremental structures | **1,555,480 B** | **1.555 MB** | **1.483 MiB** | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat C:** Scalar Structs & Padding | `Track/MasterRuntime` fields, atomics, 64B cache padding | **8,192 B** | **0.008 MB** | **0.008 MiB** | `[PROPOSED — NOT IMPLEMENTED]` |
| **TOTAL PER INSTANCE (A+B+C)** | **@ 192 kHz (`48 kHz = 2,677,792 B` = `2.554 MiB`)** | **5,823,520 B** | **5.824 MB** | **5.554 MiB** | **`[MATHEMATICALLY DERIVED]`** |

### Multi-Instance Session Memory Scaling (@ 192 kHz `[MATHEMATICALLY DERIVED]`)
- `1 TRACK` (1): `5,823,520 B` (`5.82 MB` / **`5.55 MiB`**, `0.034%` of 16 GiB)
- `1 MASTER` (1): `5,823,520 B` (`5.82 MB` / **`5.55 MiB`**, `0.034%` of 16 GiB)
- `16 TRACK + 1 MASTER` (17): `98,999,840 B` (`99.00 MB` / **`94.41 MiB`**, `0.578%` of 16 GiB)
- `32 TRACK + 1 MASTER` (33): `192,176,160 B` (`192.18 MB` / **`183.27 MiB`**, `1.123%` of 16 GiB)
- `64 TRACK + 1 MASTER` (65): `378,528,800 B` (`378.53 MB` / **`360.99 MiB`**, **`2.204%`** of 16 GiB; @ 48 kHz = `166.00 MiB`)

---

## 4. Real-Time Audio Execution Status `[EXISTING — SOURCE VERIFIED]` & `[UNRESOLVED — IMPLEMENTATION BLOCKED]`

Source verification confirms zero heap allocation, zero locks, zero syscalls, and `setLatencySamples(0)`. Physical audio-thread timing on Apple Silicon under CoreAudio priority has NOT been measured (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`).

---

## 5. Frozen 39-Parameter Cross-Document Consistency Matrix
*(Normalized verbatim across all 7 REV 3.8 documents)*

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
**END OF PERFORMANCE BUDGET REV 3.8**
