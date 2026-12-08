# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES, RESERVATIONS & DECISION LOG (REV 3.9)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_9`
- **Revision / Date:** `REV 3.9` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit ref `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Status of Architectural Decisions (`OD-1` .. `OD-6`)

| ID | Subject | REV 3.9 Reconciled Decision & Verification Basis | Epistemic Status |
|:---|:---|:---|:---|
| **`OD-1`** | **Audio Thread Safety, Queues & Admission** | Planar `SpscAudioRingBuffer` (`131,072`–`524,288` frames) `[EXISTING — SOURCE VERIFIED]`. Proposed `descRing_` (`32,768` $\times$ `40 B` = `1,310,720 B`), Option A admission (`N <= audioRing_.capacity()` rate-scaled), inline `pushBlockDouble`, C++20 `audioWritePos_(release)` sequenced-before `descWritePos_(release)` $\to$ consumer `descWritePos_(acquire)`, defensive mismatch reset, `N=0` edge latching, `steadyNowNs()` flagged for Darwin RT proof/fallback. `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`. | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-2`** | **Historical Eligibility, Discontinuity & Parity** | Tripartite model: historical `isPlaying && !isBypassed && !corrupt` eligibility, Strategy A Reset (`9` components: preserve $I$ & LRA, clear transients/IIR/FIR/STFT/partial `100 ms`), dynamic `Mono <-> Stereo` zero-state rule on `1->2`, `150 ms` UI freshness timeout, multi-chunk `>2048` worker draining (`discontinuityBefore` on chunk `0` only), unified TRACK/MASTER parity (`MasterRuntime:216,232,376`). Callback uncertainty bounds verified across `LUFS-01..10` (`0.9648 LU` max on `LUFS-09`). | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-3`** | **S3 Hybrid LF Spectral Bank** | $D \in \{16,32,64\}$, 8th-order Butterworth LPF ($300\text{ Hz}$, `min(1-|p|)=0.001913` @ 192k, `k=1` atten `>=149.53 dB`), 9 6th-order Butterworth BPFs (exact centers `25.12–158.49 Hz`, `-3 dB` span `[22.39, 177.83] Hz`, `min(1-|p|)=0.002729` @ 3k). Reconciled `6.1060x` (`6.11x`) LF reduction (`51.840M -> 8.490M MAC/s` @ 192k). Verbatim non-IEC-61260 French disclaimer mandated. | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-4`** | **Protocol V1 Preservation** | Byte layout & structs (`16/120/104/112/48/32 B`) in `Protocol.hpp` preserved 100%; Protocol V2 deferred. | `[EXISTING — SOURCE VERIFIED]` |
| **`OD-5`** | **True Peak 4x Polyphase FIR** | 45-deg unit sine proof verified (`0.0000 dBTP` vs `-3.0103 dBFS`, `+3.0103 dB` overshoot). Polyphase rate = `96 * Fs` = `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k Interp A vs `73.728 M` Interp B overcount). Official ITU-R BS.1770-4 Table 4 `48` double literals absent. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| **`OD-6`** | **LRA Engineering Choices & 3-Stage Counts** | EBU Tech 3342 v3.0 core vs MIXING DOCTOR proposed `ceil(p*N)-1`, `1,800`-bin `0.05 LU` histogram, and self-consistent `Gamma_LRA,hist` cleanly separated (removed false `"Normative HistGam"` label). All 16 scenarios verified with `N_total, N_abs, N_rel` (`LRA-07: 2971/2971/2000`; `MaxError=0.0399 LU`, `RMSE=0.0219 LU`; Hybrid straddling `0.0899 LU`). | `[OFFLINE CALCULATION EXECUTED]` |

---

## 2. Seven Open Technical Reservations Blocking Verdict B → A

Transition from **Verdict B — READY WITH EXPLICIT TECHNICAL RESERVATIONS** to **Verdict A** is strictly prohibited until every reservation below is closed:

1. **Reservation 1 — ITU-R BS.1770-4 Annex 2 Table 4 Coefficients (`OD-5`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Official `48` double-precision polyphase FIR coefficients are NOT present in the repository or sandbox. True Peak C++ implementation cannot proceed without verbatim standards transcription (`TP-04`).
2. **Reservation 2 — Official EBU Tech 3341 / 3342 WAV Bitstream Compliance Vectors:** `[NOT TESTED]`  
   Deterministic offline tests (`LUFS-01..10`, `LRA-01..16`) are verified in Python IEEE-754 double precision only, NOT against C++ DSP code or official `seq-3341-*.wav` / `seq-3342-*.wav` compliance vectors.
3. **Reservation 3 — High-Frequency K-Weighting Pre-Warping Calibration (`88.2–192 kHz`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Analytical prewarped bilinear transform matches BS.1770-4 `48 kHz` within `<= 0.0361 dB` over `50 Hz..20 kHz`, but behavior across `20–40 kHz` at `88.2 / 96 / 176.4 / 192 kHz` lacks formal acoustic calibration validation.
4. **Reservation 4 — `steadyTimestampNs` Darwin Audio-Thread RT Guarantee (`MixingDoctorPluginUtils.hpp:16–28`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   `capturePlayhead()` calls `std::chrono::steady_clock::now()` directly on the real-time audio callback thread. Because C++20 does not guarantee `steady_clock::now()` is lock-free/syscall-free, either Darwin `commpage` / Xcode Instruments RT verification or a `sampleOffset`-only audio timestamp fallback is mandatory (`TIME-07`).
5. **Reservation 5 — Empirical Logic Pro 11 Callback Traces & Transient Smoothing:** `[NOT TESTED]`  
   Host `processBlock` enforces no universal callback min/max (`32–1024` is only user menu setting). Zero Logic Pro 11 runtime callback traces or transient EMA corpus measurements exist.
6. **Reservation 6 — Apple Silicon Physical CPU / Memory Benchmarks:** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Complete worker DSP budgets (`40.461 M MAC-eq/s` / `80.922 MFLOP/s` active @ 192k dual-LUT; `+TP Interp A = 58.893 M MAC-eq/s`; `5,823,520 B` @ 192k / `2,505,760 B` @ 48k, with provisional `Cat C = 8,192 B`) have NOT been profiled in Xcode Instruments on Apple Silicon.
7. **Reservation 7 — Apple Bash `3.2.57` Execution of Wrapper & Install Scripts:** `[NOT EXECUTED]`  
   Container shell is `GNU bash 5.2.15(1)-release (x86_64-pc-linux-gnu)`. `bash -n rc=0` verifies GNU 5.2.15 syntax only; `install_step0_3.sh:172` (`SIGPIPE`), `:263` (`rollback_failed` exit status), `build_and_install.sh`, and `SH-01..SH-08` remain unexecuted on macOS `/bin/bash` `3.2.57`.

---

## 3. Frozen 50-Parameter Cross-Document Consistency Matrix (REV 3.9)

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
**END OF OPEN ISSUES REV 3.9**
