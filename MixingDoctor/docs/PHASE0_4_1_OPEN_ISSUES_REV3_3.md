# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES & VALIDATION LEDGER (REV 3.3)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_3`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Previous Specification:** `MD-PHASE-0.4.1-ISSUES-REV3_2` (REV 3.2)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 1. Status of Architectural Decisions (`OD-1` .. `OD-6`)

All six primary architectural decisions are maintained without contradiction:

| Decision ID | Description | Status in REV 3.3 | Action / Policy |
|---|---|---|---|
| **OD-1** | Integrated LUFS ($I$) and LRA on both TRACK and MASTER. | **LOCKED & PRESERVED.** | Baseline `MasterRuntime` gap identified (bypass parameter ignored, playhead unread); resolved in spec via shared `BlockDescriptor` architecture. |
| **OD-2** | Gating: $I$ and LRA accumulate ONLY when `desc.isPlaying && !desc.isBypassed`. Live passthrough meters remain active while audio flows. | **LOCKED & PRESERVED.** | Corrected in REV 3.3 to decouple historical block validity from worker thread delay, preventing retroactive invalidation of queued blocks. |
| **OD-3** | S3 Hybrid Spectral Architecture: rate-scaled STFT ($2048/4096/8192$) + decimated 8th-order LPF ($300\text{ Hz}$) + 9 cascaded 6th-order BPFs ($25\dots 160\text{ Hz}$). | **LOCKED & PRESERVED.** | Full aliasing test matrix verified for all 6 rates ($> 149.4\text{ dB}$ rejection); $6.11x$ LF CPU reduction derived from exact operation counts. |
| **OD-4** | Protocol V1 (`TrackFeaturePayloadV1` = $112\text{ B}$) untouched in Phase 0.4.1. | **LOCKED & PRESERVED.** | Protocol V2 ($336\text{ B}$ payload / $352\text{ B}$ wire) deferred to Phase 0.4.2. |
| **OD-5** | Uniform 4x polyphase FIR True Peak oversampling at all 6 sample rates ($44.1\dots 192\text{ kHz}$). | **PRESERVED AS INTENDED ARCHITECTURE; IMPLEMENTATION BLOCKED.** | Implementation explicitly deferred until authoritative ITU-R BS.1770-4 Table 4 coefficients are transcribed and verified. |
| **OD-6** | Exact K-weighting coefficients at $48\text{ kHz}$; analytical bilinear transform at non-$48\text{ kHz}$ rates. | **LOCKED & PRESERVED.** | Validated mathematically to $\le 0.036\text{ dB}$ error over $50\text{ Hz}\dots 15\text{ kHz}$; high-frequency ($15\dots 20\text{ kHz}$) verification flagged as open test item. |

---

## 2. Technical Reservations Resolved in REV 3.3

1. **Historical Validity vs Freshness Decoupled (Critical Issue A):**
   - Corrected the flawed REV 3.2 gating condition `newGateActive = desc.isPlaying && !desc.isBypassed && !freshnessExpired`.
   - Historical block validity is determined strictly at capture time (`desc.isPlaying && !desc.isBypassed`) and is immutable. Queued blocks are never invalidated by worker thread scheduling delays.
   - Freshness applies strictly to the real-time publication stream, preventing future ghost accumulation when callbacks halt.
   - Complete 14-situation processing semantics table defined.
2. **Deterministic Queue Architecture Specified (Critical Issue A.3):**
   - Compared single interleaved queue, parallel SPSC `BlockDescriptor` ring, and fixed 512-frame slots across 10 dimensions.
   - Recommended Approach 2 (Parallel SPSC `BlockDescriptor` ring, $40\text{ B/slot}$, $4096\dots 16384$ slots) with atomic pre-admission checking both audio and descriptor space. Real-time audio cost $< 5\text{ ns}$.
3. **TRACK and MASTER Parity Formalized (Critical Issue B):**
   - Identified baseline `MasterRuntime.cpp:216, 232` bug where `isBypassed` is commented out and lines 376–408 never read playhead.
   - Confirmed MASTER has its own direct audio callback and `getPlayHead()` on the Master bus in Logic Pro 11; does not infer transport from TRACK IPC.
   - Unified TRACK and MASTER with identical `BlockDescriptor` and gating semantics.
4. **150 ms Freshness Timing & 5-State Machine Formalized (Critical Issue C):**
   - Derived worst-case detection delays: theoretical ideal bound $165\text{–}216\text{ ms}$; realistic macOS jitter bound ($J \le 50\text{ ms}$) $268\text{ ms}$; acknowledged unbounded delay if OS starves the thread.
   - Defined 5-state machine: `UNINITIALIZED`, `FRESH_PLAYING`, `FRESH_STOPPED`, `STALE`, `RECOVERING`.
   - Justified $150\text{ ms}$ threshold ($> 92.9\text{ ms}$ max host buffer; $\le 1.5$ sub-blocks overrun). Freshness anchored strictly on audio callback timestamps; re-reading unchanged snapshots never refreshes freshness.
