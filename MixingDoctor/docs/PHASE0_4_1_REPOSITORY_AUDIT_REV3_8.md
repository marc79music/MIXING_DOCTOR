# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT & SPECIFICATION FREEZE (REV 3.8)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_8`
- **Revision / Date:** `REV 3.8` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (Expected upstream commit: `c0a9423a8ff6865d288861754572b57a58e9fdea`; locally verified via SHA-256 against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`: **64/64 baseline files byte-identical**)
- **Previous Specification Reference:** Phase 0.4.1 REV 3.7 (`MD-PHASE-0.4.1-AUDIT-REV3_7`) — preserved untouched
- **Authorization Status:** **STRICTLY DOCUMENTATION & TECHNICAL AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**
- **GitHub Synchronization:** **NOT PERFORMED — ZERO REMOTE OPERATIONS EXECUTED**

---

## 0. Epistemic Classification Ledger (Normative Section 14 Tags)

Every technical assertion across all seven REV 3.8 deliverables uses exclusively the following verbatim classification tags:

- **`[EXISTING — SOURCE VERIFIED]`** — Directly verified in unmodified Phase 0.3.3 source, header, CMake, test, or script files (`64/64` ZIP-matched files).
- **`[PROPOSED — NOT IMPLEMENTED]`** — Specified Phase 0.4.1 architecture or reference artifact absent from current Phase 0.3.3 files.
- **`[MATHEMATICALLY DERIVED]`** — Analytically derived from closed-form equations or signal theory.
- **`[OFFLINE CALCULATION EXECUTED]`** — Verified via inline IEEE-754 double-precision Python calculations or GNU Bash `5.2.15` syntax check executed during this audit (zero persistent scripts/binaries created).
- **`[NOT EXECUTED]`** — Runtime execution of shell harness (`SH-01..SH-08`), Apple Bash `3.2.57`, or native macOS build not performed.
- **`[NOT TESTED]`** — C++ DSP unit tests, official EBU WAV compliance vectors, and Logic Pro 11 empirical runs not performed.
- **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** — Missing authoritative external standards tables/bitstreams or physical Apple Silicon benchmarks required before implementation clearance.

---

## 1. Local Workspace Integrity, File Inventory & Environment Audit `[EXISTING — SOURCE VERIFIED]`

1. **Git Metadata & Commit Provenance:** `.git` is absent in `/app/applet` (`git status` fails with exit `128`). Commit `c0a9423a8ff6865d288861754572b57a58e9fdea` is referenced from repository history records; no synthetic `.git` repository was initialized and no remote git operation was executed.
2. **Cryptographic Baseline Integrity (`64/64` Entries):** SHA-256 verification against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip` confirms **64 of 64** baseline files match **byte-for-byte** (`0` missing, `0` modified): `60` source/header/CMake/test/script files plus the `4` baseline doc files (`PHASE0_STEP0_2.md`, `PHASE0_STEP0_3_1.md`, `PHASE0_STEP0_3_2.md`, `PHASE0_STEP0_3_3.md`).
3. **Host Shell Environment:** Container runs **GNU bash `5.2.15(1)-release (x86_64-pc-linux-gnu)`**. Apple macOS `/bin/bash` `3.2.57` is NOT present.
4. **REV 3.7 Preservation:** All 7 prior REV 3.7 deliverables remain byte-identical on disk.

---

## 2. Existing Code vs. Proposed Phase 0.4.1 Architecture Classification

| Artifact / Mechanism | Exact Repository Status / Source Citation | REV 3.8 Epistemic Tag |
|:---|:---|:---|
| `SpscAudioRingBuffer` (`kMinCapacityFrames=256`, `kMaxCapacityFrames=4194304`, planar `float`) | `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp:36–286` | `[EXISTING — SOURCE VERIFIED]` |
| `PlayheadSnapshot` lock-free `seq_cst` seqlock (`tryReadLatestPlayhead`) | `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp:16–22, 231–270` | `[EXISTING — SOURCE VERIFIED]` |
| Audio ring pre-allocation (`>= 2.0 s`: `131,072` / `262,144` / `524,288` frames) | `TrackRuntime.cpp:237–245`, `MasterRuntime.cpp:170–178` | `[EXISTING — SOURCE VERIFIED]` |
| `audioGate_` lock-free producer drain (`kAudioEnabledBit = 1ULL << 63`) | `TrackRuntime.hpp:125–126`, `TrackRuntime.cpp:222–227`, `MasterRuntime.cpp:155–160` | `[EXISTING — SOURCE VERIFIED]` |
| `prepareToPlay` `std::max(samplesPerBlock, 64)` sizing only | `TrackPluginProcessor.cpp:54–59`, `MasterPluginProcessor.cpp:54–59` | `[EXISTING — SOURCE VERIFIED]` |
| Unbounded `processBlock` / `processBlockBypassed` `numSamples` pass-through | `TrackPluginProcessor.cpp:65–113`, `MasterPluginProcessor.cpp:65–113` | `[EXISTING — SOURCE VERIFIED]` |
| **Baseline Defect 1:** `tapAudioDouble` slices into `kDoubleChunkFrames=512` & ignores `(void)ring_.pushBlock(...)` | `TrackRuntime.cpp:14, 549–576`, `MasterRuntime.cpp:12, 254–281` | `[EXISTING — SOURCE VERIFIED]` |
| **Baseline Defect 2:** `MasterRuntime` ignores `isBypassed` & never calls `tryReadLatestPlayhead()` | `MasterRuntime.cpp:216, 232, 376–385` | `[EXISTING — SOURCE VERIFIED]` |
| `BasicAnalyzer` (`fftSize=2048`, 0% overlap, inline `w *= wLen`, 8 bands, sample RMS/Peak) | `BasicAnalyzer.hpp:46–95`, `BasicAnalyzer.cpp:31–279` | `[EXISTING — SOURCE VERIFIED]` |
| Protocol V1 (`PacketHeader` 16B, `TrackFeaturePayloadV1` 112B, `kNumBasicBands=8`) | `MixingDoctor/core/include/md/Protocol.hpp:9–117` | `[EXISTING — SOURCE VERIFIED]` |
| `BlockDescriptor` (40 B) & `descRing_` (`32,768` slots = `1,310,720 B`) | Absent from codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| Option A Atomic Whole-Callback Admission & inline `pushBlockDouble` | Absent from codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| Strategy A Filter State Reset & Tripartite Eligibility Model | Absent from codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| BS.1770-4 K-Weighting (`48k` Tables 1–2 + higher-rate prewarp), M/S/I, EBU 3342 LRA, S3, LUT STFT | Absent from codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| 4x Polyphase FIR True Peak (`OD-5`: ITU-R BS.1770-4 Table 4 literals missing) | Absent from codebase | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `scripts/build_and_install.sh` wrapper | Absent from `MixingDoctor/scripts/` (Reference Example only) | `[PROPOSED — NOT IMPLEMENTED]` |

---

## 3. Re-Audit Findings & Contradictions Resolved Between REV 3.7 and REV 3.8

REV 3.8 independently recalculated all REV 3.7 mathematical claims and uncovered six specific inconsistencies or omissions requiring permanent resolution:

1. **LUFS-04 / LUFS-05 Sample-Rate Configuration Ambiguity (`REV 3.7` internal conflict):**
   - `REPOSITORY_AUDIT_REV3_7.md:126` reported `0.1077 LU` (`LUFS-04`) and `0.2989 LU` (`LUFS-05`) while `DSP_SPECIFICATION_REV3_7.md:91–92` reported `0.1049 LU` (`LUFS-04`) and `0.2897 LU` (`LUFS-05`).
   - **Resolution (`[OFFLINE CALCULATION EXECUTED]`):** Both pairs are mathematically real at different `(Fs, N_block)` pairs: `0.1077 LU` / `0.2989 LU` occur for **`1024 samples @ 48.0 kHz`** (`21.3333 ms`), whereas `0.1049 LU` / `0.2897 LU` occur for **`1024 samples @ 44.1 kHz`** (`23.2200 ms`). Furthermore, sweeping *interior* sub-callback shifts $|\delta| \le N_{\text{block}}$ rather than only endpoints $\pm N_{\text{block}}$ reveals true worst-case deviations up to `0.0403 LU` (`LUFS-01` @ 4096/44.1k), `0.1263 LU` (`LUFS-04`), and `0.4699 LU` (`LUFS-05`), plus exact analytical proof that `LUFS-09` holds **`0.964772 LU` (`0.9648 LU`)** identically for every boundary shift $3 \le \delta \le 4797$ samples @ 48 kHz (`4` retained windows $\to 5$ retained windows).
2. **LRA-03 Bin-Straddling Inconsistency (`REV 3.7` `0.0399 LU` vs `0.0899 LU`):**
   - On `LRA-03` (`-40.0 + 30.0(k/599)`), exact unquantized relative gate $\Gamma_{\text{LRA,exact}} = -38.871044\text{ LUFS}$ sits *above* bin `622` center `c_622 = -38.8750 LUFS` even though block $S_8 = -38.851509 > \Gamma_{\text{LRA,exact}}$ fell inside bin `622` (`[-38.90, -38.85)`).
   - **Resolution (`[OFFLINE CALCULATION EXECUTED]`):** Evaluating $\Gamma_{\text{LRA,hist}}$ consistently from the `1,800`-bin histogram centers (`-38.884336 LUFS`) retains `N_h = 563`, yielding `LRA_hist = 23.9000 LU`, `MaxError = 0.0399 LU`, `RMSError = 0.0219 LU` (reproducing REV 3.7 to 4 decimal places). Conversely, mixing exact $\Gamma_{\text{LRA,exact}}$ with quantized bin-center gating `c_i > Gamma_LRA,exact` drops bin `622` (`N_h = 562`), shifting `LRA_hist` to `23.8500 LU` (`MaxError = 0.0899 LU`, `RMSError = 0.0298 LU`). REV 3.8 freezes **consistent histogram-derived $\Gamma_{\text{LRA,hist}}$** (`0.0399 LU` max) while documenting the `0.0899 LU` hybrid straddling risk and discrete percentile sensitivity (`LRA-13`: `0.8824` nearest-rank vs `0.7059` floor vs `0.7500` linear).
3. **`BasicAnalyzer` Baseline STFT Undercount in `REV 3.7` (`7.745` vs `35.135 MFLOP/s`):**
   - `PERFORMANCE_BUDGET_REV3_7.md:34` stated baseline `BasicAnalyzer` (`BasicAnalyzer.cpp:31–64`, `Nfft=2048`, 0% overlap, inline `w *= wLen`) executes `7.745 MFLOP/s @ 192 kHz`.
   - **Resolution (`[OFFLINE CALCULATION EXECUTED]`):** Independent derivation proves at `192 kHz` stereo (`fps = 93.75 Hz`), `BasicAnalyzer` executes `2.112 M` butterflies/s at `16 FLOPs/bfly` (including `w *= wLen` complex multiply) + Hann + band accumulation = **`35.135 MFLOP/s` (`17.855 M mul/s + 17.280 M add/s`)**, or **`22.463 MFLOP/s`** if `w *= wLen` is excluded — `REV 3.7` underestimated its own baseline note by `~4.5x`!
4. **Phase 0.4.1 STFT Architecture Reconciliation (`Dual-Channel LUT` vs `Packed Stereo L+iR`):**
   - Reconciles `REV 3.0–3.3` (`Packed L+iR`, `hop = N/4`, `F_s * log2(N)` vs `2 * F_s * log2(N)`) with `REV 3.6–3.7` (`Dual-channel Complex Radix-2 LUT`, `hop = N/2`, `51.840 MFLOP/s` / `25.920 M MAC-eq/s @ 192k`). Derives exact butterflies/s, multiplies/s, adds/s, FLOPs/s, and MAC-eq/s for ALL variants from first principles.
5. **S3 Folding-Interval Arithmetic Rounding (`2578.42..2934.08 Hz` vs `2578.35..2934.15 Hz`):**
   - `DSP_SPECIFICATION_REV3_7.md:149` subtracted `177.90` instead of exact `f2(-8) = 177.827941 Hz` (`177.83 Hz`) while still quoting `177.83 Hz`. Reconciled across all `k = 1..D/2` folding intervals: worst-case attenuation across `[2578.42, 2934.08] Hz` is `[-149.53, -158.52] dB` @ `176.4 kHz` and across `[2822.17, 3177.83] Hz` is `[-155.80, -164.06] dB` @ `192 kHz`.
6. **Build Script Line Counts & Concurrency Precision:**
   - Corrected actual `\n`-delimited line counts (`build_step0_3.sh`: `45`, `install_step0_3.sh`: `376`, `uninstall_step0_3.sh`: `20`, `package_zip.sh`: `30`).
   - Formalized producer `audioWritePos_(release) < descWritePos_(release)` ordering, `discontinuityPending_.exchange(false)` consumption *only* on admitted callbacks (preserving pending discontinuity on consecutive drops and `0`-sample edge transitions), and multi-chunk draining (`>2048` frames) in worker loop.

---

## 4. Callback Boundary Uncertainty & Evidentiary Classification (Issue A)

1. **Mathematical Duration Sweep (`[MATHEMATICALLY DERIVED]`):** The `78`-cell matrix (`N in {1..4096}` $\times$ `Fs in {44.1..192 kHz}`) establishes `23.2200 ms` (`1024 @ 44.1k`) and `92.8798 ms` (`4096 @ 44.1k`).
2. **Host Configuration Bounds (`[EXISTING — SOURCE VERIFIED]`):** `processBlock()` enforces zero floor and zero ceiling (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`). Apple Logic Pro 11 I/O buffer menu options span `32..1024` samples, with bounce/automation tails spanning `1..4096+`.
3. **Empirical Runtime Traces (`[NOT TESTED]`):** **Zero** Logic Pro 11 Phase 0.4.1 runtime traces have been collected. Future implementation instrumentation (`minBlockSamples`, `maxBlockSamples`, logarithmic histogram buckets `[1..15], [16..31], ..., [2049..4096], [>4096]`, `zeroLengthCount`) is specified non-intrusively via atomics outside the audio lock.

### Complete 78-Cell Callback Duration & Proposed Descriptor Queue Matrix (`C_desc = 32,768`)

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

## 5. Frozen 39-Parameter Cross-Document Consistency Matrix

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
**Remaining Limitations:** Implementation remains strictly unexecuted; all six technical reservations documented in `PHASE0_4_1_OPEN_ISSUES_REV3_8.md` block transition to Verdict **A**.  
**END OF REPOSITORY AUDIT REV 3.8**
