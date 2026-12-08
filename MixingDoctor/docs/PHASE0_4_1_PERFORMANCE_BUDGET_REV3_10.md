# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE BUDGET & OPERATION-COUNT AUDIT (REV 3.10)

- **Document ID:** `MD-PHASE-0.4.1-BUDGET-REV3_10`
- **Revision / Date:** `REV 3.10` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit ref `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Target Platform:** macOS Apple Silicon (arm64 AUv2), Logic Pro 11 (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across all seven REV 3.10 deliverables: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`. Where evidence is absent: **`NOT VERIFIED — INSUFFICIENT EVIDENCE`**.

---

## 1. First-Principles STFT & Packed `L+iR` Operation-Count Audit `[MATHEMATICALLY DERIVED]` & `[OFFLINE CALCULATION EXECUTED]`

### 1.1 Operation-Counting Convention (`1 MAC-eq = 2 FLOPs`)
Every floating-point addition, subtraction, and multiplication counts as **1 FLOP**. Reporting **`MAC-eq/s = FLOP/s / 2`** preserves consistent comparisons alongside **transcendental calls** (`sqrt`, `log1p`, `log10`) and **branch checks** (`!std::isfinite`).

### 1.2 Correction of REV 3.9's Packed `L+iR` `4 * Fs` Unpack Undercount (`~8 * Fs` Explicit vs `~4 * Fs` Power-Folded)
For real signals $L[n], R[n]$ packed into $z[n] = L[n] + jR[n]$ and transformed via one complex $N$-point FFT $Z[k]$:
$$X_L[k] = \frac{1}{2}\big(Z[k] + Z^*[N-k]\big), \qquad X_R[k] = -\frac{j}{2}\big(Z[k] - Z^*[N-k]\big)$$
Writing $Z[k] = A + jB$ and $Z[N-k] = C + jD$ for every **positive interior bin** $k \in \{1 \dots N/2 - 1\}$ (`N/2 - 1` bins):
$$\text{Re}(X_L[k]) = 0.5(A + C), \quad \text{Im}(X_L[k]) = 0.5(B - D), \quad \text{Re}(X_R[k]) = 0.5(B + D), \quad \text{Im}(X_R[k]) = 0.5(C - A)$$
- **DC ($k=0$) and Nyquist ($k=N/2$):** Purely real extraction (`Re(Z[0]), Im(Z[0])` and `Re(Z[N/2]), Im(Z[N/2])`) requires **`0` arithmetic FLOPs**.
- **Case 1 — Full Explicit Complex Reconstruction ($X_L[k], X_R[k]$ materialized):**
  Requires `2` additions (`A+C`, `B+D`) + `2` subtractions (`B-D`, `C-A`) + `4` multiplications by `0.5` = **`8` FLOPs per interior bin**.
  At `50%` overlap (`fps = 2*Fs/N`): `8 * (N/2 - 1) * (2*Fs/N) = 8*Fs*(1 - 2/N)` FLOPs/s (**`~8 * Fs` = `1.535625 MFLOP/s` $\approx 1.536\text{ MFLOP/s}$** @ 192 kHz, $N=8192$). REV 3.9's `4 * Fs = 0.768 MFLOP/s` undercounted explicit complex reconstruction by **`2x`**!
- **Case 2 — Algebraically Power-Folded Unpack (Only $|X_L|^2, |X_R|^2$ computed; no explicit $X_L, X_R$):**
  Only if explicit $X_L, X_R$ are discarded and the `0.5^2 = 0.25` factor is absorbed into per-bin power normalization (`norm_folded = norm / 4`), unpack reduces to `4` add/sub ops per interior bin: `4*(N/2-1)*(2*Fs/N) = 4*Fs*(1 - 2/N)` (**`0.767813 MFLOP/s` $\approx 0.768\text{ MFLOP/s}$** @ 192 kHz), which matches REV 3.9's `27.648 MFLOP/s` figure.
