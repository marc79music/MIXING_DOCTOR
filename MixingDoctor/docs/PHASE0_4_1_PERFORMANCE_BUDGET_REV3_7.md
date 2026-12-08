# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE BUDGET & CPU / MEMORY RECONCILIATION (REV 3.7)

- **Document ID:** `MD-PHASE-0.4.1-BUDGET-REV3_7`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 non-doc files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Target Platform:** macOS Apple Silicon (arm64 AUv2), Logic Pro 11 (`[NOT YET BENCHMARKED ON PHYSICAL HARDWARE]`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

- **`[EXISTING — SOURCE VERIFIED]`** *(Cat A)* — Existing Phase 0.3.3 buffer sizes and audio-thread constraints verified directly in source files.
- **`[PROPOSED — NOT IMPLEMENTED]`** *(Cat F)* — Proposed Phase 0.4.1 incremental allocations and DSP pipelines.
- **`[MATHEMATICALLY DERIVED]`** *(Cat B/C)* — Exact closed-form operation counts (`mul`, `add`, `FLOPs`, `MAC-eq`) and byte-exact memory sums.
- **`[NOT TESTED]` / `[UNRESOLVED — IMPLEMENTATION BLOCKED]`** *(Cat G)* — No Phase 0.4.1 C++ code exists; zero macOS Instruments timings exist (REV 3.6 `"~0.34 us"` removed).

---

## 1. Mathematical Definitions & STFT / Memory Reconciliations `[MATHEMATICALLY DERIVED]`

### 1.1 Operation Units (`1 MAC = 2 FLOPs`)
- **1 MAC (Multiply-Accumulate):** $a \leftarrow a + (b \times c)$ equals **2 floating-point operations (2 FLOPs)** (1 multiply + 1 add).
- **MAC-Equivalent (`MAC-eq`):** For non-MAC kernels such as Radix-2 FFT butterflies and comparisons, $\text{MAC-eq} = \text{FLOPs} / 2$, reported **alongside** exact real `mul/s`, `add/s`, and `FLOP/s` so complexity is unambiguous.

### 1.2 Root-Cause Resolution of REV 3.6 STFT Undercount
REV 3.6 reported STFT complexity via `2 * Fs * log2(N_fft)` (`4.992 M` @ 192 kHz), which actually counts **complex Radix-2 butterflies per second** across 2 stereo channels at 50% overlap — **NOT FLOPs or MACs/s**!
- Exact conservative scalar LUT Radix-2 Complex FFT (`N_fft in {2048, 4096, 8192}`, 50% Hann overlap, fps $= 2 F_s / N_{\text{fft}}$, precomputed Hann & twiddle LUT):
  * Hann windowing per channel: $N_{\text{fft}}$ real muls
  * Complex Radix-2 FFT ($\frac{N_{\text{fft}}}{2}\log_2 N_{\text{fft}}$ butterflies/ch): $4$ real muls $+ 6$ real adds $= 10$ FLOPs/butterfly $\implies 2 N_{\text{fft}}\log_2 N_{\text{fft}}$ muls $+ 3 N_{\text{fft}}\log_2 N_{\text{fft}}$ adds
  * Magnitude-squared ($N_{\text{fft}}/2 + 1$ bins/ch): $N_{\text{fft}} + 2$ real muls $+ \frac{N_{\text{fft}}}{2} + 1$ real adds
- **@ 192 kHz ($N_{\text{fft}}=8192, \text{fps}=46.875\text{ Hz}$, stereo):**
  $$\text{Muls/s} = 21.504\text{ M/s}, \quad \text{Adds/s} = 30.336\text{ M/s} \implies \mathbf{51.840\text{ MFLOP/s}} = \mathbf{25.920\text{ M MAC-eq/s}}$$
  *(Note: Existing Phase 0.3.3 `BasicAnalyzer` uses 0% overlap, `Nfft=2048`, and inline `w *= wLen` rotation (`BasicAnalyzer.cpp:31–64`), yielding $3.249\text{ M mul/s} + 4.496\text{ M add/s} = 7.745\text{ MFLOP/s}$ @ 192 kHz, replaced by Phase 0.4.1 LUT Radix-2.)*

### 1.3 S3 LF Reduction & True Peak Interpretation Reconciliation
- **S3 LF Decimation (`OD-3`):** Undecimated 9-band BPF bank alone ($27\text{ biquads} \times 5 \times 2 \times 192\text{k} = 51.840\text{ M MAC/s}$) vs. S3 Decimated ($7.680\text{ M LPF} + 0.810\text{ M BPF} = 8.490\text{ M MAC/s}$) yields exact **$6.1060\times \to 6.11\times$** reduction (`16.980 MFLOP/s`). *(Comparing against an unnecessary undecimated LPF+BPF chain $59.520\text{ M}$ would give $7.01\times$, which is excluded because LPF exists only for decimation.)*
- **True Peak (`OD-5`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`):** Interpretation A (normative 48-tap 4-phase polyphase: `12 taps/phase`, `96 MAC/stereo frame`) = **`18.432 M MAC/s` (`36.864 MFLOP/s`)** @ 192 kHz vs. legacy Interpretation B overcount = **`73.728 M MAC/s`**.

---

## 2. Reconciled Worker Thread DSP Budget Across All 6 Sample Rates `[MATHEMATICALLY DERIVED]`

*(Stereo Track or Master Worker Thread; 1 MAC = 2 FLOPs)*

| DSP Subsystem | Formula / Breakdown | 44.1 kHz | 48.0 kHz | 88.2 kHz | 96.0 kHz | 176.4 kHz | 192.0 kHz |
|:---|:---|---:|---:|---:|---:|---:|---:|
| **K-Weighting Pre-Filter** | $2\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.882 M | 0.960 M | 1.764 M | 1.920 M | 3.528 M | 3.840 M |
| **100 ms Energy Accum** | $1\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.088 M | 0.096 M | 0.176 M | 0.192 M | 0.353 M | 0.384 M |
| **LUT STFT (50% Hann, MAC-eq)** | `(Mul+Add)/2`, $N_{\text{fft}} \in \{2\text{k},4\text{k},8\text{k}\}$ | 5.072 M | 5.520 M | 11.025 M | 12.000 M | 23.814 M | 25.920 M |
| *(LUT STFT Exact MFLOP/s)* | Real mul + real add | *(10.143)* | *(11.040)* | *(22.050)* | *(24.000)* | *(47.628)* | *(51.840)* |
| *(REV 3.6 Butterfly Rate Only)* | *$2 F_s \log_2 N_{\text{fft}}$ (superseded)* | *(0.970)* | *(1.056)* | *(2.117)* | *(2.304)* | *(4.586)* | *(4.992)* |
| **S3 Anti-Aliasing LPF** | $4\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 1.764 M | 1.920 M | 3.528 M | 3.840 M | 7.056 M | 7.680 M |
| **S3 9 Decimated BPFs** | $27\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_{s,\text{lf}}$ | 0.744 M | 0.810 M | 0.744 M | 0.810 M | 0.744 M | 0.810 M |
| **RMS, Sample Peak & Crest** | $2\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.176 M | 0.192 M | 0.353 M | 0.384 M | 0.706 M | 0.768 M |
| **LRA Histogram Updates** | $10\text{ hops/s} \times 1800\text{ ops} \div 2$ | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M |
| **TOTAL ACTIVE WORKER (MAC-eq/s)** | **OD-5 True Peak BLOCKED** | **8.735 M** | **9.507 M** | **17.600 M** | **19.155 M** | **36.210 M** | **39.411 M** |
| **TOTAL ACTIVE WORKER (MFLOP/s)** | **$2 \times \text{MAC-eq/s}$** | **17.471** | **19.014** | **35.199** | **38.310** | **72.419** | **78.822** |
| *True Peak Polyphase (Interp A)* | $96\text{ MAC} \times F_s$ **[BLOCKED]** | 4.234 M | 4.608 M | 8.467 M | 9.216 M | 16.934 M | 18.432 M |
| **Total w/ TP Interp A (MAC-eq/s)** | Active + TP Interp A | **12.969 M** | **14.115 M** | **26.067 M** | **28.371 M** | **53.144 M** | **57.843 M** |
| **Total w/ TP Interp A (MFLOP/s)** | $2 \times (\text{Active} + \text{TP}_A)$ | **25.938** | **28.230** | **52.133** | **56.742** | **106.288** | **115.686** |
| *True Peak Overcount (Interp B)* | $384 \times F_s$ (legacy REV 3.1/3.2) | 16.934 M | 18.432 M | 33.869 M | 36.864 M | 67.738 M | 73.728 M |
| **S3 LF Bank Reduction Ratio** | `Undecimated BPF / (LPF + BPF)` | **4.75x** | **4.75x** | **5.57x** | **5.57x** | **6.11x** | **6.11x** |

---

## 3. Reconciled Memory Footprint (Separated Categories A / B / C)

### 3.1 Per-Instance Allocation Breakdown (@ Worst-Case 192 kHz Stereo)

| Category & Buffer | Exact Sizing Formula | Exact Bytes | Decimal MB | Binary MiB | Status |
|:---|:---|---:|---:|---:|:---|
| **Cat A1:** `SpscAudioRingBuffer` | `524,288 frames * 2 ch * 4 B` (`1,048,576 B` @ 48k) | 4,194,304 B | 4.194 MB | 4.000 MiB | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A2:** `drainL_ + drainR_` | `2,048 frames * 2 ch * 4 B` (`Track/MasterRuntime.cpp`) | 16,384 B | 0.016 MB | 0.016 MiB | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A3:** `BasicAnalyzer` baseline vectors | `Nfft=2048`: `2*2048*4 + 2048*4 + 2048*8 + 1025*8` | 49,160 B | 0.049 MB | 0.047 MiB | `[EXISTING — SOURCE VERIFIED]` |
| **SUBTOTAL CATEGORY A (@ 192k)** | *(@ 48 kHz = `1,114,120 B` = `1.0625 MiB`)* | **4,259,848 B** | **4.260 MB** | **4.063 MiB** | `[EXISTING — SOURCE VERIFIED]` |
| **Cat B1:** `BlockDescriptor` SPSC Queue | `32,768 entries * 40 B` | 1,310,720 B | 1.311 MB | 1.250 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B2:** STFT Upgrade Delta (`8192` vs `2048`) | `229,384 B` (2ch frame+Hann+FFT+twiddle LUT+map) `- 49,160 B` | 180,224 B | 0.180 MB | 0.172 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B3:** S3 Decimated Audio Buffer | `4,096 frames * 2 ch * 4 B` | 32,768 B | 0.033 MB | 0.031 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B4:** S3 IIR Biquad Bank (31 sections) | `31 * (2ch*2st*8B + 5coeff*8B = 72 B)` | 2,232 B | 0.002 MB | 0.002 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B5:** BS.1770 K-Weight + Accum | `2 stages * 72 B + 16 B` | 160 B | 0.000 MB | 0.000 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B6:** BS.1770 30-Slot 100ms Energy Ring | `30 slots * 2 ch * 8 B (double)` | 480 B | 0.000 MB | 0.000 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B7:** LRA Histogram Structure | `1,800 bins * 16 B` | 28,800 B | 0.029 MB | 0.027 MiB | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B8:** True Peak FIR Delay Line | `2 ch * 12 taps * 4 B` | 96 B | 0.000 MB | 0.000 MiB | `[BLOCKED OD-5]` |
| **SUBTOTAL CATEGORY B (@ 192k)** | All Phase 0.4.1 incremental DSP/metadata RAM | **1,555,480 B** | **1.555 MB** | **1.483 MiB** | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat C:** Fixed Runtime Structs & Atomics | Scalar fields, atomics, 64B cache padding (excludes UDS packets) | **8,192 B** | **0.008 MB** | **0.008 MiB** | `[ESTIMATED — SOURCE CONTEXT]` |
| **RECONCILED PER-INSTANCE TOTAL (A+B+C)** | **@ 192 kHz (Superseded REV 3.6 `5,640,320 B`)** | **5,823,520 B** | **5.824 MB** | **5.554 MiB** | **`[MATHEMATICALLY DERIVED]`** |

### 3.2 Multi-Instance Session Memory Scaling (@ 192 kHz) `[MATHEMATICALLY DERIVED]`

| Session Profile | Instances | Exact Bytes | Decimal MB | Binary MiB | % of 16 GiB RAM |
|:---|---:|---:|---:|---:|---:|
| **1 TRACK** (standalone) | 1 | 5,823,520 B | 5.82 MB | **5.55 MiB** | 0.034% |
| **1 MASTER** (standalone) | 1 | 5,823,520 B | 5.82 MB | **5.55 MiB** | 0.034% |
| **16 TRACK + 1 MASTER** | 17 | 98,999,840 B | 99.00 MB | **94.41 MiB** | 0.578% |
| **32 TRACK + 1 MASTER** | 33 | 192,176,160 B | 192.18 MB | **183.27 MiB** | 1.123% |
| **64 TRACK + 1 MASTER** | 65 | 378,528,800 B | 378.53 MB | **360.99 MiB** | 2.204% |

*(At 48 kHz, Cat A drops by `3,145,728 B`, giving `2,677,792 B` = `2.554 MiB` per instance and `166.00 MiB` for 65 instances.)*

---

## 4. Real-Time Audio Thread Guarantees `[EXISTING — SOURCE VERIFIED]` & `[NOT TESTED]`

- **Verified by Source Inspection:** `0` heap allocations, `0` mutex locks, `0` syscalls, `setLatencySamples(0)`. Option A (`pushBlockDouble`) requires `O(numSamples)` planar copy/cast loops with `0` stack chunk arrays (`kDoubleChunkFrames=512` eliminated).
- **Physical Execution Time Status:** **`[NOT YET BENCHMARKED ON APPLE SILICON]`** (prior REV 3.6 `"0.34 us"` value was unmeasured and is removed in REV 3.7).

---
**END OF PERFORMANCE BUDGET REV 3.7**
