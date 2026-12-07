# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES & RESERVATIONS REGISTER (REV 3.1)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_1`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Status:** **SPECIFICATION ONLY — NO IMPLEMENTATION AUTHORIZED**

---

## 1. Architectural Decisions Preserved (`OD-1` .. `OD-6`)

All 6 architectural decisions remain locked and uncontradicted across Rev 3.1:
- `OD-1`: `I` + `LRA` (and `M` + `S`) on both `TrackRuntime` and `MasterRuntime`.
- `OD-2`: `I` + `LRA` accumulate ONLY when `playhead.isPlaying && !isBypassed`; `M` + `S` live whenever audio flows.
- `OD-3`: S3 Hybrid spectral architecture (rate-scaled STFT `2048/4096/8192` + decimated 6th-order Butterworth LF bank `25..160 Hz`).
- `OD-4`: `Protocol.hpp` V1 (`112 B`) strictly untouched in Phase 0.4.1; V2 (`336 B` payload / `352 B` wire) deferred to Phase 0.4.2.
- `OD-5`: Uniform 4x True Peak oversampling across all 6 sample rates (`44.1..192 kHz`).
- `OD-6`: Exact ITU-R BS.1770-4 Tables 1–2 K-weighting @ `48 kHz` and analytical bilinear (unnormalized Stage 2 `[1,-2,1]`) at `44.1, 88.2, 96, 176.4, 192 kHz`.

---

## 2. Reservations Resolved at Specification Level in Rev 3.1

1. **Point Critique A (Playhead C++20 & Fallback Semantics):**
   - Verified `SpscAudioRingBuffer` (`seq_cst` atomic fields, zero C++20 data race), corrected lock-free vs wait-free claims (writer wait-free, single read attempt wait-free, retry loop bounded rather than wait-free for fresh value), compared **Option A** (4 retries + `lastValidPlayhead_`, selected for 0.4.1) vs **Option B** (wait-free 3-slot triple buffer), caught the missing `MasterRuntime` playhead read (`MasterRuntime.cpp:398-408`) alongside `TrackRuntime.cpp:742`, and locked a justified **`150 ms`** (`2 x kFeatureInterval`) TTL + `Unknown/Valid/ContendedGrace/Expired` 10-case policy.
2. **Point Critique B (LRA EBU Tech 3342 v3.0 & `0.05 LU` Histogram):**
   - Mapped directly to EBU Tech 3342 v3.0 (`Sec 2.1–2.3, Sec 3, App A`), added exact unquantized `L_S > -70.0` gating *before* histogram binning (removing `-70 LUFS` boundary straddling), calculated all 12 deterministic comparison cases (`<= 0.0498 LU` normal error, documented $\Gamma_{\text{rel}}$ bin-straddling pathology), set internal acceptance criteria (`<= 0.10 LU` non-pathological, `<= 0.25 LU` `< 5 s` short), and prohibited EBU R128 normative compliance claims from the histogram alone.
3. **Point Critique C (S3 IIR Filter Bank):**
   - Computed exact decimation parameters, exact 8th-order LPF coefficients for all 6 rates, exact 9×3 bandpass biquad coefficients at `2756.25 Hz` & `3000 Hz`, exact attenuation/ENBW/pole margins (`min(1-|p|) = 2.73e-3`), clarified droop (`-0.00016 dB` @ `158.5 Hz`, `-0.00101 dB` @ `177.8 Hz`), corrected `192 kHz` LF CPU savings from `11x` to exact **`6.11x`**, and preserved the non-IEC 61260 Class 1 disclaimer.
4. **Point Critique D (True Peak Table 4 Control Procedure):**
   - Defined the complete pre-implementation verification checklist (official ITU-R BS.1770-4 Annex 2 Table 4 source, 48-value checksum/order/phase split, delay `5.875` input samples, startup Gibbs / border / drop-reset behavior, reference vectors) distinguishing underestimation safeguard vs accuracy vs compliance.

---

## 3. Remaining Open Reservations (Blocking Compliance Claims Until Implementation & Testing)

1. **Verbatim ITU-R BS.1770-4 Annex 2 Table 4 Coefficients & Reference Vectors:**
   - Must be transcribed verbatim from the official ITU document and verified against ITU/EBU True Peak vectors (`T05–T08`) during implementation.
2. **Official EBU Tech 3341 / Tech 3342 Test Vectors:**
   - `seq-3341-*` and `seq-3342-*` vectors must be executed on the implemented `DspAnalysisEngine` to confirm `<= ±0.10 LU` match across all 6 sample rates.
3. **OD-6 Non-48 kHz K-Weighting High-Frequency Validation:**
   - Experimental verification of analytical bilinear K-weighting across `44.1..192 kHz` up to `20 kHz` against reference curves.
4. **Transient Density Experimental Calibration (`Metric F`):**
   - Initial operational thresholds ($C=100, \delta_{\text{abs}}=0.025, \delta_{\text{floor}}=0.015, \lambda=2.4, T_{\text{refract}}=50\text{ ms}$) remain uncalibrated on real acoustic/electronic multi-track stems.
5. **Implementation Fixes & Apple Silicon M1 Pro / Logic Pro 11 Benchmarks:**
   - Implement Playhead Option A in **both** `TrackRuntime.cpp` (`line 742`) and `MasterRuntime.cpp` (`refreshSnapshot`/`workerLoop`), verify under TSan (`-fsanitize=thread`), and run real `1..64` track benchmarks at `48/96/192 kHz` in Logic Pro 11 (`droppedAudioSamples == 0`).
6. **Protocol V2 & Master Remote Telemetry UI (`OD-4`):**
   - Intentionally deferred to Phase 0.4.2 (`TrackFeaturePayloadV2`, `336 B` payload / `352 B` wire).