- **Exact vs. Uniform Magnitude-Squared:** Real DC & Nyquist require `1` real square each (`4` FLOPs total across L/R DC & Nyq), while interior bins require `3` FLOPs each/ch (`6*(N/2-1)` FLOPs) $\implies (6(N/2-1)+4)\text{ fps}$ (`1.151906 MFLOP/s` @ 192k, $N=8192$, vs `1.152281 MFLOP/s` uniform `6*(N/2+1)*fps`).

### 1.3 Complete 5-Category STFT Matrix (`N = 2048, 4096, 8192`, `50%` & `75%` Overlap @ `192 kHz`) `[OFFLINE CALCULATION EXECUTED]`

| $N_{\text{fft}}$ & Overlap | (1) FFT Butterflies (`10` FLOP/bfly / Trivial-Opt) | (2) Hann Window (`2N*fps`) | (3a) Unpack Explicit (`8*(N/2-1)`) | (3b) Unpack Folded (`4*(N/2-1)`) | (4) Mag-Sq Exact (`6*(N/2-1)+4`) | Packed Total Explicit / Folded (`MFLOP/s`) | Dual-Ch Generic (`MFLOP/s`) |
|:---|---:|---:|---:|---:|---:|---:|---:|
| `2048`, `50%` (`187.5 fps`) | 21.120 / 17.666 | 0.768 | 1.535 | 0.767 | 1.152 | **24.574** / 23.807 | 44.160 |
| `2048`, `75%` (`375.0 fps`) | 42.240 / 35.333 | 1.536 | 3.069 | 1.535 | 2.303 | **49.148** / 47.614 | 88.319 |
| `4096`, `50%` (`93.75 fps`) | 23.040 / 19.585 | 0.768 | 1.535 | 0.768 | 1.152 | **26.495** / 25.727 | 48.000 |
| `4096`, `75%` (`187.5 fps`) | 46.080 / 39.170 | 1.536 | 3.071 | 1.535 | 2.304 | **52.990** / 51.455 | 96.000 |
| `8192`, `50%` (`46.875 fps`) | 24.960 / 21.505 | 0.768 | **1.536** (`1.5356`) | **0.768** (`0.7678`) | 1.152 (`1.1519`) | **28.416** (`14.208`) / 27.648 (`13.824`) | **51.840** (`25.920`) |
| `8192`, `75%` (`93.75 fps`) | 49.920 / 43.009 | 1.536 | **3.071** | **1.536** | 2.304 | **56.831** / 55.295 | 103.680 |

*(Note: Category (5) **Post-FFT 29 Bands & Descriptors** adds `1.716 MFLOP/s` = `0.858 M MAC-eq/s` arithmetic + `~0.193 M` `sqrt/log` calls/s @ 192 kHz, independent of Dual-Ch vs Packed choice; Baseline `0.3.3` `BasicAnalyzer.cpp` @ 192k = `34.416 MFLOP/s` (`35.184 M` w/ RMS) due to `16 FLOP/bfly` inline `w *= wLen` at `N=2048, 0%`.)*

### 1.4 Cross-Rate STFT Table (`50%` Hann Overlap) `[OFFLINE CALCULATION EXECUTED]`

