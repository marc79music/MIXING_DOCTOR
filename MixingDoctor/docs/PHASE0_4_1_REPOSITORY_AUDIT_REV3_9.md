# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT & PROVENANCE VERIFICATION (REV 3.9)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_9`
- **Revision / Date:** `REV 3.9` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit reference: `c0a9423a8ff6865d288861754572b57a58e9fdea`)
- **Previous Specification Reference:** Phase 0.4.1 REV 3.8 (`MD-PHASE-0.4.1-AUDIT-REV3_8`) — preserved untouched
- **Authorization Status:** **STRICTLY DOCUMENTATION & TECHNICAL AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**
- **GitHub Synchronization:** **NOT PERFORMED — ZERO REMOTE OPERATIONS EXECUTED**

---

## 0. Epistemic Classification Ledger

Every technical assertion across all seven REV 3.9 deliverables uses **exclusively** the following seven classification tags:

- `[EXISTING — SOURCE VERIFIED]` — Directly verified in unmodified Phase 0.3.3 source, header, CMake, test, or script files (`64/64` ZIP-matched files).
- `[PROPOSED — NOT IMPLEMENTED]` — Specified Phase 0.4.1 design, telemetry, or reference artifact absent from current Phase 0.3.3 implementation.
- `[MATHEMATICALLY DERIVED]` — Analytically derived from closed-form equations or DSP signal theory.
- `[OFFLINE CALCULATION EXECUTED]` — Verified via inline IEEE-754 double-precision Python calculations or GNU Bash `5.2.15` syntax check executed during this audit (zero persistent scripts/binaries created).
- `[NOT EXECUTED]` — Runtime execution of shell harness (`SH-01..SH-08`), Apple Bash `3.2.57`, or native macOS build/install not performed.
- `[NOT TESTED]` — C++ DSP unit tests, official EBU Tech 3341/3342 WAV vectors, and Logic Pro 11 empirical callback/CPU traces not performed.
- `[UNRESOLVED — IMPLEMENTATION BLOCKED]` — Missing authoritative external standards tables/calibration, unverified OS/RT guarantees, or physical Apple Silicon benchmarks blocking implementation clearance.

---

## 1. Local Workspace Provenance & Integrity Distinction `[EXISTING — SOURCE VERIFIED]`

To eliminate provenance conflation in prior revisions, REV 3.9 strictly separates four independent facts:

1. **ZIP-to-Workspace Cryptographic Verification (`[OFFLINE CALCULATION EXECUTED]`):** SHA-256 verification across every file in `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip` confirms `64/64` baseline files match disk **byte-for-byte** (`0` missing, `0` modified).
2. **Git Commit Identity (`c0a9423a8ff6865d288861754572b57a58e9fdea`):** **64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.**
3. **Repository History Provenance:** Prior specification commits (`57db3d15677cf411f6f9e651f384906697a2a2dd`, `b82711524a6ea0c8efaa2642c37008dd5e62f1dd`, `467c6ee9139eba3da538fb9f541f4dc2e424532f`, etc.) are historical upstream metadata and were not synchronized or fetched.
4. **Absence of Local `.git` Directory (`[EXISTING — SOURCE VERIFIED]`):** `.git` metadata is absent in `/app/applet` (`git status` exits `128`). No synthetic `.git` repository was initialized and no remote git operation was executed.
5. **Host Shell Environment (`[EXISTING — SOURCE VERIFIED]`):** Container shell is `GNU bash, version 5.2.15(1)-release (x86_64-pc-linux-gnu)`. Apple macOS `/bin/bash` `3.2.57` is NOT present.
6. **Prior Spec Preservation:** All 7 REV 3.7 deliverables and all 7 REV 3.8 deliverables remain untouched on disk.

---

## 2. Source-Verified Phase 0.3.3 Baseline vs. Proposed Phase 0.4.1 Inventory