5. **True Peak Mathematical Correction (Critical Issue D):**
   - Clarified distinction between Sample Peak ($-3.0103\text{ dBFS}$), True Peak ($0.0000\text{ dBTP}$), and relative inter-sample overshoot ($+3.0103\text{ dB}$) for a normalized unit sinusoid at $f = F_s/4, \phi = 45^\circ$.
   - Explicitly resolved the mislabeled $+3.01\text{ dBTP}$ terminology from earlier revisions.
   - Formally deferred True Peak implementation until Table 4 transcription.
6. **S3 Six-Rate Aliasing Test Matrix (Issue E):**
   - Calculated exact folding frequencies, Nyquist limits, and attenuation ($> 149.4\text{ dB}$, alias leakage $< -149.4\text{ dBFS}$) for all 6 sample rates across bands $0\dots 8$.
   - Re-verified $6.11x$ LF CPU reduction at $192\text{ kHz}$ from exact MAC counts.
   - Preserved non-IEC 61260 Class 1 disclaimer verbatim.
7. **LRA Reproducibility & Convention (Issue F):**
   - Fixed count inconsistency: exactly 16 scenarios (`LRA-01` .. `LRA-16`) evaluated in Python simulation.
   - Primary convention locked to nearest-rank $\lceil p \cdot N_{\text{rel}} \rceil - 1$.
   - Reported Max Error $0.0498\text{ LU}$, RMS Error $0.0236\text{ LU}$.
8. **Bash `set -e` Global Scope Bug (REV 3.2 Issue A):**
   - Removed global `set -e` execution inside `run_logged_stage()` before `return`.
   - Top-level caller exclusively manages `set +e ... RC=$?; set -e`.

---

## 3. Remaining Open Technical Reservations & Blockers

The following items remain open and must be resolved before implementation or normative compliance can be claimed:

1. **[BLOCKER — True Peak Implementation] Verbatim ITU-R BS.1770-4 Table 4 Transcription:**
   - The 48 FIR filter coefficient literals must be transcribed verbatim from an authoritative copy of Recommendation ITU-R BS.1770-4 (10/2015), Annex 2, Section 2, Table 4.
   - Must verify that each of the 4 polyphase branches sums to $1.0 \pm 10^{-6}$.
   - True Peak implementation is **STRICTLY BLOCKED** until this data is supplied.
2. **[BLOCKER — Normative EBU Compliance] Official EBU Tech 3341 / 3342 Bitstream Test Vectors:**
   - Official EBU test suites (`seq-3341-*` for Integrated LUFS, `seq-3342-*` for LRA) must be executed against the C++ DSP engine across all 6 sample rates.
   - No EBU R128 / Tech 3342 compliance may be claimed until these vectors pass.
3. **[OPEN — Unit Testing] OD-6 Non-48 kHz K-Weighting High-Frequency Validation:**
   - Must execute C++ unit tests evaluating analytical bilinear K-weighting from $15\text{ kHz}$ to $20\text{ kHz}$ at $44.1, 88.2, 96, 176.4,$ and $192\text{ kHz}$.
4. **[OPEN — Empirical Tuning] Transient Density Threshold Calibration (Metric F):**
   - Initial heuristic parameters ($C=100.0, \delta_{\text{abs}}=0.025, \delta_{\text{floor}}=0.015, \lambda=2.4, T_{\text{refract}}=50\text{ ms}$) require empirical calibration against real-world multi-track stems.
5. **[NOT YET VALIDATED — Implementation] C++ Engine, TSan & Wrapper Execution:**
   - Implement `BlockDescriptor` SPSC ring in `SpscAudioRingBuffer.hpp`.
   - Update `TrackRuntime` and `MasterRuntime` with per-block gating and un-comment `isBypassed` on Master.
   - Implement `DspAnalysisEngine` and execute test suite under `-fsanitize=thread`.
   - Execute mock test suite `SH-01` .. `SH-08` for `build_and_install.sh`.
6. **[NOT YET VALIDATED — Hardware] Native macOS Apple Silicon & Logic Pro 11 Benchmarks:**
   - Compile native `arm64` Release AUv2 plugins on Apple Silicon.
   - Validate with `auval -v aufx Mdtr MxDr` and `auval -v aufx Mdms MxDr`.
   - Execute Logic Pro 11 multi-track session ($1\dots 64$ tracks) across all 6 sample rates, verifying zero dropouts (`droppedAudioSamples == 0`) and measuring real-world CPU/RAM usage.

---

## 4. Honesty and Validation Ledger

Every major assertion across the REV 3.3 specification documents is mapped to its exact evidence category below:

