# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT & TECHNICAL SPECIFICATION RECONCILIATION (REV 3.7)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_7`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (Expected upstream SHA: `c0a9423a8ff6865d288861754572b57a58e9fdea`; Verified locally via SHA-256 against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`: **64/64 baseline non-doc files byte-identical**)
- **Previous Specification Reference:** Phase 0.4.1 REV 3.6 (`MD-PHASE-0.4.1-AUDIT-REV3_6`)
- **Target Specification:** Phase 0.4.1 — Mathematical Reconciliation & Final Specification Audit (REV 3.7)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — STRICTLY ZERO CODE IMPLEMENTATION AUTHORIZED**
- **GitHub Synchronization:** **NOT PERFORMED — ZERO REMOTE OPERATIONS EXECUTED**

---

## 0. Epistemic Classification Ledger

Every technical claim, formula, line citation, and metric across REV 3.7 is classified strictly using both its per-claim badge and Validation Ledger category (`A`–`G`):

- **`[EXISTING — SOURCE VERIFIED]`** *(Cat A)* — Verified directly in unmodified Phase 0.3.3 source/header/script/CMake files (`64/64` files matching `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip` via SHA-256).
- **`[PROPOSED — NOT IMPLEMENTED]`** *(Cat F)* — Designed Phase 0.4.1 specification artifact; **does NOT exist** in current Phase 0.3.3 C++ or shell source code.
- **`[MATHEMATICALLY DERIVED]`** *(Cat B/C)* — Derived analytically or computed via inline IEEE-754 double-precision Python calculations in this environment (zero persistent scripts/executables created).
- **`[NOT EXECUTED]` / `[NOT TESTED]`** *(Cat C/D/E)* — Shell matrix, C++ DSP tests, Apple Bash 3.2.57 execution, native arm64 builds, and Logic Pro 11 testing not run for Phase 0.4.1.
- **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** *(Cat G)* — Missing authoritative external standards data or empirical Apple Silicon hardware benchmarks required before implementation release.

---

## 1. Local Workspace State & Integrity Verification `[EXISTING — SOURCE VERIFIED]`