| Rate (`Hz`) | $N_{\text{fft}}$ | Dual-Ch Generic (`MFLOP/s` / `MAC-eq`) | Dual-Ch Trivial-Opt (`MFLOP/s`) | Post-FFT Bands+Desc (`MFLOP/s` / `MAC-eq`) | Packed Explicit (`MFLOP/s` / `MAC-eq`) | Packed Folded (`MFLOP/s` / `MAC-eq`) | Baseline `0.3.3` STFT / +RMS (`MFLOP/s`) |
|:---|---:|---:|---:|---:|---:|---:|---:|
| `44,100` | `2048` | **10.143 / 5.072 M** | 9.085 M | 0.680 / **0.340 M** | **5.644 / 2.822 M** | 5.468 / 2.734 M | 8.090 / 8.266 M |
| `48,000` | `2048` | **11.040 / 5.520 M** | 9.888 M | 0.708 / **0.354 M** | **6.144 / 3.072 M** | 5.952 / 2.976 M | 8.784 / 8.976 M |
| `88,200` | `4096` | **22.050 / 11.025 M** | 19.933 M | 0.989 / **0.495 M** | **12.172 / 6.086 M** | 11.819 / 5.909 M | 15.939 / 16.292 M |
| `96,000` | `4096` | **24.000 / 12.000 M** | 21.696 M | 1.044 / **0.522 M** | **13.248 / 6.624 M** | 12.864 / 6.432 M | 17.328 / 17.712 M |
| `176,400` | `8192` | **47.628 / 23.814 M** | 43.395 M | 1.607 / **0.803 M** | **26.105 / 13.053 M** | 25.402 / 12.701 M | 31.639 / 32.345 M |
| `192,000` | `8192` | **51.840 / 25.920 M** | 47.232 M | 1.716 / **0.858 M** | **28.416 / 14.208 M** | 27.648 / 13.824 M | 34.416 / 35.184 M |

---

## 2. Complete Itemized Worker Thread DSP Ledger (`0` Hidden Rows) `[MATHEMATICALLY DERIVED]`

| DSP Subsystem | Closed-Form Formula (`MAC-eq/s`) | 44.1 kHz | 48.0 kHz | 88.2 kHz | 96.0 kHz | 176.4 kHz | 192.0 kHz |
|:---|:---|---:|---:|---:|---:|---:|---:|
| **1. K-Weighting Pre-Filter** | $2\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.882 M | 0.960 M | 1.764 M | 1.920 M | 3.528 M | 3.840 M |
| **2. 100 ms Energy Accum** | $1\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.088 M | 0.096 M | 0.176 M | 0.192 M | 0.353 M | 0.384 M |
| **3. LUT STFT Core (Dual-Ch 50%)** | $(20 F_s \log_2 N + 4 F_s + \text{magsq})/2$ | 5.072 M | 5.520 M | 11.025 M | 12.000 M | 23.814 M | 25.920 M |
| **4. Post-FFT 29 Bands & Descriptors** | Arithmetic band + flux + centroid/rolloff/flat/slope | 0.340 M | 0.354 M | 0.495 M | 0.522 M | 0.803 M | 0.858 M |
| **5. S3 Anti-Aliasing LPF** | $4\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_s$ | 1.764 M | 1.920 M | 3.528 M | 3.840 M | 7.056 M | 7.680 M |
| **6. S3 9 Decimated BPFs** | $27\text{ biq} \times 5\text{ MAC} \times 2\text{ ch} \times F_{s,\text{lf}}$ | 0.744 M | 0.810 M | 0.744 M | 0.810 M | 0.744 M | 0.810 M |
| **7. RMS, Sample Peak & Crest** | $2\text{ MAC} \times 2\text{ ch} \times F_s$ | 0.176 M | 0.192 M | 0.353 M | 0.384 M | 0.706 M | 0.768 M |
| **8. Stereo Cross-Term (`sum L*R`)** | $1\text{ MAC} \times F_s$ (reuses $E_L,E_R$) | 0.044 M | 0.048 M | 0.088 M | 0.096 M | 0.176 M | 0.192 M |
| **9. LRA Histogram Updates** | $10\text{ hops/s} \times 1800\text{ ops} \div 2$ | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M | 0.009 M |
| **TOTAL ACTIVE (w/o TP, Dual-Ch)** | **Sum of Items 1..9 (`MAC-eq/s`)** | **9.119 M** | **9.909 M** | **18.182 M** | **19.773 M** | **37.189 M** | **40.461 M** |
| **TOTAL ACTIVE (w/o TP, MFLOP/s)** | **$2 \times \text{Total Active MAC-eq/s}$** | **18.238** | **19.818** | **36.365** | **39.546** | **74.379** | **80.922** |
| *10. True Peak Polyphase (Interp A)* | $48\text{ MAC/ch} \times 2 \times F_s$ `[UNRESOLVED — BLOCKED]` | 4.234 M | 4.608 M | 8.467 M | 9.216 M | 16.934 M | 18.432 M |
| **TOTAL w/ TP Interp A (Dual-Ch)** | **Items 1..10 (`MAC-eq/s`)** | **13.353 M** | **14.517 M** | **26.650 M** | **28.989 M** | **54.124 M** | **58.893 M** |
| **TOTAL w/ TP Interp A (MFLOP/s)** | **$2 \times \text{Total w/ TP}$** | **26.705** | **29.034** | **53.299** | **57.978** | **108.247** | **117.786** |
| **Packed Explicit Total (no TP / +TP)** | *Replacing Item 3 w/ Packed Explicit `50%`* | **6.870/11.104M** | **7.461/12.069M** | **13.243/21.710M** | **14.397/23.613M** | **26.429/43.363M** | **28.749/47.181M** |
| *Packed Folded Total (no TP / +TP)* | *Replacing Item 3 w/ Packed Power-Folded `50%`* | 6.782/11.016M | 7.365/11.973M | 13.067/21.534M | 14.205/23.421M | 26.076/43.010M | 28.365/46.797M |
| **S3 LF Bank Reduction Ratio** | `Undecimated BPF / (LPF + BPF)` | **4.75x** | **4.75x** | **5.57x** | **5.57x** | **6.11x** | **6.11x** |