| Claim / Specification Area | Evidence Category | Justification / Source Document |
|---|---|---|
| Phase 0.3.3 AUv2 compilation, Logic Pro 11 loading, and UDS IPC | **E. Verified in Logic Pro 11** | Independently validated by user on Apple Silicon Mac with Logic Pro 11. |
| Zero audio-thread heap allocations, locks, IPC, or latency in Phase 0.3.3 | **A. Verified by source inspection** | Audited in `TrackPluginProcessor.cpp`, `MasterPluginProcessor.cpp`, `SpscAudioRingBuffer.hpp`. |
| MasterRuntime comments out `isBypassed` and never reads playhead | **A. Verified by source inspection** | Directly observed in `MasterRuntime.cpp:216, 232` (`/*isBypassed*/`) and lines 376–408. |
| Baseline `TrackRuntime:742` forwards zeroed snapshot on seqlock retry failure | **A. Verified by source inspection** | Directly observed in `TrackRuntime.cpp:742` (`(void)ring_.tryReadLatestPlayhead(ph)`). |
| Bash `set -e` global scope aborts caller on non-zero return | **B. Verified by mathematical / shell calculation** | Verified against POSIX shell execution model and Apple Bash 3.2.57 behavior. |
| $45^\circ$ unit sine has True Peak $0.0000\text{ dBTP}$, Sample Peak $-3.0103\text{ dBFS}$, overshoot $+3.0103\text{ dB}$ | **B. Verified by mathematical calculation** | Analytically derived from $x[n] = \sin(\frac{\pi}{2}n + \frac{\pi}{4})$; exact IEEE-754 values. |
| Unity-K channel summation: Mono $-3.7013\text{ LUFS}$, Stereo $-0.6910\text{ LUFS}$ | **B. Verified by mathematical calculation** | Derived from $-0.691 + 10\log_{10}(\sum G_i z_i)$ for $0\text{ dBFS}$ peak sine wave. |
| S3 decimation folds alias frequencies by $> 149.4\text{ dB}$ into bands 0..8 | **B. Verified by mathematical calculation** | Analytically evaluated from 8th-order Butterworth LPF transfer function across all 6 rates. |
| S3 LF bank CPU reduction of $6.11x$ at $192\text{ kHz}$ ($51.84\text{ M} \to 8.49\text{ M MAC/s}$) | **B. Verified by mathematical calculation** | Computed from exact MAC counts ($9 \times 3 \times 5 \times 2 \times F_s$ vs LPF + decimated BPFs). |
| 16 LRA simulation scenarios produce Max Error $0.0498\text{ LU}$, RMS $0.0236\text{ LU}$ | **B. Verified by simulation** | Evaluated via Python 3 IEEE-754 double simulation over $100\text{ ms}$ energy sequences. |
| Parallel SPSC `BlockDescriptor` queue architecture ($40\text{ B/slot}$, atomic pre-admission) | **F. Proposed but not yet tested** | Proposed specification for Phase 0.4.1; NOT implemented in Phase 0.3.3 source code. |
| 5-State transport and freshness state machine with $150\text{ ms}$ timeout | **F. Proposed but not yet tested** | Proposed specification for Phase 0.4.1; NOT implemented in Phase 0.3.3 source code. |
| Corrected `build_and_install.sh` reference wrapper | **F. Proposed but not yet tested** | Proposed specification for Phase 0.4.1; syntax checked via `bash -n`; not yet executed on macOS. |
| ITU-R BS.1770-4 Annex 2 Table 4 polyphase FIR coefficients | **G. Blocked by missing authoritative data** | Official ITU-R Table 4 literals not yet transcribed into repository; implementation blocked. |
| Official EBU Tech 3341 / 3342 bitstream compliance | **G. Blocked by missing authoritative data** | Requires official EBU reference audio bitstreams (`seq-3341-*`, `seq-3342-*`). |
| 64-track CPU/RAM performance at $192\text{ kHz}$ in Logic Pro 11 | **F. Proposed but not yet tested** | Theoretical estimate only ($3.57\text{ GMAC/s}$); empirical measurement not yet performed. |

---

## 5. Explicit Non-Implementation Confirmation

**CONFIRMATION:**
Phase 0.4.1 implementation has **NOT** been started.
- Zero C++ source files (`.cpp`) have been created, modified, or deleted.
- Zero C++ header files (`.hpp`) have been created, modified, or deleted.
- Zero Bash scripts in `MixingDoctor/scripts/` have been created, modified, or deleted.
- Zero CMake files have been created, modified, or deleted.
- Zero test source files in `MixingDoctor/tests/` have been created, modified, or deleted.
- Protocol V1 in `core/include/md/Protocol.hpp` remains 100% untouched.
- Zero plugin binaries or `.component` bundles have been built or modified.
- Zero ZIP archives have been generated.
- All source files, build scripts, tests, and CMake configuration match baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea` byte-for-byte.