| Artifact / Mechanism | Exact Source Citation / Workspace Status | Epistemic Tag |
|:---|:---|:---|
| `SpscAudioRingBuffer` (`kMinCapacityFrames=256`, `kMaxCapacityFrames=4194304`, planar `float`, mono ch1 zero-fill) | `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp:36–286` | `[EXISTING — SOURCE VERIFIED]` |
| `PlayheadSnapshot` lock-free `seq_cst` seqlock (`tryReadLatestPlayhead`) | `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp:16–22, 231–270` | `[EXISTING — SOURCE VERIFIED]` |
| Audio ring pre-allocation (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k) | `TrackRuntime.cpp:237–245`, `MasterRuntime.cpp:170–178` | `[EXISTING — SOURCE VERIFIED]` |
| `audioGate_` lock-free producer drain (`kAudioEnabledBit = 1ULL << 63`) | `TrackRuntime.hpp:125–126`, `TrackRuntime.cpp:222–227`, `MasterRuntime.cpp:155–160` | `[EXISTING — SOURCE VERIFIED]` |
| `steadyNowNs()` calling `std::chrono::steady_clock::now()` in `capturePlayhead()` on audio thread | `MixingDoctor/plugins/common/MixingDoctorPluginUtils.hpp:16–44`, `TrackPluginProcessor.cpp:74`, `MasterPluginProcessor.cpp` | `[EXISTING — SOURCE VERIFIED]` |
| `prepareToPlay` `std::max(samplesPerBlock, 64)` hint sizing only; `setLatencySamples(0)` | `TrackPluginProcessor.cpp:54–59`, `MasterPluginProcessor.cpp:54–59` | `[EXISTING — SOURCE VERIFIED]` |
| Unbounded `processBlock` / `processBlockBypassed` `numSamples` pass-through | `TrackPluginProcessor.cpp:65–113`, `MasterPluginProcessor.cpp:65–113` | `[EXISTING — SOURCE VERIFIED]` |
| **Baseline Defect 1:** `tapAudioDouble` slices into `kDoubleChunkFrames=512` & ignores `(void)ring_.pushBlock(...)` | `TrackRuntime.cpp:14, 549–576`, `MasterRuntime.cpp:12, 254–281` | `[EXISTING — SOURCE VERIFIED]` |
| **Baseline Defect 2:** `MasterRuntime` ignores `isBypassed` & never calls `tryReadLatestPlayhead()` | `MasterRuntime.cpp:216, 232, 376–385` | `[EXISTING — SOURCE VERIFIED]` |
| `BasicAnalyzer` (`fftSize=2048`, 0% overlap, inline `w *= wLen`, 8 bands, sample RMS/Peak, `49,160 B`) | `BasicAnalyzer.hpp:46–95`, `BasicAnalyzer.cpp:31–279` | `[EXISTING — SOURCE VERIFIED]` |
| Protocol V1 (`PacketHeader` 16B, `TrackFeaturePayloadV1` 112B, `kNumBasicBands=8`) | `MixingDoctor/core/include/md/Protocol.hpp:9–117` | `[EXISTING — SOURCE VERIFIED]` |
| `BlockDescriptor` (40 B) & `descRing_` (`32,768` slots = `1,310,720 B`) | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| Option A C++20 happens-before admission (`N <= audioRing_.capacity()`) & inline `pushBlockDouble` | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| Strategy A Filter Reset (9 components) & Tripartite Eligibility Model | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| BS.1770-4 K-Weighting (`48k` + higher-rate prewarp), M/S/I, EBU 3342 LRA + `1,800`-bin histogram, S3, LUT STFT | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| `steadyTimestampNs` Darwin CoreAudio RT safety proof / fallback design | `std::chrono::steady_clock::now()` not C++ standard lock-free guaranteed | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 4x Polyphase FIR True Peak (`OD-5`: ITU-R BS.1770-4 Table 4 literals missing) | Absent from Phase 0.3.3 codebase | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `scripts/build_and_install.sh` wrapper | Absent from `MixingDoctor/scripts/` (Reference Example only) | `[PROPOSED — NOT IMPLEMENTED]` |

