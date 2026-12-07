# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES & RESERVATIONS REGISTER (REV 3.2)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_2`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 1. Architectural Decisions Preserved Unchanged (`OD-1` .. `OD-6`)

- `OD-1`: `I` + `LRA` (and `M` + `S`) on both `TrackRuntime` and `MasterRuntime`.
- `OD-2`: `I` + `LRA` accumulate ONLY when `playhead.isPlaying && !isBypassed`; `M` + `S` live whenever audio flows.
- `OD-3`: S3 Hybrid spectral architecture (rate-scaled STFT `2048/4096/8192` + decimated 6th-order Butterworth LF bank `25..160 Hz`).
- `OD-4`: `Protocol.hpp` V1 (`112 B`) untouched in Phase 0.4.1; V2 deferred to Phase 0.4.2.
- `OD-5`: Uniform 4x True Peak oversampling across all 6 sample rates (`44.1..192 kHz`).
- `OD-6`: Exact ITU-R BS.1770-4 Tables 1–2 K-weighting @ `48 kHz`; analytical bilinear (Stage 2 `[1,-2,1]`) at `44.1, 88.2, 96, 176.4, 192 kHz`.

---

## 2. Reservations Resolved at Specification Level in REV 3.2

1. **Issue A Resolved (`set -e` & `PIPESTATUS`):**
   - Removed the REV 3.1 bug where `run_logged_stage()` executed `set -e` globally inside the helper before `return "${cmd_rc}"`. Top-level caller exclusively owns `set +e ... RC=$?; set -e`; helper validates `[[ $- != *e* ]]`, captures `pipe_results=( "${PIPESTATUS[@]}" )` atomically, reports `tee` vs stage failures distinctly, and audited all existing scripts (`build_step0_3.sh`, `install_step0_3.sh`, `uninstall_step0_3.sh`). *(Note: documented baseline `install_step0_3.sh:172` `plutil | grep -q` SIGPIPE sensitivity under `pipefail` and `rollback_failed=1` stderr-only reporting without modifying baseline scripts.)*
2. **Issue B Resolved (Playhead Publication Freshness):**
   - Replaced REV 3.1's flawed worker read-time refresh (`lastValidSteadyNs_ = steadyNowNs()`) with **Strategy B + C**: freshness anchored strictly to audio callback `ph.steadyTimestampNs` + monotonic `pubGen`, ensuring unchanged seqlock reads expire reliably after `150 ms`. Expanded lifecycle policy to all 13 scenarios.
3. **Issue C Resolved (Per-Block Audio / Playhead / Bypass Association):**
   - Evaluated 3 architectures across 11 dimensions; selected **Strategy 2 (fixed-size lock-free SPSC `BlockDescriptor` ring `40 B/slot` synchronized with `writePos_`)** + `DspAnalysisEngine::pushSamplesBlock()` boundary-split rules for both `TrackRuntime` and `MasterRuntime`, eliminating cross-block transport/bypass/seek bleed during multi-block worker drains.
4. **Issue D Resolved (LRA Count & RMS Error):**
   - Eliminated REV 3.1's "12 scenarios vs 16 rows" mismatch: explicitly unified **16 unique scenarios (`LRA-01..LRA-16`)** with nearest-rank (`ceil(p*N)-1`) vs linear-interpolation cross-check, reporting **Max Error = `0.0498 LU`** and **RMS Error = `0.0236 LU`**. Retained strict prohibition on EBU conformity claims from histogram alone.
5. **Issue E Resolved (True Peak Table 4):**
   - Preserved `[UNVERIFIED — NOT YET TRANSCRIBED]` status for all 48 ITU-R BS.1770-4 Table 4 coefficients (zero fabricated numbers), specified prototype/phase indexing ($h_p[k]=H[4k+p]$), half-sample `23.5`-tap group delay clarification, direct sample-peak inclusion, discontinuity reset, and 7 mandatory vector categories (`TP-01..TP-07`).
6. **Issue F Resolved (S3 Passband Ripple, Group Delay & `6.11x`):**
   - Verified passband ripple (`LPF <= 0.000185 dB` in `25..160 Hz`; individual BPF maximally flat `0.0000 dB` ripple; composite 9-band crossover ripple `~0.314 dB`), analytical group delay ($\tau_g$: LPF `2.73..3.06 ms`, BPF `109.8 ms` @ `25.12 Hz` to `17.4 ms` @ `158.49 Hz`, combined `112.55 ms` @ `25.12 Hz` and `20.45 ms` @ `158.49 Hz`), exact alias-zone attenuation (`-149.4..-156.5 dB`), verified `6.11x` (`5`-MAC/biquad) LF reduction at `192 kHz`, and preserved the non-IEC 61260 Class 1 disclaimer verbatim.

---

## 3. Remaining Open Technical Reservations (Mandatory Before Implementation Sign-Off / Conformity Claims)

1. **BS.1770-4 Annex 2 Table 4 Coefficients (`[BLOCKER FOR TRUE PEAK COMPLIANCE]`):**
   - Must transcribe the 48 literals verbatim from the official ITU-R BS.1770-4 (10/2015) Table 4 PDF, verify branch DC unity sums (`1.0 ± 1e-6`), and pass all 7 categories + official ITU/EBU True Peak vectors (`TP-01..TP-07`).
2. **Official EBU Tech 3341 / Tech 3342 Test Vectors (`[BLOCKER FOR LUFS/LRA COMPLIANCE]`):**
   - Must execute `seq-3341-*` and `seq-3342-*` across all 6 sample rates before claiming EBU R128 / Tech 3342 conformity.
3. **OD-6 Non-48 kHz High-Frequency Validation (`[OPEN]`):**
   - Must verify analytical bilinear K-weighting across `44.1..192 kHz` up to `20 kHz` in C++ unit tests.
4. **Transient Density Experimental Calibration (`[OPEN — NEEDS CORPUS TUNING]`):**
   - Calibrate `Metric F` thresholds against real multi-track stems (`44.1..192 kHz`).
5. **C++ Implementation, TSan & Wrapper Execution (`[NOT IMPLEMENTED]`):**
   - Implement SPSC `BlockDescriptor` queue, callback-anchored `150 ms` freshness state machine in `TrackRuntime` AND `MasterRuntime` (`isBypassed_` + playhead), `DspAnalysisEngine`, Catch2 unit/TSan suite (`T01..T25`, `T18-01..13`, `LRA-01..16`, `TP-01..07`, `T24a..d`), and execute `SH-01..SH-08` mock harness.
6. **Mandatory Native Apple Silicon macOS & Logic Pro 11 Tests (`[AWAITING HARDWARE VALIDATION]`):**
   - Release `arm64` native build (`build_step0_3.sh` / `install_step0_3.sh`), `auval -v aufx Mdtr MxDr` and `auval -v aufx Mdms MxDr`, Session Groups `1..4`, close/reopen, duplicate track, 2 consecutive projects, bypass toggle, loop wrap, and `1..64` track CPU/RAM benchmarks across `44.1..192 kHz` (`droppedAudioSamples == 0`).
7. **Protocol V2 & Master Telemetry UI (`OD-4`):**
   - Intentionally deferred to Phase 0.4.2 (`TrackFeaturePayloadV2`).