- **Non-MAC Overheads Logged:** Sanitization executes $2 F_s$ `!std::isfinite` checks/s (`384,000`/s @ 192k); Momentary/Short-term ring updates execute $< 1,000$ scalar ops/s; Post-FFT spectral descriptors execute `~0.193 M` `sqrt/log` transcendental calls/s @ 192k.

---

## 3. Reconciled Memory Budget: Quantified Footprint vs. Unquantified Runtime Allocations

### 3.1 Quantified DSP & SPSC Buffer Footprint (`48 kHz` vs `192 kHz`)

| Category & Buffer | Exact Sizing Formula | @ 48 kHz (`N=2048`) | @ 192 kHz (`N=8192`) | Epistemic Tag |
|:---|:---|---:|---:|:---|
| **Cat A1:** `SpscAudioRingBuffer` | `131,072` (48k) / `524,288` (192k) `frames * 2 * 4 B` | 1,048,576 B | 4,194,304 B | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A2:** `drainL_ + drainR_` | `2,048 frames * 2 ch * 4 B` (`Track/MasterRuntime.cpp`) | 16,384 B | 16,384 B | `[EXISTING — SOURCE VERIFIED]` |
| **Cat A3:** `BasicAnalyzer` (`Nfft=2048`) | `2*2048*4 + 2048*4 + 2048*8 + 1025*8` (`hpp:84-87`) | 49,160 B | 49,160 B | `[EXISTING — SOURCE VERIFIED]` |
| **SUBTOTAL CAT A** | **Existing Baseline Quantified Buffers** | **1,114,120 B** | **4,259,848 B** | `[EXISTING — SOURCE VERIFIED]` |
| **Cat B1:** `descRing_` Queue | `32,768 entries * 40 B` | 1,310,720 B | 1,310,720 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B2:** STFT Upgrade + Twiddle LUT | `8,192 B` (`1k*8 B` @ 48k) / `180,224 B` (`229,384 - 49,160` @ 192k) | 8,192 B | 180,224 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B3:** S3 Decimated Buffer | `4,096 frames * 2 ch * 4 B` | 32,768 B | 32,768 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B4:** S3 31 IIR Biquads | `31 * (2ch*2st*8B + 5coeff*8B = 72 B)` | 2,232 B | 2,232 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B5:** BS.1770 K-Weight + Accum | `2 stages * 72 B + 16 B` | 160 B | 160 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B6:** BS.1770 30-Slot Ring | `30 slots * 2 ch * 8 B` | 480 B | 480 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B7:** LRA Histogram | `1,800 bins * 16 B` | 28,800 B | 28,800 B | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat B8:** True Peak FIR History | `2 ch * 12 taps * 4 B` | 96 B | 96 B | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| **SUBTOTAL CAT B** | **All Proposed Phase 0.4.1 Buffers** | **1,383,448 B** | **1,555,480 B** | `[PROPOSED — NOT IMPLEMENTED]` |
| **Cat C:** Scalar Structs & Padding | Provisional estimate (`NOT VERIFIED — INSUFFICIENT EVIDENCE`) | **8,192 B** | **8,192 B** | `[PROPOSED — NOT IMPLEMENTED]` |
| **TOTAL QUANTIFIED (A+B+C)** | **Quantified Buffer Model per Instance** | **2,505,760 B** (`2.390 MiB`) | **5,823,520 B** (`5.554 MiB`) | **`[MATHEMATICALLY DERIVED]`** |