---

## 3. Re-Audit Findings & Contradictions Resolved Between REV 3.8 and REV 3.9

REV 3.9 independently re-verified REV 3.8 from source code and first-principles Python math, uncovering and resolving nine critical inconsistencies:

1. **STFT Operation-Count Contradiction (`51.840 MFLOP/s` vs `79.872 MFLOP/s` & `35.135 vs 35.184 MFLOP/s`):**
   - `REV 3.8` rightly used `10 FLOPs/butterfly` (`4.992 M bfly/s * 10 + 0.768 M + 1.152 M = 51.840 MFLOP/s`) for Proposed LUT STFT (`Cat B2` includes a precomputed twiddle LUT) while `BasicAnalyzer.cpp:60` uses `16 FLOPs/butterfly` due to inline `w *= wLen`. Applying `16 FLOPs/bfly` to `4.992 M` (`79.872 MFLOP/s`) was invalid because LUT STFT eliminates `w *= wLen`.
   - Furthermore, REV 3.9 quantifies the **trivial-twiddle-optimized lower bound** (`len=2,4` stages require `0 mul, 4 add` -> `47.232 MFLOP/s` @ 192k), corrects `BasicAnalyzer` exact source count to **`34.416 MFLOP/s`** (FFT+Hann+213 bands, **`35.184 MFLOP/s`** with `pushSamples` RMS vs REV 3.8's `35.135 M`), and separates out **Post-FFT Spectral Bands & Descriptors** (`8 legacy + 21 mid/high 1/3-oct + Transient Flux + Centroid/Rolloff/Flatness/Slope = 1.716 MFLOP/s = 0.858 M MAC-eq/s` @ 192k).
2. **Total Worker DSP Budget Gap (`39.411 M` vs `34.410 M` & Omitted Subsystems):**
   - REV 3.8's TXT summary listed `25.920 M` + `8.490 M = 34.410 M` while claiming `39.411 M` total, omitting the `5.001 M` sub-items (`K-weight 3.840 + 100ms accum 0.384 + RMS/Peak/Crest 0.768 + LRA Hist 0.009`) AND omitting **Stereo correlation `sum(L*R)` (`0.192 M MAC-eq/s`)** and **Post-FFT 1/3-oct bands & spectral descriptors (`0.858 M MAC-eq/s`)**.
   - REV 3.9 provides a **single closed itemized ledger** where every displayed subsystem sums **exactly** to **`40.461 M MAC-eq/s` (`80.922 MFLOP/s`)** without TP (`58.893 M MAC-eq/s` / `117.786 MFLOP/s` with TP Interp A; `28.365 M` / `46.797 M` packed `L+iR`).
3. **LRA Normative Status & `LRA-07` (`2000` vs `2971`) Contradiction:**
   - Removed false **`Normative HistGam`** label: EBU Tech 3342 v3.0 mandates `3.0 s` blocks (`<=0.1 s` hop), `-70.0 LUFS` abs gate, `-20.0 LU` rel gate, and `P95 - P10`; the `1,800`-bin `0.05 LU` histogram, `Gamma_LRA,hist`, and specific `ceil(p*N)-1` nearest-rank formula are **`[PROPOSED — NOT IMPLEMENTED]` MIXING DOCTOR engineering choices**.
   - Reconciled **`LRA-07`** (`300.0 s`) and **`LRA-08`** (`120.0 s`) via full 3-stage accounting: `LRA-07` produces **`N_total = 2,971`** `3.0 s` windows, **`N_abs = 2,971`** (`> -70`), and $\Gamma_{\text{LRA}} = -34.5101\text{ LUFS}$ gates out all `971` pure `-35.0 LUFS` windows leaving **`N_rel = 2,000`**. (`LRA-08`: `1171 -> 1171 -> 800`; `LRA-14`: `271 -> 129 -> 127`.)
4. **Callback Boundary & Menu Labels:**
   - Stripped `"Logic live max 23.2200 ms"`, `"Offline 92.8798 ms"`, and `"TRANS-03 Logic Pro Live I/O Max"`. Separated `processBlock` unbounded behavior, Logic Pro I/O Buffer Menu setting (`32–1024`), mathematical endpoints (`1024@44.1k = 23.2200 ms`, `4096@44.1k = 92.8798 ms`), and zero observed Logic traces (`[NOT TESTED]`).
5. **Large-Buffer Ceiling Contradiction (`<= 131,072` vs Rate-Scaled `524,288`):**
   - Fixed `DSP_SPECIFICATION_REV3_8.md:54`: Option A whole-callback admission limit is `N <= audioRing_.capacity()`, which equals `131,072` (`44.1/48k`), `262,144` (`88.2/96k`), and `524,288` (`176.4/192k`). Specified all 8 boundary cases explicitly (`N = 0, 1, 4096, 4097, 131072, 262144, 524288, > capacity`).
6. **Provenance Wordings:**
   - Adopted strict separation and mandated phrasing (`64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`).
7. **S3 Dual Pole Distances & Numerical Rigor:**
   - Added missing LPF pole margin `min(1 - |p|) = 0.001913` (`192 kHz`) alongside BPF `0.002729` (`0.00273` @ `3000 Hz`). Separated ideal transfer equations, Python `double` checks, and unexecuted C++ tests.
8. **Option A C++20 Happens-Before & `steadyTimestampNs` RT Audit:**
   - Replaced loose "atomic across two queues" phrasing with formal C++20 `release`/`acquire` synchronization chain (`audioWritePos_(release)` sequenced-before `descWritePos_(release)` synchronizes-with `descWritePos_(acquire)`). Flagged `steadyNowNs()` (`MixingDoctorPluginUtils.hpp:16-28`) as platform-dependent and **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** until verified lock-free/syscall-free on Darwin CoreAudio or paired with a sample-offset fallback.
9. **Memory Budget 48 kHz Correction (`2,505,760 B` vs `2,677,792 B`) & Cat C Epistemic Clarification:**
   - Fixed REV 3.8 error that used 192k `Cat B` (`1,555,480 B`) for 48 kHz (`Nfft = 2048` requires only `8,192 B` twiddle LUT delta, yielding `Cat B_48 = 1,383,448 B` and `Total_48 = 2,505,760 B` = `2.390 MiB`; `65x = 155.33 MiB`). Explicitly classified `Cat C = 8,192 B` as a provisional struct/padding estimate, NOT compiler-measured `sizeof`.

---

## 4. Callback Boundary & Diagnostic Matrix (`78`-Cell Analytical Sweep) `[MATHEMATICALLY DERIVED]`

Host `processBlock()` enforces zero floor and zero ceiling (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` `[EXISTING — SOURCE VERIFIED]`). Logic Pro 11's I/O Buffer menu (`32–1024`) is a user preference range, not a callback guarantee; `1024` (`23.2200 ms` @ 44.1k) and `4096` (`92.8798 ms` @ 44.1k) below are **mathematical test endpoints** (`[MATHEMATICALLY DERIVED]`), with zero empirical Logic Pro 11 traces collected (`[NOT TESTED]`):

| Block Size ($N$) | 44.1 kHz ($\Delta t$ / $T_{\text{desc}}$) | 48.0 kHz ($\Delta t$ / $T_{\text{desc}}$) | 88.2 kHz ($\Delta t$ / $T_{\text{desc}}$) | 96.0 kHz ($\Delta t$ / $T_{\text{desc}}$) | 176.4 kHz ($\Delta t$ / $T_{\text{desc}}$) | 192.0 kHz ($\Delta t$ / $T_{\text{desc}}$) | Bottleneck @ 192k |
|:---|:---|:---|:---|:---|:---|:---|:---|
| **1** | 0.0227 ms / 0.743 s | 0.0208 ms / 0.683 s | 0.0113 ms / 0.372 s | 0.0104 ms / 0.341 s | 0.0057 ms / 0.186 s | 0.0052 ms / 0.171 s | Descriptor (`0.171 s`) |
| **2** | 0.0454 ms / 1.486 s | 0.0417 ms / 1.365 s | 0.0227 ms / 0.743 s | 0.0208 ms / 0.683 s | 0.0113 ms / 0.372 s | 0.0104 ms / 0.341 s | Descriptor (`0.341 s`) |
| **4** | 0.0907 ms / 2.972 s | 0.0833 ms / 2.731 s | 0.0454 ms / 1.486 s | 0.0417 ms / 1.365 s | 0.0227 ms / 0.743 s | 0.0208 ms / 0.683 s | Descriptor (`0.683 s`) |
| **8** | 0.1814 ms / 5.944 s | 0.1667 ms / 5.461 s | 0.0907 ms / 2.972 s | 0.0833 ms / 2.731 s | 0.0454 ms / 1.486 s | 0.0417 ms / 1.365 s | Descriptor (`1.365 s`) |
| **16** | 0.3628 ms / 11.889 s | 0.3333 ms / 10.923 s | 0.1814 ms / 5.944 s | 0.1667 ms / 5.461 s | 0.0907 ms / 2.972 s | 0.0833 ms / 2.731 s | Balanced (`2.731 s`) |
| **32** | 0.7256 ms / 23.777 s | 0.6667 ms / 21.845 s | 0.3628 ms / 11.889 s | 0.3333 ms / 10.923 s | 0.1814 ms / 5.944 s | 0.1667 ms / 5.461 s | Audio (`2.731 s`) |
| **64** | 1.4512 ms / 47.554 s | 1.3333 ms / 43.691 s | 0.7256 ms / 23.777 s | 0.6667 ms / 21.845 s | 0.3628 ms / 11.889 s | 0.3333 ms / 10.923 s | Audio (`2.731 s`) |
| **128** | 2.9025 ms / 95.109 s | 2.6667 ms / 87.381 s | 1.4512 ms / 47.554 s | 1.3333 ms / 43.691 s | 0.7256 ms / 23.777 s | 0.6667 ms / 21.845 s | Audio (`2.731 s`) |
| **256** | 5.8050 ms / 190.218 s | 5.3333 ms / 174.763 s | 2.9025 ms / 95.109 s | 2.6667 ms / 87.381 s | 1.4512 ms / 47.554 s | 1.3333 ms / 43.691 s | Audio (`2.731 s`) |
| **512** | 11.6100 ms / 380.436 s | 10.6667 ms / 349.525 s | 5.8050 ms / 190.218 s | 5.3333 ms / 174.763 s | 2.9025 ms / 95.109 s | 2.6667 ms / 87.381 s | Audio (`2.731 s`) |
| **1024** | **23.2200 ms** / 760.871 s | 21.3333 ms / 699.051 s | 11.6100 ms / 380.436 s | 10.6667 ms / 349.525 s | 5.8050 ms / 190.218 s | 5.3333 ms / 174.763 s | Audio (`2.731 s`) |
| **2048** | 46.4399 ms / 1521.743 s | 42.6667 ms / 1398.101 s | 23.2200 ms / 760.871 s | 21.3333 ms / 699.051 s | 11.6100 ms / 380.436 s | 10.6667 ms / 349.525 s | Audio (`2.731 s`) |
| **4096** | **92.8798 ms** / 3043.486 s | 85.3333 ms / 2796.203 s | 46.4399 ms / 1521.743 s | 42.6667 ms / 1398.101 s | 23.2200 ms / 760.871 s | 21.3333 ms / 699.051 s | Audio (`2.731 s`) |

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
**Remaining Limitations:** Implementation remains strictly prohibited; all unresolved external standards tables, Darwin RT clock verification, official EBU WAV checks, Apple Bash `3.2.57` execution, and Apple Silicon profiling block transition to Verdict **A**.  
**END OF REPOSITORY AUDIT REV 3.9**
