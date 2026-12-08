# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES, RESERVATIONS & DECISION LOG (REV 3.10)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_10`
- **Revision / Date:** `REV 3.10` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit ref `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across all seven REV 3.10 deliverables: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`. Where evidence is absent: **`NOT VERIFIED — INSUFFICIENT EVIDENCE`**.

---

## 1. Status of Architectural Decisions (`OD-1` .. `OD-6`)

| ID | Subject | REV 3.10 Reconciled Decision & Verification Basis | Epistemic Status |
|:---|:---|:---|:---|
| **`OD-1`** | **Audio Thread Safety, Queues & Admission** | Planar `SpscAudioRingBuffer` (`131,072`–`524,288` frames) `[EXISTING — SOURCE VERIFIED]`. Proposed `descRing_` (`32,768` $\times$ `40 B` = `1,310,720 B`), Option A admission (`N <= audioRing_.capacity()` rate-scaled), inline `pushBlockDouble`, C++20 `audioWritePos_(release)` < `descWritePos_(release)` $\to$ `descWritePos_(acquire)` with 7 invariants + 4 failure guards, `N=0` edge latching, `steadyNowNs()` audio-thread removal recommended (`sampleOffset` + worker clock separation). `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`. | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-2`** | **Historical Eligibility, Discontinuity & Parity** | Tripartite model: historical `isPlaying && !isBypassed && !corrupt` eligibility, Strategy A Reset (`9` components: preserve $I$ & LRA, clear transients/IIR/FIR/STFT/partial `100 ms`), dynamic `Mono <-> Stereo` zero-state rule on `1->2`, strict separation of 4 freshness clocks (`sampleOffset`, worker clock, last valid audio age, `150 ms` UI TTL), multi-chunk `>2048` worker draining, unified TRACK/MASTER parity (`MasterRuntime:216,232,376`). | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-3`** | **S3 Hybrid LF Spectral Bank** | $D \in \{16,32,64\}$, 8th-order Butterworth LPF ($300\text{ Hz}$, `min(1-|p|)=0.001913` @ 192k), 9 6th-order Butterworth BPFs (exact centers `25.12–158.49 Hz`, `-3 dB` span `[22.39, 177.83] Hz`, `min(1-|p|)=0.002729` @ 3k). Reconciled `6.1060x` (`6.11x`) LF reduction (`51.840M -> 8.490M MAC/s` @ 192k). IEEE-754 `double` coefficients & DF2T state mandated over `float32`. Verbatim non-IEC-61260 French disclaimer mandated. | `[PROPOSED — NOT IMPLEMENTED]` |
| **`OD-4`** | **Protocol V1 Preservation** | Byte layout & structs (`16/120/104/112/48/32 B`) in `Protocol.hpp` preserved 100%; Protocol V2 deferred. | `[EXISTING — SOURCE VERIFIED]` |
| **`OD-5`** | **True Peak 4x Polyphase FIR** | 45-deg unit sine proof verified (`0.0000 dBTP` vs `-3.0103 dBFS`, `+3.0103 dB` overshoot). Polyphase rate = `4 branches * 12 taps/phase = 48 MAC/sample/ch = 96 MAC/stereo frame = 18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k Interp A vs `73.728 M` Interp B overcount). Official ITU-R BS.1770-4 Table 4 `48` double literals absent. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| **`OD-6`** | **LRA Engineering Choices & EBU Alignment** | EBU Tech 3342 v3.0 core vs MIXING DOCTOR proposed `ceil(p*N)-1`, `1,800`-bin `0.05 LU` histogram (`>=+20` clamped to bin `1799`), and `HistGam` cleanly separated. Audit proves EBU MATLAB `round((N-1)*p)` matches NR on 14/16 scenarios (`0.0000 LU`) but diverges on `LRA-13` (`-0.1765 LU`) & `LRA-14` (`-0.3628 LU`). | `[OFFLINE CALCULATION EXECUTED]` |

---

## 2. Eight Open Technical Reservations Blocking Verdict B → A

Transition from **Verdict B — CONDITIONALLY ACCEPTABLE WITH EXPLICIT TECHNICAL RESERVATIONS** to **Verdict A** is strictly prohibited until every reservation below is resolved:

1. **Reservation 1 — ITU-R BS.1770-4 Annex 2 Table 4 Coefficients (`OD-5`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Official `48` double-precision polyphase FIR coefficients are NOT present in the repository (`NOT VERIFIED — INSUFFICIENT EVIDENCE`).
2. **Reservation 2 — Official EBU Tech 3341 / 3342 WAV Bitstream Compliance & LRA Formula Selection (`OD-6`):** `[NOT TESTED]`  
   Offline checks ran in Python only (`LUFS-01..10`, `LRA-01..16`), NOT against official `seq-3341-*.wav` / `seq-3342-*.wav` bitstreams. Additionally, `ceil(p*N)-1` vs EBU MATLAB `round((N-1)*p)` diverges by `-0.1765 LU` (`LRA-13`) and `-0.3628 LU` (`LRA-14`).
3. **Reservation 3 — High-Frequency K-Weighting Pre-Warping Calibration (`20–40 kHz` at `88.2–192 kHz`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Prewarped bilinear transform matches BS.1770-4 `48 kHz` within `<= 0.0361 dB` over `50 Hz..20 kHz`, but `20–40 kHz` behavior lacks calibration consensus.
4. **Reservation 4 — `steadyTimestampNs` Audio-Thread Safety (`MixingDoctorPluginUtils.hpp:16–44`):** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   `capturePlayhead()` calls `std::chrono::steady_clock::now()` on the audio callback thread without C++/Apple RT certification. REV 3.10 recommends removing `steady_clock::now()` from the audio thread (`sampleOffset` + worker clock assignment).
5. **Reservation 5 — Empirical Logic Pro 11 Callback Traces & Transient EMA Corpus:** `[NOT TESTED]`  
   Zero Logic Pro 11 callback distributions or transient corpus measurements exist (`NOT VERIFIED — INSUFFICIENT EVIDENCE`).
6. **Reservation 6 — Apple Silicon Physical CPU, Cache & Unquantified RSS Profiling:** `[UNRESOLVED — IMPLEMENTATION BLOCKED]`  
   Quantified DSP/buffer models (`40.461 M` / `28.749 M` MAC-eq/s; `5,823,520 B` @ 192k) exclude dynamic containers (`SessionRegistry`, `UdsServer`/`UdsTransport`, `std::string`/`std::deque`), JUCE/AU host memory, and physical M-series Instruments profiling.
7. **Reservation 7 — `install_step0_3.sh:172,263` Hardening Defects:** `[EXISTING — SOURCE VERIFIED]`  
   Line `172` (`plutil | grep -q` under `pipefail` risks `SIGPIPE 141` false negative on `resourceUsage` check); lines `182–264` (`exit "${exit_code}"` masks `rollback_failed=1` and leaves unverified rollback status undifferentiated).
8. **Reservation 8 — Apple macOS `/bin/bash 3.2.57` Execution of Scripts & `test_install_step0_3.sh`:** `[NOT EXECUTED]`  
   Host container runs `GNU bash 5.2.15`; macOS `/bin/bash 3.2.57`, native `plutil`/`ditto`/`codesign`/`auval`, `tests/test_install_step0_3.sh`, and `SH-01..SH-08` remain unexecuted.

---

## 3. Authoritative 52-Parameter Cross-Document Consistency Matrix (REV 3.10)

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
**END OF OPEN ISSUES REV 3.10**