### 3.2 Multi-Instance Quantified Scaling vs. Unquantified Runtime/Host Memory (`65 = 64 TRACK + 1 MASTER`)
- **Quantified Buffer Scaling (`[MATHEMATICALLY DERIVED]`):** `@ 192 kHz` (`5.554 MiB`/inst): `65x` = **`378,528,800 B` (`360.99 MiB`)**; `@ 48 kHz` (`2.390 MiB`/inst): `65x` = **`162,874,400 B` (`155.33 MiB`)**.
- **Explicitly Unquantified Dynamic Runtime & Framework Memory (`NOT VERIFIED — INSUFFICIENT EVIDENCE`):**
  Inspection of `TrackRuntime.hpp` (`lines 1–214`) and `MasterRuntime.hpp` (`lines 1–151`) proves real plugin instances also maintain dynamic non-RT containers excluded from the `5,823,520 B` buffer model:
  - `TrackRuntime`: `UdsClient`, `std::string` paths/names, `std::deque<uint64_t> inFlightRegGenerations_`, `TrackUiSnapshot`, `std::thread` stack.
  - `MasterRuntime`: `UdsServer` (per-connection socket descriptors/TX-RX buffers across up to 64 tracks), `SessionRegistry` (`unordered_map`/records per active track), `MasterUiSnapshot`, `std::thread` stack.
  - Host/Framework: JUCE `AudioProcessor`/`AudioProcessorEditor` UI trees, macOS CoreAudio/AUv2 component glue, and heap allocator fragmentation. Total process RSS MUST be measured physically in Xcode Instruments (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`).

---

## 4. Authoritative 52-Parameter Cross-Document Consistency Matrix (REV 3.10)

| # | Parameter | Authoritative Reconciled Value (REV 3.10) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (referenced, not locally verified); `64/64` ZIP SHA-256 matched | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Provenance Separation | `.git` absent (`NOT VERIFIED — INSUFFICIENT EVIDENCE` via Git); `64/64` files match reference ZIP byte-for-byte | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Host Shell Environment | Container `GNU bash 5.2.15(1)-release (x86_64-pc-linux-gnu)`; Apple macOS `/bin/bash 3.2.57` absent | Shell | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Dynamic Mono ↔ Stereo Rule | Zero-fill ch1 in `SpscAudioRingBuffer`; zero ch1 IIR/FIR/STFT delay on `1->2`; disable stereo metrics on `1` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 7 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 8 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`32..1024` is user I/O menu setting only) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 9 | Mathematical Callback Endpoints | `1024@44.1k = 23.2200 ms`; `4096@44.1k = 92.8798 ms` (analytical endpoints, not observed traces) | ms | `[MATHEMATICALLY DERIVED]` |
| 10 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 empirical runtime traces collected (`NOT VERIFIED — INSUFFICIENT EVIDENCE`) | Status | `[NOT TESTED]` |
| 11 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 13 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 14 | Large Buffer Admission Ceiling | `N <= audioRing_.capacity()` (`131,072` / `262,144` / `524,288` rate-scaled); `N > capacity()` dropped atomically | Frames | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16` @ 192k) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | `BlockDescriptor` Struct Size & Layout | `40` (`sampleOffset+numSamples+channelCount+flags+dawTimeSec+bpm+steadyTimestampNs`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | `steadyTimestampNs` RT Safety & Mitigation | `std::chrono::steady_clock::now()` (`MixingDoctorPluginUtils.hpp:16-28`) lacks C++/Apple RT guarantee; recommend audio `sampleOffset` + worker wall-clock assignment | Status | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 18 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock/edge latch only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` consumed only on admitted `N>0`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | C++20 SPSC Ordering & Failure Guards | `audioWritePos_(release)` sequenced-before `descWritePos_(release)` synchs-with `descWritePos_(acquire)`; 7 invariants + mismatch reset | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 21 | Discontinuity Strategy (`Strategy A`) | Clear 9 components (K-wt, S3 `31` biquads+phase, STFT `fillPos=0`, TP delay, M/S, partial `100 ms`, EMA); keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 22 | Timestamp Freshness Separation | Audio frame offset, worker wall-clock consumption, last valid audio age, and `150 ms` UI playhead TTL strictly separated | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 23 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 24 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 25 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 26 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 27 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 28 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 29 | LRA Normative Core (EBU Tech 3342 v3.0) | `3.0 s` (`30` sub-blocks) / `<= 0.1 s` hop / `-70.0 LUFS` abs gate / `S_ungated - 20.0 LU` rel gate / `P95 - P10` | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 30 | LRA Indexing: EBU MATLAB vs Proposed NR | EBU `round((N-1)*p)` vs Proposed `ceil(p*N)-1`: match 14/16, differ on `LRA-13` (`-0.1765 LU`) & `LRA-14` (`-0.3628 LU`) | Index / LU | `[OFFLINE CALCULATION EXECUTED]` |
| 31 | LRA Histogram Design & Bounds | `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, `>=+20` clamped to bin `1799`; `HistGam MaxError=0.0399 LU`, `RMSE=0.0219` | Bins / LU | `[OFFLINE CALCULATION EXECUTED]` |
| 32 | LRA 3-Stage Counts (`LRA-07/08/14`) | `LRA-07`: `N_total=2971, N_abs=2971, N_rel=2000`; `LRA-08`: `1171/1171/800`; `LRA-14`: `271/129/127` | Counts | `[OFFLINE CALCULATION EXECUTED]` |
| 33 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 `48` double literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 34 | True Peak Complexity (`Interp A` vs `B`) | Interp A (`4` phases $\times$ `12` taps/phase = `48` MAC/sample/ch): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); legacy Interp B `73.728 M` rejected | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 35 | S3 Frequency Span & BPF Bank (`OD-3`) | `9` bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 36 | S3 Decimation & 8th-Order LPF | `D in {16,32,64}`; `Fs_lf in {2756.25, 3000.0} Hz`; 8th-ord Butter `300 Hz`, droop `0.000160 dB` @ `158.49 Hz` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 37 | S3 `k=1` Aliasing, Poles & `double` Precision | `k=1` atten `>=149.53 dB` (`176.4k`) / `>=155.80 dB` (`192k`); `min(1-|p|) LPF = 0.001913 @ 192k`, `BPF = 0.002729 @ 3k`; IEEE `double` mandated | dB / Margin | `[MATHEMATICALLY DERIVED]` |
| 38 | S3 LF CPU Reduction Ratio | `6.1060x -> 6.11x` @ 192k (`51.840 M` vs `7.680 M LPF + 0.810 M BPF = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 39 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 40 | Baseline `BasicAnalyzer` Exact Op Count | `0.3.3`: `2.112 M bfly/s * 16 FLOP (w*=wLen)` + Hann + `213` bands = `34.416 MFLOP/s` (`35.184 M` w/ `pushSamples` @ 192k) | MFLOP/s | `[OFFLINE CALCULATION EXECUTED]` |
| 41 | Proposed STFT Dual-Ch LUT (`50%` Hann) | `51.840 MFLOP/s` (`25.920 M MAC-eq/s`) @ 192k generic `10 FLOP/bfly`; `47.232 MFLOP/s` trivial-twiddle lower bound | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 42 | Packed `L+iR` STFT: Explicit vs Power-Folded | `50%` @ 192k: Explicit `8*(N/2-1)` unpack (`1.536 M` = `~8*Fs`) -> `28.416 MFLOP/s` (`14.208 M MAC-eq/s`); Folded `4*(N/2-1)` -> `27.648 M` (`13.824 M MAC-eq/s`); `75%` Exp: `56.831 M` | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 43 | Post-FFT Spectral Bands & Descriptors | `8 legacy + 21 mid/high 1/3-oct + Transient Flux + Centroid/Rolloff/Flatness/Slope = 0.858 M MAC-eq/s` (`1.716 MFLOP/s` @ 192k) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 44 | Stereo Cross-Term & Sanitization | `sum(L*R) = 0.192 M MAC-eq/s` (`0.384 MFLOP/s` @ 192k); `!std::isfinite` = `384,000` checks/s | MAC-eq / Checks | `[MATHEMATICALLY DERIVED]` |
| 45 | Total Reconciled Worker DSP (@ 192k, no TP) | `Dual-Ch LUT: 40.461 M MAC-eq/s (80.922 MFLOP/s)`; Packed Explicit: `28.749 M` (`57.498 MFLOP/s`); Packed Folded: `28.365 M` (`56.730 MFLOP/s`) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 46 | Total Reconciled Worker DSP (@ 192k, +TP A) | `Dual-Ch LUT + TP A: 58.893 M MAC-eq/s (117.786 MFLOP/s)`; Packed Explicit + TP A: `47.181 M` (`94.362 MFLOP/s`); Packed Folded + TP A: `46.797 M` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 47 | Quantified Memory Cat A / B / C (@ 192k) | Cat A: `4,259,848 B` `[EXISTING — SOURCE VERIFIED]`; Cat B: `1,555,480 B` (Proposed); Cat C: `8,192 B` (`NOT VERIFIED` provisional estimate) | Bytes | `[MATHEMATICALLY DERIVED]` |
| 48 | Quantified Total RAM & 65-Inst Scaling | `@ 192k: 5,823,520 B (5.554 MiB), 65x=378,528,800 B (360.99 MiB)`; `@ 48k: 2,505,760 B (2.390 MiB), 65x=155.33 MiB` | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 49 | Unquantified Dynamic Runtime/Host Memory | `SessionRegistry`, `UdsServer`/`UdsTransport`, `std::string`/`std::deque`, allocator/JUCE/AU host overhead (`NOT VERIFIED — INSUFFICIENT EVIDENCE`) | Status | `[NOT TESTED]` |
| 50 | Build & Install Script Audit Status | `4` scripts SHA-256 + `bash -n` rc `0` (GNU `5.2.15`); `install:172` (`SIGPIPE` `141`), `:263` (`rollback_failed` exit masked), Apple Bash `3.2.57` & `test_install_step0_3.sh` unrun | Shell | `[NOT EXECUTED]` |
| 51 | Test Evidence Classification | Existing repo (`18` files in `tests/`), Offline Python executed, C++/shell specified unrun, Proposed future telemetry, Blocked (`TP`/`steadyNowNs`) | Matrix | `[EXISTING — SOURCE VERIFIED]` |
| 52 | Hardware/Compliance Blockers & Verdict | Table 4, EBU WAV, HF K-wt, `steadyNowNs` Darwin RT, Logic 11, arm64 CPU, macOS Bash `3.2.57` open; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF PERFORMANCE BUDGET REV 3.10**
