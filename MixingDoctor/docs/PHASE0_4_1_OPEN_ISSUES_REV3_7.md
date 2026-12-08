# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES & DECISION LOG (REV 3.7)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_7`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 non-doc files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

- **`[EXISTING — SOURCE VERIFIED]`** *(Cat A)* — Verified directly in baseline Phase 0.3.3 source files.
- **`[PROPOSED — NOT IMPLEMENTED]`** *(Cat F)* — Designed Phase 0.4.1 specification not yet written in C++ or scripts.
- **`[MATHEMATICALLY DERIVED]`** *(Cat B/C)* — Derived analytically or verified via inline double-precision calculations.
- **`[NOT EXECUTED]` / `[NOT TESTED]`** *(Cat C/D/E)* — Untested on C++, Apple Bash 3.2.57, Apple Silicon, or Logic Pro 11.
- **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** *(Cat G)* — Missing authoritative data or hardware validation.

---

## 1. Status of Architectural Decisions (`OD-1` .. `OD-6`)

| ID | Subject | REV 3.7 Decision & Reconciliation | Epistemic Status |
|:---|:---|:---|:---|
| **`OD-1`** | **Audio Thread Safety, Queues & Admission** | Planar `SpscAudioRingBuffer` (`131,072`–`524,288` frames) **`[EXISTING]`**. Proposed `descRing_` (`32,768` $\times$ `40 B BlockDescriptor` = `1.250 MiB`), Option A atomic drop-both admission, and inline `pushBlockDouble` (fixing `TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281`) **`[PROPOSED]`**. Host callback size imposes zero floor/ceiling (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`). | Spec Resolved; **`[PROPOSED — NOT IMPLEMENTED]`** |
| **`OD-2`** | **Historical Eligibility, Discontinuity & Parity** | Tripartite model: historical `isPlaying && !isBypassed && !corrupt` eligibility, Strategy A Full Reset on discontinuity (zero filter/STFT/M/S/partial states; preserve $I$ & LRA), `150 ms` freshness timeout, unified TRACK/MASTER semantics (fixing `MasterRuntime.cpp:216,232,376–385`). Callback quantization $\le 23.22\text{ ms}$ (Logic live) / $92.88\text{ ms}$ (4096 offline); no universal `<= 0.033 LU` cap (`0.9648 LU` on `LUFS-09`). | Spec Resolved; **`[PROPOSED — NOT IMPLEMENTED]`** |
| **`OD-3`** | **S3 Hybrid LF Spectral Bank** | $D \in \{16,32,64\}$, 8th-order Butterworth LPF ($300\text{ Hz}$, $>149.5\text{ dB}$ attenuation across all 6 rates), 9 6th-order Butterworth BPFs ($25.12\text{–}158.49\text{ Hz}$). Reconciled $6.11\times$ LF reduction (`51.84M -> 8.49M MAC/s` @ 192k). Mandatory non-IEC-61260 French disclaimer required. | Spec Resolved; **`[PROPOSED — NOT IMPLEMENTED]`** |
| **`OD-4`** | **Protocol V1 Preservation** | Byte layout & message types in `Protocol.hpp` preserved 100%; Protocol V2 deferred. | **`[EXISTING — SOURCE VERIFIED]`** |
| **`OD-5`** | **True Peak 4x Polyphase FIR** | 45-deg unit sine proof fixed (`0.0000 dBTP` vs `-3.0103 dBFS`, `+3.0103 dB` overshoot). Polyphase rate = `96 * Fs` = `18.432 M MAC/s` (`36.864 MFLOP/s`) @ 192k (Interp A vs `73.728 M` Interp B overcount). | **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** |
| **`OD-6`** | **LRA Nearest-Rank & Histogram** | Deterministic 16-scenario suite verified (`MaxError = 0.0399 LU` at `LRA-03`, `RMSError = 0.0219 LU`, tol `<= 0.10 LU`). | **`[MATHEMATICALLY DERIVED]`**; C++ **`[NOT TESTED]`** |

---

## 2. Six Open Technical Reservations (`[UNRESOLVED — IMPLEMENTATION BLOCKED]` / `[NOT TESTED]`)

Implementation authorization CANNOT be downgraded from **Verdict B (Ready with Explicit Technical Reservations)** to **A** until all reservations below are resolved:

1. **Reservation 1 — ITU-R BS.1770-4 Annex 2 Table 4 Coefficients (`OD-5`):**
   Official 48 double-precision polyphase FIR coefficients are NOT present in the workspace. True Peak DSP C++ coding remains **STRICTLY BLOCKED**.
2. **Reservation 2 — Official EBU Tech 3341 / 3342 WAV Bitstream Compliance Vectors:**
   `seq-3341-*.wav` and `seq-3342-*.wav` compliance vectors have NOT been executed against C++ DSP code (`[NOT TESTED]`).
3. **Reservation 3 — High-Frequency K-Weighting Pre-Warping Calibration (`88.2–192 kHz`):**
   Coefficients above $48\text{ kHz}$ require closed-form bilinear transform pre-warping at $f_{\text{shelf}} = 1681.97\text{ Hz}$ and frequency-response verification up to $40\text{ kHz}$.
4. **Reservation 4 — Empirical Logic Pro 11 Callback Traces & Transient Smoothing:**
   Real-world Logic Pro 11 callback size distributions (`min`, `max`, bounce tails) and transient density EMA decay constants require empirical measurement on macOS hardware.
5. **Reservation 5 — Apple Silicon Physical CPU / Memory Benchmarks:**
   Unverified `"~0.34 us"` audio-thread timings were stripped in REV 3.7. Reconciled worker budgets (`39.411 M MAC-eq/s` = `78.822 MFLOP/s` active; `5.824 MB` = `5.554 MiB`/instance) require Instruments profiling under CoreAudio priority on Apple Silicon.
6. **Reservation 6 — Apple Bash `3.2.57` Execution of Wrapper & Hardened Install Script:**
   This Linux container only has GNU bash `5.2.15`; Apple Bash `3.2.57` runtime semantics and `SH-01..SH-08` execution remain **`[NOT EXECUTED]`**.

---
**END OF OPEN ISSUES REV 3.7**
