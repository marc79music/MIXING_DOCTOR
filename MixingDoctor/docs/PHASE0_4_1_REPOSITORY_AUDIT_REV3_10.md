# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT & PROVENANCE VERIFICATION (REV 3.10)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_10`
- **Revision / Date:** `REV 3.10` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit reference: `c0a9423a8ff6865d288861754572b57a58e9fdea`)
- **Previous Specification Reference:** Phase 0.4.1 REV 3.9 (`MD-PHASE-0.4.1-AUDIT-REV3_9`) — preserved untouched
- **Authorization Status:** **STRICTLY DOCUMENTATION & TECHNICAL AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**
- **GitHub Synchronization:** **NOT PERFORMED — ZERO REMOTE OPERATIONS EXECUTED**

---

## 0. Epistemic Classification Ledger

Every technical assertion across all seven REV 3.10 deliverables uses **exclusively** the following seven classification tags:

- `[EXISTING — SOURCE VERIFIED]` — Directly verified in unmodified Phase 0.3.3 source, header, CMake, test, or script files (`64/64` ZIP-matched files).
- `[PROPOSED — NOT IMPLEMENTED]` — Specified Phase 0.4.1 design, telemetry, or reference artifact absent from current Phase 0.3.3 implementation.
- `[MATHEMATICALLY DERIVED]` — Analytically derived from closed-form equations or DSP signal theory.
- `[OFFLINE CALCULATION EXECUTED]` — Verified via inline IEEE-754 double-precision Python calculations or GNU Bash `5.2.15` `bash -n` syntax checks executed during this audit (zero persistent scripts/binaries created).
- `[NOT EXECUTED]` — Runtime execution of shell harness (`SH-01..SH-08`), `tests/test_install_step0_3.sh`, Apple Bash `3.2.57`, or native macOS build/install not performed.
- `[NOT TESTED]` — C++ DSP unit tests, official EBU Tech 3341/3342 WAV vectors, and Logic Pro 11 empirical callback/CPU traces not performed.
- `[UNRESOLVED — IMPLEMENTATION BLOCKED]` — Missing authoritative external standards tables/calibration, unverified OS/RT guarantees, or physical Apple Silicon benchmarks blocking implementation clearance.

Where evidence is absent, REV 3.10 states **`NOT VERIFIED — INSUFFICIENT EVIDENCE`**.

---

## 1. Local Workspace Provenance & Integrity Distinction `[EXISTING — SOURCE VERIFIED]`

REV 3.10 preserves strict provenance separation:

1. **ZIP-to-Workspace Cryptographic Verification (`[OFFLINE CALCULATION EXECUTED]`):** SHA-256 verification across every file in `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip` (`3cd464604409ac9b693886fe318cbb8fbcff4d8b01e0bbac2500c2c05e1a417f`) confirms `64/64` baseline files match disk **byte-for-byte** (`0` missing, `0` modified).
2. **Git Commit Identity (`c0a9423a8ff6865d288861754572b57a58e9fdea`):** **64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.**
3. **Repository History Provenance:** Prior specification commits (`57db3d15677cf411f6f9e651f384906697a2a2dd`, `b82711524a6ea0c8efaa2642c37008dd5e62f1dd`, `467c6ee9139eba3da538fb9f541f4dc2e424532f`, etc.) are historical upstream metadata and were not fetched, pulled, or synchronized.
4. **Absence of Local `.git` Directory (`[EXISTING — SOURCE VERIFIED]`):** `.git` metadata is absent in `/app/applet` (`NOT VERIFIED — INSUFFICIENT EVIDENCE` locally via Git). No synthetic `.git` repository was initialized and no remote git operation was executed.
5. **Host Shell Environment (`[EXISTING — SOURCE VERIFIED]`):** Container shell is `GNU bash, version 5.2.15(1)-release (x86_64-pc-linux-gnu)`. Apple macOS `/bin/bash` `3.2.57` is NOT present.
6. **Prior Spec Preservation:** All `7/7` REV 3.7, `7/7` REV 3.8, and `7/7` REV 3.9 deliverables remain untouched on disk.

---

## 2. Source-Verified Phase 0.3.3 Baseline vs. Proposed Phase 0.4.1 Inventory

