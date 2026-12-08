# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES, TECHNICAL RESERVATIONS & DECISION LOG (REV 3.8)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_8`
- **Revision / Date:** `REV 3.8` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 baseline files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Authorization Status:** **SPECIFICATION FREEZE ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Status of Architectural Decisions (`OD-1` .. `OD-6`)

| ID | Subject | REV 3.8 Reconciled Decision & Verification Basis | Epistemic Status |
|:---|:---|:---|:---|
| **`OD-1`** | **Audio Thread Safety, Queues & Admission** | Planar `SpscAudioRingBuffer` (`131,072`–`524,288` frames) `[EXISTING — SOURCE VERIFIED]`. Proposed `descRing_` (`32,768` $\times$ `40 B BlockDescriptor` = `1,310,720 B`), Option A atomic drop-both admission, inline `pushBlockDouble` (fixing `TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281`), producer `audioWritePos_(release) < descWritePos_(release)` ordering, `discontinuityPending_.exchange(false)` strictly on non-zero admit, `numSamples == 0` edge latching, and defensive mismatch guard `[PROPOSED — NOT IMPLEMENTED]`. Host callback size imposes zero floor/ceiling (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`). | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-2`** | **Historical Eligibility, Discontinuity & Parity** | Tripartite model: historical `isPlaying && !isBypassed && !corrupt` eligibility, Strategy A Full Reset (`9` components: preserve $I$ & LRA, clear transients/IIR/FIR/STFT/partial `100 ms`), `150 ms` UI freshness timeout, multi-chunk `>2048` worker draining (`discontinuityBefore` on chunk `0` only), unified TRACK/MASTER semantics (fixing `MasterRuntime.cpp:216,232,376–385`). Callback quantization $\le 23.2200\text{ ms}$ (Logic live `1024@44.1k`) / `92.8798 ms` (`4096@44.1k`); universal `<= 0.033 LU` claim refuted (`LUFS-04 = 0.1077 / 0.1049 LU`; `LUFS-05 = 0.2989 / 0.2897 LU`; `LUFS-09 = 0.9648 LU` across `3 <= delta <= 4797`). | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-3`** | **S3 Hybrid LF Spectral Bank** | $D \in \{16,32,64\}$, 8th-order Butterworth LPF ($300\text{ Hz}$, `min(1-|p|)=0.00191`, `[2578.42, 2934.08]` / `[2822.17, 3177.83] Hz` attenuation `>= 149.53 dB`), 9 6th-order Butterworth BPFs (exact centers `25.12–158.49 Hz`, `-3 dB` span `[22.39, 177.83] Hz`, `min(1-|p|)=0.00273`). Reconciled `6.1060x` (`6.11x`) LF reduction (`51.840M -> 8.490M MAC/s` @ 192k). Verbatim non-IEC-61260 French disclaimer mandated. | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-4`** | **Protocol V1 Preservation** | Byte layout & structs (`16/120/104/112/48/32 B`) in `Protocol.hpp` preserved 100%; Protocol V2 deferred. | `[EXISTING — SOURCE VERIFIED]` |
| **`OD-5`** | **True Peak 4x Polyphase FIR** | 45-deg unit sine proof verified (`0.0000 dBTP` vs `-3.0103 dBFS`, `+3.0103 dB` overshoot). Polyphase rate = `96 * Fs` = `18.432 M MAC/s` (`36.864 MFLOP/s`) @ 192k (Interp A vs `73.728 M` Interp B overcount). Official Table 4 `48` double-precision FIR literals absent. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| **`OD-6`** | **LRA Nearest-Rank & Histogram** | Deterministic 16-scenario suite verified: normative self-consistent `Gamma_LRA,hist` (`MaxError = 0.0399 LU` at `LRA-03`, `RMSE = 0.0219 LU`); hybrid bin-622 straddling hazard (`0.0899 LU`, `<= 0.10 LU`) & `N=6` percentile sensitivity documented. C++ integration untested. | `[OFFLINE CALCULATION EXECUTED]` |

---

## 2. Six Open Technical Reservations Blocking Verdict B → A

Transition from **Verdict B — READY WITH EXPLICIT TECHNICAL RESERVATIONS** to **Verdict A** is strictly prohibited until every reservation below is closed with empirical artifacts:

1. **Reservation 1 — ITU-R BS.1770-4 Annex 2 Table 4 Coefficients (`OD-5`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Official `48` double-precision polyphase FIR coefficients are NOT present in the repository or sandbox. True Peak C++ implementation cannot proceed without verbatim standards transcription (`TP-04`).
2. **Reservation 2 — Official EBU Tech 3341 / 3342 WAV Bitstream Compliance Vectors:** `[NOT TESTED]`  
   Deterministic offline tests (`LUFS-01..10`, `LRA-01..16`) are verified in Python IEEE-754 double precision, NOT against C++ DSP code or official `seq-3341-*.wav` / `seq-3342-*.wav` compliance vectors.
3. **Reservation 3 — High-Frequency K-Weighting Pre-Warping Calibration (`88.2–192 kHz`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Analytical prewarped bilinear transform matches BS.1770-4 `48 kHz` within `<= 0.0361 dB` over `50 Hz..20 kHz`, but coefficients across `20–40 kHz` at `88.2 / 96 / 176.4 / 192 kHz` require formal acoustic calibration validation.
4. **Reservation 4 — Empirical Logic Pro 11 Callback Traces & Transient Smoothing:** `[NOT TESTED]`  
   Host callbacks exhibit zero structural floor/ceiling (`processBlock`); live Logic Pro 11 histograms (`min`, `max`, bounce/freeze distributions) and transient density EMA decay constants have zero measured runtime data.
5. **Reservation 5 — Apple Silicon Physical CPU / Memory Benchmarks:** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Reconciled worker budgets (`39.411 M MAC-eq/s` / `78.822 MFLOP/s` active @ 192 kHz dual-LUT; `+TP Interp A = 57.843 M MAC-eq/s`; `5,823,520 B` = `5.554 MiB`/instance) and audio-thread RT latency have NOT been profiled in Xcode Instruments under CoreAudio priority on Apple Silicon (`M1 Pro` or newer).
6. **Reservation 6 — Apple Bash `3.2.57` Execution of Wrapper & Install Scripts:** `[NOT EXECUTED]`  
   Container shell is **GNU bash `5.2.15(1)-release (x86_64-pc-linux-gnu)`**. Syntax checks (`bash -n rc=0`) verify GNU 5.2.15 parsing only; `install_step0_3.sh:172` (`SIGPIPE`), `:263` (`rollback_failed` exit status), `build_and_install.sh`, and `SH-01..SH-08` remain unexecuted on macOS `/bin/bash` `3.2.57`.

---

## 3. Frozen 39-Parameter Cross-Document Consistency Matrix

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
**END OF OPEN ISSUES REV 3.8**