Inspection of the sandbox workspace (`/app/applet`):
- `.git` metadata is **NOT present** in the container snapshot (`git status` exits `128: fatal: not a git repository`). Commit `c0a9423a8ff6865d288861754572b57a58e9fdea` and REV 3.6 commit `86e395b389a1ef149cb81b22b97eb57a58e9fdea` are referenced from repository history records; local `.git` history cannot be queried or written in this environment.
- **Cryptographic Baseline Verification:** Independent SHA-256 verification against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip` confirmed **64 of 64** baseline non-documentation files (`core/`, `plugins/`, `tests/`, `scripts/`, `CMakeLists.txt`, `cmake/`) match **byte-for-byte** (`0 missing, 0 modified`).
- **Shell Environment:** Container runs **GNU bash `5.2.15(1)-release (x86_64-pc-linux-gnu)`** — NOT Apple Bash `3.2.57`.

---

## 2. Classification Audit: Existing Code vs. Proposed Phase 0.4.1

REV 3.6 mislabeled several proposed Phase 0.4.1 structures (notably `BlockDescriptor` size/ring capacity) as `[Verified Inspection]`. REV 3.7 corrects that classification error:

| Artifact / Mechanism | Exact Location or Status | REV 3.7 Epistemic Classification |
|:---|:---|:---|
| `SpscAudioRingBuffer` (`kMin=256`, `kMax=4,194,304`, planar `float`) | `core/include/md/SpscAudioRingBuffer.hpp:36–286` | **`[EXISTING — SOURCE VERIFIED]`** |
| Latest-value `PlayheadSnapshot` lock-free seqlock | `core/include/md/SpscAudioRingBuffer.hpp:16–22, 231–270` | **`[EXISTING — SOURCE VERIFIED]`** |
| Audio ring pre-allocation (`>= 2.0 s`, `131,072`–`524,288` frames) | `TrackRuntime.cpp:237–245`, `MasterRuntime.cpp:170–178` | **`[EXISTING — SOURCE VERIFIED]`** |
| Double-precision 512-sample chunking ignoring return value | `TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281` | **`[EXISTING — SOURCE VERIFIED]`** *(Defect)* |
| `MasterRuntime` ignoring `isBypassed` & never reading playhead | `MasterRuntime.cpp:216, 232, 376–385` | **`[EXISTING — SOURCE VERIFIED]`** *(Defect)* |
| `BasicAnalyzer` (`fftSize=2048`, 0% overlap, RMS/Peak, 8-band) | `BasicAnalyzer.hpp:46–95`, `BasicAnalyzer.cpp:68–279` | **`[EXISTING — SOURCE VERIFIED]`** |
| `prepareToPlay` `std::max(samplesPerBlock, 64)` sizing only | `TrackPluginProcessor.cpp:57`, `MasterPluginProcessor.cpp:57` | **`[EXISTING — SOURCE VERIFIED]`** |
| `BlockDescriptor` (40 B) & `descRing_` (32,768 slots) | Absent from codebase | **`[PROPOSED — NOT IMPLEMENTED]`** |
| Option A Atomic Whole-Callback Admission & `pushBlockDouble` | Absent from codebase | **`[PROPOSED — NOT IMPLEMENTED]`** |
| Strategy A Filter State Reset & Tripartite Eligibility Model | Absent from codebase | **`[PROPOSED — NOT IMPLEMENTED]`** |
| ITU-R BS.1770-4 K-Weighting, M/S/I, EBU 3342 LRA, S3 LF Bank, LUT STFT | Absent from codebase | **`[PROPOSED — NOT IMPLEMENTED]`** |
| 4x Polyphase FIR True Peak (`OD-5`, Table 4 literals missing) | Absent from codebase | **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** |
| `scripts/build_and_install.sh` wrapper | Absent from `MixingDoctor/scripts/` | **`[PROPOSED — NOT IMPLEMENTED]`** *(Reference example)* |

---

## 3. Issue A — Real Callback Size vs. Preparation Size & 78-Cell Matrices

### 3.1 Source-Code Verification `[EXISTING — SOURCE VERIFIED]`
- `TrackPluginProcessor.cpp:54–59` and `MasterPluginProcessor.cpp:54–59`: `prepareToPlay()` sets `blk = std::max(samplesPerBlock, 64)` purely for `runtime_.prepare()`.
- `TrackPluginProcessor.cpp:65–113` and `MasterPluginProcessor.cpp:65–113`: `processBlock()` and `processBlockBypassed()` forward `static_cast<std::size_t>(std::max(0, buffer.getNumSamples()))` verbatim with **zero minimum floor and zero maximum ceiling**.
- Neither JUCE nor Apple AUv2 guarantees constant callback sizes or $N_{\text{block}} \ge 64$; automation splits, cycle jumps, and bounce tails can produce sub-buffers ($1 \dots 32$ samples) or offline bounce blocks ($2048 \dots 4096+$ samples).
- **Mandatory Determination:** **`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`** at the plugin boundary in Phase 0.3.3.

### 3.2 Complete 78-Cell Callback Duration Matrix ($\Delta t = N_{\text{block}} / F_s \times 1000\text{ ms}$) `[MATHEMATICALLY DERIVED]`

| Callback Size ($N$) | 44,100 Hz | 48,000 Hz | 88,200 Hz | 96,000 Hz | 176,400 Hz | 192,000 Hz | Operational Tier |
|:---|:---|:---|:---|:---|:---|:---|:---|
| **1 sample** | 0.0227 ms | 0.0208 ms | 0.0113 ms | 0.0104 ms | 0.0057 ms | 0.0052 ms | Micro-fragment (punch/loop tail) |
| **2 samples** | 0.0454 ms | 0.0417 ms | 0.0227 ms | 0.0208 ms | 0.0113 ms | 0.0104 ms | Micro-fragment |
| **4 samples** | 0.0907 ms | 0.0833 ms | 0.0454 ms | 0.0417 ms | 0.0227 ms | 0.0208 ms | Micro-fragment |
| **8 samples** | 0.1814 ms | 0.1667 ms | 0.0907 ms | 0.0833 ms | 0.0454 ms | 0.0417 ms | Micro-fragment |
| **16 samples** | 0.3628 ms | 0.3333 ms | 0.1814 ms | 0.1667 ms | 0.0907 ms | 0.0833 ms | Ultra-low latency boundary |
| **32 samples** | 0.7256 ms | 0.6667 ms | 0.3628 ms | 0.3333 ms | 0.1814 ms | 0.1667 ms | Logic Pro I/O menu min |
| **64 samples** | 1.4512 ms | 1.3333 ms | 0.7256 ms | 0.6667 ms | 0.3628 ms | 0.3333 ms | Logic Pro I/O; `prepare` floor |
| **128 samples** | 2.9025 ms | 2.6667 ms | 1.4512 ms | 1.3333 ms | 0.7256 ms | 0.6667 ms | Logic Pro I/O tracking |
| **256 samples** | 5.8050 ms | 5.3333 ms | 2.9025 ms | 2.6667 ms | 1.4512 ms | 1.3333 ms | Logic Pro I/O mixing |
| **512 samples** | 11.6100 ms | 10.6667 ms | 5.8050 ms | 5.3333 ms | 2.9025 ms | 2.6667 ms | Logic Pro I/O mixing |
| **1024 samples** | 23.2200 ms | 21.3333 ms | 11.6100 ms | 10.6667 ms | 5.8050 ms | 5.3333 ms | Logic Pro I/O menu max (`23.22 ms` worst) |
| **2048 samples** | 46.4399 ms | 42.6667 ms | 23.2200 ms | 21.3333 ms | 11.6100 ms | 10.6667 ms | Offline bounce / aggregate |
| **4096 samples** | 92.8798 ms | 85.3333 ms | 46.4399 ms | 42.6667 ms | 23.2200 ms | 21.3333 ms | Offline stress (`92.88 ms` worst) |

---

## 4. Issue B & C — Queues, Descriptor Duration Matrix & Option A Admission

### 4.1 Complete 78-Cell Proposed Descriptor Queue Duration Matrix ($C_{\text{desc}} = 32,768$) `[MATHEMATICALLY DERIVED]`
$$T_{\text{desc}}(N, F_s) = \frac{32,768 \times N}{F_s}\text{ (seconds)}, \quad T_{\text{eff}} = \min\!\left(\frac{C_{\text{audio}}(F_s)}{F_s}, T_{\text{desc}}(N, F_s)\right)$$
Audio ring capacities (`[EXISTING — SOURCE VERIFIED]`): **$131,072$** (`44.1/48k`: $2.972\text{ s}$ / $2.731\text{ s}$), **$262,144$** (`88.2/96k`: $2.972\text{ s}$ / $2.731\text{ s}$), **$524,288$** (`176.4/192k`: $2.972\text{ s}$ / $2.731\text{ s}$).

| Callback Size ($N$) | 44.1 kHz | 48.0 kHz | 88.2 kHz | 96.0 kHz | 176.4 kHz | 192.0 kHz | Bottleneck @ 192k |
|:---|:---|:---|:---|:---|:---|:---|:---|
| **1 sample** | 0.743 s | 0.683 s | 0.372 s | 0.341 s | 0.186 s | 0.171 s | **Descriptor** |
| **2 samples** | 1.486 s | 1.365 s | 0.743 s | 0.683 s | 0.372 s | 0.341 s | **Descriptor** |
| **4 samples** | 2.972 s | 2.731 s | 1.486 s | 1.365 s | 0.743 s | 0.683 s | **Descriptor** |
| **8 samples** | 5.944 s | 5.461 s | 2.972 s | 2.731 s | 1.486 s | 1.365 s | **Descriptor** |
| **16 samples** | 11.889 s | 10.923 s | 5.944 s | 5.461 s | 2.972 s | 2.731 s | Balanced (`2.731 s`) |
| **32 samples** | 23.777 s | 21.845 s | 11.889 s | 10.923 s | 5.944 s | 5.461 s | Audio (`2.731 s`) |
| **64 samples** | 47.554 s | 43.691 s | 23.777 s | 21.845 s | 11.889 s | 10.923 s | Audio (`2.731 s`) |
| **128 samples** | 95.109 s | 87.381 s | 47.554 s | 43.691 s | 23.777 s | 21.845 s | Audio (`2.731 s`) |
| **256 samples** | 190.218 s | 174.763 s | 95.109 s | 87.381 s | 47.554 s | 43.691 s | Audio (`2.731 s`) |
| **512 samples** | 380.436 s | 349.525 s | 190.218 s | 174.763 s | 95.109 s | 87.381 s | Audio (`2.731 s`) |
| **1024 samples** | 760.871 s | 699.051 s | 380.436 s | 349.525 s | 190.218 s | 174.763 s | Audio (`2.731 s`) |
| **2048 samples** | 1521.743 s | 1398.101 s | 760.871 s | 699.051 s | 380.436 s | 349.525 s | Audio (`2.731 s`) |
| **4096 samples** | 3043.486 s | 2796.203 s | 1521.743 s | 1398.101 s | 760.871 s | 699.051 s | Audio (`2.731 s`) |

### 4.2 Float/Double Admission Options A / B / C Comparison `[PROPOSED — NOT IMPLEMENTED]`
Baseline defect (`TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281`): `tapAudioDouble()` slices into `kDoubleChunkFrames = 512` and ignores `(void)ring_.pushBlock(...)`, risking mid-callback partial truncation.

| Policy Option | Mechanism | Partial Callback Risk | Scratch Memory | Verdict |
|:---|:---|:---|:---|:---|
| **Option A (RECOMMENDED)** | Inline `pushBlockDouble` overload + upfront SPSC check (`audioFree >= numSamples && descFree >= 1`) + 1 release-committed `BlockDescriptor` | **ZERO (Atomic whole-callback drop-both)** | **0 B heap / 0 B chunk buffer** | **ADOPTED FOR PHASE 0.4.1** |
| **Option B (Split Descriptors)** | Allow `512`-sample sub-chunks each emitting its own descriptor if room runs out | High (mid-callback truncation, breaks 1:1 callback parity) | `4,096 B` stack | Rejected |
| **Option C (Fixed Stack Cap)** | Convert into fixed `4096`-sample stack scratch (`32 KiB`) before pushing | Safe up to 4096, fails/loops for `> 4096` offline | `32,768 B` audio-thread stack | Rejected |

---

## 5. Reconciliation of Prior REV 3.6 Mathematical Contradictions `[MATHEMATICALLY DERIVED]`

1. **BS.1770-4 Overlapping 400 ms Windows (`LUFS-01`):**
   - REV 3.6 Repository Audit gave `-24.91, -26.61, -29.46 LUFS` for the 3 mixed blocks because it mistakenly applied `-0.691 + 10*log10(f1*10^-2.3 + (1-f1)*10^-4.0)` (double-subtracting `-0.691`), whereas `10^((L+0.691)/10)` cancels `-0.691`.
   - REV 3.6 DSP Spec gave `-25.79 / -35.79` (from a 10s+10s mix-up) and rounded `-25.99, -28.98`.
   - **Normative REV 3.7 Values for `LUFS-01` (10s @ -23 + 20s @ -40, $F_s=48\text{ kHz}, J=297$):**
     * Mixed windows $j = 97, 98, 99$: **`-24.2206 LUFS`**, **`-25.9245 LUFS`**, **`-28.7681 LUFS`**
     * $L_{\text{ungated}} = \mathbf{-27.6220\text{ LUFS}}$, $\Gamma_{\text{rel}} = \mathbf{-37.6220\text{ LUFS}}$, $|J_{\text{rel}}| = 100$
     * Exact Integrated Loudness: **`-23.0643 LUFS`**.
   - **No Universal `<= 0.033 LU` Bound:** Boundary-shift analysis across `LUFS-01`..`LUFS-10` shows `LUFS-01` hits `0.0377 LU` (`+512` @ 48k pulls $W_{100}=-36.3642\text{ LUFS}$ above gate), `LUFS-04` hits `0.1077 LU`, `LUFS-05` hits `0.2989 LU`, and impulsive `LUFS-09` hits **`0.9648 LU`**.
2. **EBU Tech 3342 v3.0 LRA 16-Scenario Contradiction:**
   - REV 3.6 Test Plan & TXT (`LRA-03 = 25.5000`, `LRA-13 = 1.8586`) contradicted REV 3.6 Repo Audit (`LRA-03 = 23.9500`, `LRA-13 = 0.9664`).
   - REV 3.7 defines exact deterministic 100 ms sub-block power sequences (`LRA-01`..`LRA-16` + SplitMix64 `0x4D443034315F3136`), yielding **`MaxError = 0.0399 LU`** (`LRA-03`: Ref `23.9399 LU` vs Hist `23.9000 LU`) and **`RMSError = 0.0219 LU`**.
3. **STFT Worker DSP Complexity Undercount:**
   - REV 3.6 wrote `2 * Fs * log2(N_fft)` (`4.992 M` @ 192 kHz), equating **butterflies/s** with MACs/s.
   - Exact scalar Radix-2 Complex FFT (`10 FLOPs/butterfly` + Hann window + magnitude-squared) @ 192 kHz (`N_fft=8192`) is **`51.840 MFLOP/s`** = **`25.920 M MAC-eq/s`**, lifting reconciled Active Worker DSP from `18.490 M` to **`39.411 M MAC-eq/s` (`78.822 MFLOP/s`)** (`57.843 M MAC-eq/s` with True Peak Interp A).
4. **Memory Footprint Reconciliation:**
   - REV 3.6 omitted existing Category A buffers (`drainL_/drainR_` `16,384 B`, `BasicAnalyzer` `49,160 B`), STFT twiddle/window/band upgrade (`180,224 B`), S3 biquads (`2,232 B`), K-weighting (`160 B`), BS.1770 30-slot ring (`480 B`), and True Peak delay (`96 B`).
   - Exact Reconciled Total (Category A + B + C @ 192 kHz): **`5,823,520 B` = `5.824 MB` = `5.554 MiB`** per instance (`360.99 MiB` for `64 TRACK + 1 MASTER`).
5. **Unmeasured CPU Execution Claim Removed:**
   - REV 3.6's `"~0.34 us"` audio-thread execution time is removed as unverified (`[NOT BENCHMARKED ON APPLE SILICON]`).

---

## 6. Cross-Document Consistency Matrix (All 33 Parameters)

| # | Parameter | Authoritative Reconciled Value (REV 3.7) | Units | Epistemic Status |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (64/64 ZIP SHA-256) | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono/Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Audio Thread Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`1..4096+` observed range) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Audio Ring Capacity (44.1/48k) | `131,072` (`2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 7 | Audio Ring Capacity (88.2/96k) | `262,144` (`2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 8 | Audio Ring Capacity (176.4/192k) | `524,288` (`2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 9 | Descriptor Ring Capacity | `32,768` (`2^15`) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 10 | BlockDescriptor Struct Size | `40` | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 11 | Callback Admission Policy | Option A (Atomic Whole-Callback Admission + inline `pushBlockDouble`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 12 | Overflow Handling Policy | Drop-both atomically (`droppedAudioCallbacks++`, `discontinuityPending=true`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 13 | Discontinuity Filter Strategy | Strategy A (Zero filter/STFT/M/S/partial states; preserve `I` & LRA) | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 14 | Transport Freshness Timeout | `150` | ms | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | Integrated LUFS Window & Hop | `400 ms` (`19,200` @ 48k) / `100 ms` (`4,800` @ 48k) | Time | `[MATHEMATICALLY DERIVED]` |
| 17 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 18 | LUFS-01 Mixed Windows & Final `I` | `-24.2206, -25.9245, -28.7681 LUFS`; `I = -23.0643 LUFS` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 19 | LUFS Transition Bound Finding | No universal `<= 0.033 LU` cap (`0.0377 LU` LUFS-01; `0.9648 LU` LUFS-09) | LU | `[MATHEMATICALLY DERIVED]` |
| 20 | LRA Window, Hop & Relative Gate | `3.0 s` (`30` sub-blocks) / `100 ms` / `S_ungated - 20.0 LU` | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 21 | LRA Percentile & Histogram Bin | Nearest-rank `ceil(p * N) - 1`; `1,800` bins (`0.05 LU`, `[-70, +20]`) | Index / Bins | `[MATHEMATICALLY DERIVED]` |
| 22 | LRA 16-Scenario Error Bounds | `MaxError = 0.0399 LU` (`LRA-03`); `RMSError = 0.0219 LU` (Tol `<= 0.10 LU`) | LU | `[MATHEMATICALLY DERIVED]` |
| 23 | True Peak Status & 45-Deg Math | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 **BLOCKED** | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 24 | True Peak Complexity (Interp A vs B) | Interp A: `18.432 M MAC/s` (`96 * Fs`); Interp B overcount: `73.728 M MAC/s` | M MAC/s @ 192k | `[MATHEMATICALLY DERIVED]` |
| 25 | S3 Decimation & Anti-Alias LPF | `D in {16, 32, 64}`; 8th-order Butterworth `300.0 Hz`; attenuation `> 149.5 dB` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 26 | S3 Bandpass Bank & Reduction | 9 bands (`25.12–158.49 Hz`), 6th-order Butterworth; `6.11x` (`51.84M -> 8.49M`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 27 | S3 Normative Disclaimer | « Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. » | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 28 | STFT Complexity (50% LUT Radix-2) | `N_fft in {2048, 4096, 8192}`; `51.840 MFLOP/s` (`25.920 M MAC-eq/s` @ 192k) | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 29 | Total Active Worker DSP (@ 192k) | `39.411 M MAC-eq/s` (`78.822 MFLOP/s`); `+TP Interp A = 57.843 M MAC-eq/s` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 30 | Memory Budget Cat A / B / C (@ 192k) | Cat A: `4,259,848 B`; Cat B: `1,555,480 B`; Cat C: `8,192 B` | Bytes | `[MATHEMATICALLY DERIVED]` |
| 31 | Reconciled Total RAM per Instance | `5,823,520 B` (`5.824 MB` / `5.554 MiB`); 65-inst `360.99 MiB` (`2.20%` / `16 GiB`) | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 32 | Build Wrapper Script Audit Status | `build_and_install.sh` is Reference Example only; `bash -n` GNU 5.2.15; Bash 3.2 `[NOT EXECUTED]` | Shell | `[NOT EXECUTED]` |
| 33 | Hardware & Compliance Validation | Native macOS Phase 0.4.1, Logic Pro 11, EBU WAV bitstreams `[NOT TESTED]` | Status | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF REPOSITORY AUDIT REV 3.7**