| Artifact / Mechanism | Exact Source Citation / Workspace Status | Epistemic Tag |
|:---|:---|:---|
| `SpscAudioRingBuffer` (`kMinCapacityFrames=256`, `kMaxCapacityFrames=4194304`, planar `float`, mono ch1 zero-fill) | `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp:36–286` | `[EXISTING — SOURCE VERIFIED]` |
| `PlayheadSnapshot` lock-free `seq_cst` seqlock (`tryReadLatestPlayhead`) | `MixingDoctor/core/include/md/SpscAudioRingBuffer.hpp:16–22, 231–270` | `[EXISTING — SOURCE VERIFIED]` |
| Audio ring pre-allocation (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k) | `TrackRuntime.cpp:237–245`, `MasterRuntime.cpp:170–178` | `[EXISTING — SOURCE VERIFIED]` |
| `audioGate_` lock-free producer drain (`kAudioEnabledBit = 1ULL << 63`) | `TrackRuntime.hpp:125–126`, `TrackRuntime.cpp:222–227`, `MasterRuntime.cpp:155–160` | `[EXISTING — SOURCE VERIFIED]` |
| `steadyNowNs()` calling `std::chrono::steady_clock::now()` in `capturePlayhead()` on audio thread | `MixingDoctor/plugins/common/MixingDoctorPluginUtils.hpp:16–44`, `TrackPluginProcessor.cpp:74,87,99,111`, `MasterPluginProcessor.cpp:74,87,99,111` | `[EXISTING — SOURCE VERIFIED]` |
| `prepareToPlay` `std::max(samplesPerBlock, 64)` hint sizing only; `setLatencySamples(0)` | `TrackPluginProcessor.cpp:54–59`, `MasterPluginProcessor.cpp:54–59` | `[EXISTING — SOURCE VERIFIED]` |
| Unbounded `processBlock` / `processBlockBypassed` `numSamples` pass-through | `TrackPluginProcessor.cpp:65–113`, `MasterPluginProcessor.cpp:65–113` | `[EXISTING — SOURCE VERIFIED]` |
| **Baseline Defect 1:** `tapAudioDouble` slices into `kDoubleChunkFrames=512` & ignores `(void)ring_.pushBlock(...)` | `TrackRuntime.cpp:14, 549–576`, `MasterRuntime.cpp:12, 254–281` | `[EXISTING — SOURCE VERIFIED]` |
| **Baseline Defect 2:** `MasterRuntime` ignores `isBypassed` & never calls `tryReadLatestPlayhead()` | `MasterRuntime.cpp:216, 232, 376–385` | `[EXISTING — SOURCE VERIFIED]` |
| `BasicAnalyzer` (`fftSize=2048`, 0% overlap, inline `w *= wLen`, 8 bands, sample RMS/Peak, `49,160 B`) | `BasicAnalyzer.hpp:46–95`, `BasicAnalyzer.cpp:31–279` | `[EXISTING — SOURCE VERIFIED]` |
| Protocol V1 (`PacketHeader` 16B, `TrackFeaturePayloadV1` 112B, `kNumBasicBands=8`) | `MixingDoctor/core/include/md/Protocol.hpp:9–117` | `[EXISTING — SOURCE VERIFIED]` |
| Existing test suite (`CMakeLists.txt`, `TestHarness.hpp`, `14` C++ unit tests, `sim_track_client.cpp`, `test_install_step0_3.sh`) | `MixingDoctor/tests/` (`18` files total) | `[EXISTING — SOURCE VERIFIED]` |
| `install_step0_3.sh` (`376` `\n` lines): `:172` `plutil \| grep -q` (`SIGPIPE` `141` under `pipefail`); `:263` `exit "${exit_code}"` ignoring `rollback_failed=1` | `MixingDoctor/scripts/install_step0_3.sh:9, 158, 172, 182–264` | `[EXISTING — SOURCE VERIFIED]` |
| `BlockDescriptor` (40 B) & `descRing_` (`32,768` slots = `1,310,720 B`) | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| Option A C++20 happens-before admission (`N <= audioRing_.capacity()`) & inline `pushBlockDouble` | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| Strategy A Filter Reset (9 components) & Tripartite Eligibility Model | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| BS.1770-4 K-Weighting (`48k` + higher-rate prewarp), M/S/I, EBU 3342 LRA + `1,800`-bin histogram, S3, LUT STFT | Absent from Phase 0.3.3 codebase | `[PROPOSED — NOT IMPLEMENTED]` |
| `steadyTimestampNs` audio-thread removal (`sampleOffset` + host timestamp on RT thread; worker wall-clock assignment) | `MixingDoctorPluginUtils.hpp:16–44` flags RT violation risk | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 4x Polyphase FIR True Peak (`OD-5`: ITU-R BS.1770-4 Table 4 literals missing) | Absent from Phase 0.3.3 codebase | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `scripts/build_and_install.sh` wrapper | Absent from `MixingDoctor/scripts/` (Reference Example only) | `[PROPOSED — NOT IMPLEMENTED]` |

---

## 3. REV 3.10 Audit Findings & Contradictions Resolved Beyond REV 3.9

