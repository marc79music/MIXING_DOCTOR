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

1. **Correction A (Build/Install Script REV 3.1):**
   - Fixed the Bash `if ! run_logged_stage ...; then BUILD_RC=$?` inverted-exit bug (and hardcoded `exit 1` / post-install `log_msg` `tee` clobbering) via `set +e ... BUILD_RC=$?; set -e`, atomic `pipe_results=( "${PIPESTATUS[@]}" )`, and `exit "${BUILD_RC}"` / `exit "${INSTALL_RC}"`.
2. **Correction B (Playhead C++20 & Fallback Semantics):**
   - Verified `SpscAudioRingBuffer` (`seq_cst` atomic fields, zero C++20 data race), corrected lock-free vs wait-free claims, compared Bounded Retry vs Cached Snapshot (`Option A`) vs Wait-Free Triple Buffer (`Option B`), identified `TrackRuntime.cpp:742` plus `MasterRuntime.cpp:216,232,398-408` (`isBypassed_` + playhead read), and locked a justified `150 ms` TTL 11-case policy (incl. bypass/reactivation & loop).
3. **Correction C (S3 IIR Filter Bank & Rigorous Anti-Aliasing):**
   - Replaced the insufficient `1200 Hz` check (`< Fs_lf/2`) with exact alias-zone calculations $k \cdot F_{s,\text{lf}} \pm [22.39, 177.83]\text{ Hz}$ across all 6 sample rates (`worst-case k=1`: `-149.53..-156.54 dB`, broadband alias leakage `< -149.4 dBFS`, `<= -120.0 dBFS` pass threshold), published exact LPF + 9-BPF coefficients, corrected `192 kHz` LF CPU savings from `11x` to `6.11x`, and preserved the non-IEC 61260 Class 1 disclaimer.
4. **Correction D (True Peak Table 4 Control Procedure):**
   - Explicitly marked BS.1770-4 Annex 2 Table 4 coefficients as **[UNVERIFIED — NOT YET TRANSCRIBED FROM OFFICIAL ITU PDF; NEVER INVENTED]**, locked the 9-point pre-implementation checklist & 6 test vector categories, and strictly separated `TruePeak >= SamplePeak` from interpolator accuracy and standards conformity.
5. **Correction E (LRA EBU Tech 3342 v3.0 & `0.05 LU` Histogram):**
   - Verified against EBU Tech 3341 & 3342 v3.0 (`Sec 2.1–2.3, Sec 3, App A`), added raw `L_S > -70.0` gating before binning, calculated 12 deterministic cases (`0.0498 LU` max normal error, `<= 0.10 LU` internal threshold), defined `< 3.0 s` invalid behavior, and prohibited EBU R128 compliance claims solely from the histogram.
6. **Correction F (Performance & Real-Time Safety):**
   - Audited all 8 audio-thread prohibitions via source inspection (confirmed zero allocs/locks/IPC/FS/logging/network/AI/unbounded loops), defined the M1 Pro / Logic Pro 11 6-rate 64-track benchmark protocol, and explicitly flagged 64-instance / `192 kHz` DSP performance as unmeasured.

---

## 3. Remaining Open Reservations (Blocking Implementation Sign-Off / Compliance Claims)

1. **Verbatim ITU-R BS.1770-4 Annex 2 Table 4 Coefficients & Reference Vectors (`[UNVERIFIED]`):**
   - Transcribe verbatim from the official ITU document and pass all 6 vector categories (`T05–T08`) before claiming BS.1770-4 compliance.
2. **Official EBU Tech 3341 / Tech 3342 Test Vectors (`[NOT TESTED]`):**
   - Execute `seq-3341-*` and `seq-3342-*` on the implemented `DspAnalysisEngine` across all 6 sample rates.
3. **OD-6 Non-48 kHz K-Weighting High-Frequency Validation (`[NOT TESTED]`):**
   - Verify analytical bilinear K-weighting across `44.1..192 kHz` up to `20 kHz`.
4. **Transient Density Experimental Calibration (`Metric F`, `[NEEDS EXPERIMENTATION]`):**
   - Tune initial operational thresholds ($C=100, \delta_{\text{abs}}=0.025, \delta_{\text{floor}}=0.015, \lambda=2.4, T_{\text{refract}}=50\text{ ms}$) against real multi-track stems.
5. **Runtime Fixes & Native macOS M1 Pro / Logic Pro 11 Benchmarks (`[AWAITING NATIVE VALIDATION]`):**
   - Implement Playhead Option A in `TrackRuntime.cpp:742` AND `MasterRuntime.cpp` (`isBypassed_` + Option A read) under TSan; execute mock harness for `build_and_install.sh`; measure `1..64` tracks across `44.1..192 kHz` in Logic Pro 11 (`droppedAudioSamples == 0`).
6. **Protocol V2 & Master Remote Telemetry UI (`OD-4`):**
   - Intentionally deferred to Phase 0.4.2 (`TrackFeaturePayloadV2`, `336 B` payload / `352 B` wire).