REV 3.10 independently audited every claim in REV 3.9 against source files and mathematical derivations, resolving **seven new or under-specified discrepancies**:

1. **Priority 1 — Packed `L+iR` STFT Unpack Undercount (`~8 * Fs` Explicit vs `~4 * Fs` Power-Folded):**
   - REV 3.9 reported `4 * Fs = 0.768 MFLOP/s` for Packed `L+iR` unpack and `27.648 MFLOP/s` (`13.824 M MAC-eq/s`) @ 192 kHz, `N = 8192`, `50%` overlap (`28.365 M MAC-eq/s` total active).
   - **First-Principles Proof (`[MATHEMATICALLY DERIVED]`):** Reconstructing explicit complex spectra $X_L[k] = \tfrac{1}{2}(Z[k] + Z^*[N-k])$ and $X_R[k] = -\tfrac{j}{2}(Z[k] - Z^*[N-k])$ for `N/2 - 1` interior bins requires **2 additions + 2 subtractions + 4 multiplications by `0.5` = `8` FLOPs/bin** (DC & Nyquist require `0` FLOPs). At `50%` overlap (`fps = 2*Fs/N`), exact unpack cost is `8*(N/2-1)*(2*Fs/N) = 8*Fs*(1 - 2/N)` FLOPs/s (**`1.535625 MFLOP/s` $\approx 1.536\text{ MFLOP/s}$ = `~8 * Fs`** @ 192k), **NOT `4 * Fs`** (`0.768 MFLOP/s`)!
   - **Reconciled Dual-Variant Accounting:**
     - **Packed Explicit (`X_L, X_R` materialized):** `28.415531 MFLOP/s` (`28.416 MFLOP/s` = `14.208 M MAC-eq/s`) STFT @ 192k $\implies$ **`28.749 M MAC-eq/s` (`57.498 MFLOP/s`)** active worker DSP without TP, or **`47.181 M MAC-eq/s` (`94.362 MFLOP/s`)** with TP Interp A.
     - **Packed Power-Folded (`0.25` folded into per-bin power normalization `norm / 4`, no explicit `X_L, X_R`):** `27.647719 MFLOP/s` (`27.648 MFLOP/s` = `13.824 M MAC-eq/s`) STFT $\implies$ **`28.365 M MAC-eq/s` (`56.730 MFLOP/s`)** without TP, or **`46.797 M MAC-eq/s` (`93.594 MFLOP/s`)** with TP Interp A.
     - Exact magnitude-squared (`6*(N/2-1) + 4` FLOPs, real DC/Nyquist) vs uniform (`6*(N/2+1)`) differs by `4 * fps = 187.5 FLOP/s` (`< 0.0002 MFLOP/s` @ 192k) and is explicitly tabulated across `N in {2048, 4096, 8192}`, `50%` & `75%` overlap.

2. **Priority 2 — `install_step0_3.sh` Concrete Shell Defects & `test_install_step0_3.sh` Audit:**
   - Directly verified in `MixingDoctor/scripts/install_step0_3.sh`:
     - **Line 172 (`plutil ... | grep -q` under `set -euo pipefail`, line 9):** When `plutil` outputs an XML plist exceeding the OS pipe buffer (size/OS-dependent) and `grep -q` exits immediately on match, `plutil` receives `SIGPIPE` (`141`); under `pipefail`, even inside `if ...; then`, the pipeline evaluates to **`141` (non-zero $\implies$ false branch!)**, potentially letting an unexpected `<key>resourceUsage</key>` pass undetected! (Line 158 `file -b ... | grep -q` shares the same structural pattern though Mach-O output is `<100 B`.)
     - **Lines 182–264 (`cleanup_and_rollback` exit-status conflation):** Records `exit_code=$?` (line 183), tracks `rollback_failed=1` (lines 210, 215, 232, 237), logs `CRITICAL ERROR: Rollback failed or could not be verified!` (line 250), yet exits unconditionally via `exit "${exit_code}"` (line 263), masking failed rollback under ordinary exit `1` and conflating `"rollback failed"` with `"rollback status unverified"`.
     - Confirmed `MixingDoctor/tests/test_install_step0_3.sh` (`335` `\n` lines, SHA-256 verified existing baseline test) mocks macOS tools (`file`, `plutil`, `ditto`, `codesign`, `auval`, `killall`) and validates rollback stderr messages without distinguishing exit status on rollback failure (`NOT EXECUTED` during this audit).

3. **Priority 3 — EBU Tech 3342 v3.0 MATLAB Indexing (`round((N-1)*p)`) vs Nearest-Rank (`ceil(p*N)-1`) Divergence:**
   - Offline Python audit across `LRA-01..16` reveals exact agreement on 14/16 scenarios (`diff = 0.0000 LU`), **but measurable divergence on `LRA-13` (`N_rel = 6`) and `LRA-14` (`N_rel = 127`)**:
     - `LRA-13`: Nearest-rank `0.8824 LU` vs EBU Tech 3342 MATLAB (`round((N-1)*p)` 0-based) **`0.7059 LU`** (`-0.1765 LU`).
     - `LRA-14`: Nearest-rank `14.5327 LU` vs EBU Tech 3342 MATLAB **`14.1699 LU`** (**`-0.3628 LU`**).
   - Histogram upper boundary clamping (`L >= +20.0 LUFS` saturating into bin `1799` `[+19.95, +20.00]`) and lower pre-gate (`L <= -70.0 LUFS` excluded) are explicitly documented; C++ formula freeze awaits official `seq-3342-*.wav` execution (`[NOT TESTED]`).

4. **Priority 4 — `steadyTimestampNs` Real-Time Recommendation & Freshness Separation:**
   - REV 3.10 upgrades `MixingDoctorPluginUtils.hpp:16–28` (`steadyNowNs()` $\to$ `std::chrono::steady_clock::now()`) from passive observation to **explicit RT architectural recommendation**: remove `steady_clock::now()` from the real-time audio callback unless Darwin disassembly/Instruments proves lock-free user-space `commpage` execution, replacing audio-thread wall clocks with monotonic frame counters (`sampleOffset`) + host timestamps (`dawTimeSec`), while assigning worker wall-clock timestamps at worker consumption **strictly separated** from last-valid-audio-observation age and UI playhead freshness (`150 ms` TTL) so reading a stale descriptor never refreshes stale audio.

5. **Priority 5 & 6 — S3 Double Precision vs `float32` Risk & Unquantified Dynamic Runtime Memory:**
   - Quantified worst-case `float32` DC-gain drift (`0.0050 + 0.0014 + 0.0050 - 0.0022 dB` on 192 kHz 8th-order LPF where `r = 0.998087`, margin `0.001913`), justifying IEEE-754 `double` DF2T state & coefficients for both LPF (`0.001913`) and BPF (`0.002729` @ 3 kHz).
   - Separated quantified DSP/ring footprint (`5,823,520 B` @ 192k; `2,505,760 B` @ 48k, with `Cat C = 8,192 B` `NOT VERIFIED — INSUFFICIENT EVIDENCE` provisional estimate) from **unquantified dynamic runtime/framework allocations** (`SessionRegistry`, `UdsServer`/`UdsTransport`, `std::string`/`std::deque` on non-RT threads, allocator fragmentation, JUCE `AudioProcessor` & macOS AU host overhead — `NOT VERIFIED — INSUFFICIENT EVIDENCE`).

6. **Priority 7 & 8 — C++20 Ring Publication Failure Modes & Host Callback Semantics:**
   - Enumerated all 7 structural assumptions and 4 failure modes of dual-ring C++20 `release`/`acquire` publication (`audioWritePos_(release)` < `descWritePos_(release)` $\to$ `descWritePos_(acquire)`).
   - Verified `TrackPluginProcessor.cpp:54–59` and `MasterPluginProcessor.cpp:54–59` allocate `ring_` from `std::max(samplesPerBlock, 64)` only and do **NOT** enforce any host callback min/max (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`).

7. **Priority 11 — Strict 5-Tier Evidence Classification of Tests & Constraints:**
   - Every test in `TEST_PLAN_REV3_10.md` is strictly tagged across: (1) Existing baseline tests in repo (`18` files in `MixingDoctor/tests/`), (2) Offline mathematical/Python calculations executed (`[OFFLINE CALCULATION EXECUTED]`), (3) Specified C++/shell tests not executed (`[NOT TESTED]` / `[NOT EXECUTED]`), (4) Proposed future telemetry/unit tests (`[PROPOSED — NOT IMPLEMENTED]`), and (5) Blocked tests (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`).

---

## 4. Callback Boundary & Descriptor Queue Matrix (`78`-Cell Analytical Sweep) `[MATHEMATICALLY DERIVED]`

Host `processBlock()` enforces zero floor and zero ceiling (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` `[EXISTING — SOURCE VERIFIED]`). Logic Pro 11's I/O Buffer menu (`32–1024`) is a user preference range only; all table rows (`1..4096`) are analytical test configurations (`[MATHEMATICALLY DERIVED]`), with zero empirical Logic Pro 11 traces collected (`[NOT TESTED]`):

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

## 5. Authoritative 52-Parameter Cross-Document Consistency Matrix (REV 3.10)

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
**Remaining Limitations:** Implementation remains strictly prohibited; all seven technical reservations block transition to Verdict **A**.  
**END OF REPOSITORY AUDIT REV 3.10**
