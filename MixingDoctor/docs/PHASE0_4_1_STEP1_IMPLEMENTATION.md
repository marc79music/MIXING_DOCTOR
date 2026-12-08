# MIXING DOCTOR — PHASE 0.4.1 STEP 1: IMPLEMENTATION & DSP SPECIFICATION

- **Document ID:** `MD-PHASE-0.4.1-STEP1-IMPL`
- **Target Scope:** Phase 0.4.1 Step 1 — Standalone ITU-R BS.1770-4 Integrated Loudness (`LUFS-I`) DSP Engine
- **Baseline Preserved:** Phase 0 Step 0.3.3 FINAL (reference commit `c0a9423a8ff6865d288861754572b57a58e9fdea`)
- **Specification Alignment:** Phase 0.4.1 REV 3.10

---

## 1. Pre-Implementation Baseline Audit Summary

Before writing code, the Phase 0.3.3 repository structure was inspected:
- `MixingDoctor/CMakeLists.txt`: Defines C++20 static library `MixingDoctorCore` (`core/src/*`, zero JUCE dependency), optional JUCE 9.0.6 AUv2 plugins (`MD_ENABLE_JUCE`, `MD_BUILD_PLUGINS`), and `MD_BUILD_TESTS`.
- `MixingDoctor/core/include/md/` & `MixingDoctor/core/src/`: Host `BasicAnalyzer`, `SpscAudioRingBuffer`, `Protocol.hpp` (IPC V1), `TrackRuntime`, `MasterRuntime`, `SessionRegistry`, `UdsTransport`, `PluginStateController`, `Uuid`.
- `MixingDoctor/plugins/`: `TrackPluginProcessor` (`MxDr` / `Mdtr`) and `MasterPluginProcessor` (`MxDr` / `Mdms`), linking `MixingDoctorCore` + `juce::juce_audio_utils`.
- `MixingDoctor/tests/`: 18 repository files (`TestHarness.hpp` with `MD_ENABLE_ALLOC_HOOK` / `AllocationGuard`, 14 C++ test executables, `sim_track_client`, and `test_install_step0_3.sh`).
- **Safest Module Placement:** `MixingDoctor/plugins/common/dsp/IntegratedLoudness.hpp` and `MixingDoctor/plugins/common/dsp/IntegratedLoudness.cpp`, compiled into a standalone C++20 static library `MixingDoctorDsp` with zero JUCE dependency and zero modifications to `MixingDoctorCore`, `Protocol.hpp`, or TRACK/MASTER plugin processors.

### Files Inspected, Created, and Modified
- **Created:**
  - `MixingDoctor/plugins/common/dsp/IntegratedLoudness.hpp`
  - `MixingDoctor/plugins/common/dsp/IntegratedLoudness.cpp`
  - `MixingDoctor/tests/test_integrated_loudness.cpp`
  - `MixingDoctor/tests/bench_integrated_loudness.cpp`
  - `MixingDoctor/docs/PHASE0_4_1_STEP1_IMPLEMENTATION.md`
  - `MixingDoctor/docs/PHASE0_4_1_STEP1_TEST_REPORT.md`
  - `MixingDoctor/docs/PHASE0_4_1_STEP1_PERFORMANCE_REPORT.md`
  - `MixingDoctor/docs/PHASE0_4_1_STEP1_STEP2_INTEGRATION_PLAN.md`
- **Modified:**
  - `MixingDoctor/CMakeLists.txt` (added `MixingDoctorDsp` static library target)
  - `MixingDoctor/tests/CMakeLists.txt` (added `test_integrated_loudness` and `bench_integrated_loudness`)
- **Unmodified (100% Preserved):** All Phase 0.3.3 C++ headers/sources in `core/` and `plugins/track/`, `plugins/master/`, `plugins/common/MixingDoctorPluginUtils.hpp`, `MixingDoctorUi.hpp`, `Protocol.hpp`, and all shell scripts.

---

## 2. Normative Mathematical Specification (ITU-R BS.1770-4)

### 2.1 K-Weighting Filter Cascade (`double` Precision DF2T)
Each channel $c \in \{0, \dots, C-1\}$ passes through an independent cascade of two Direct Form II Transposed IEEE-754 `double` biquads (zero cross-channel state sharing):

1. **Stage 1 (Head-Diffraction High-Shelf, $+3.999843853973347\text{ dB}$):**
   - At $F_s = 48000\text{ Hz}$: uses exact ITU-R BS.1770-4 Table 1 double literals:
     $b_0 = 1.53512485958697$, $b_1 = -2.69169618940638$, $b_2 = 1.19839281085285$, $a_1 = -1.69065929318241$, $a_2 = 0.73248077421585$.
   - Across $44.1\text{ kHz} \dots 192\text{ kHz}$: prewarped bilinear transform from BS.1770-4 prototype ($f_0 = 1681.974450955533\text{ Hz}$, $G = 3.999843853973347\text{ dB}$, $Q = 0.7071752369554196$, $V_b = V_h^{0.4996667741545416}$).
2. **Stage 2 (RLB 2nd-Order High-Pass Filter):**
   - At $F_s = 48000\text{ Hz}$: uses exact ITU-R BS.1770-4 Table 2 double literals:
     $b = [1.0, -2.0, 1.0]$, $a_1 = -1.99004745483398$, $a_2 = 0.99007225036621$.
   - Across $44.1\text{ kHz} \dots 192\text{ kHz}$: prewarped bilinear transform ($f_0 = 38.13547087602444\text{ Hz}$, $Q = 0.5003270373238773$) with numerator scaled by $g = a_{0,\text{48k}} / a_{0,F_s}$ so the $48\text{ kHz}$ Table 2 passband scaling is preserved across all 6 sample rates (`<= 0.0077 dB` max deviation vs $48\text{ kHz}$ across `50 Hz..20 kHz`).

### 2.2 Calibration Range & Extended High-Frequency Disclosure
- **Validated Audio Band:** `[20 Hz .. 20,000 Hz]` (up to `min(20000.0, 0.5 * sampleRate)`).
- **20–40 kHz Limitation (`REV 3.10` Open Issue):** ITU-R BS.1770-4 specifies normative coefficients only at `48 kHz` (`<= 24 kHz` Nyquist). For `88.2 / 96 / 176.4 / 192 kHz`, `LoudnessCalibrationInfo::highFrequencyExtendedCalibrated` explicitly reports `false` (`hasExtendedHighFrequencyRange == true`) rather than claiming unverified ultrasonic compliance.

### 2.3 Channel Configuration & Weighting
- Supported layouts: **Mono (`1` channel, $G_0 = 1.0$)** and **Stereo (`2` channels, $G_L = 1.0, G_R = 1.0$)**.
- Unsupported sample rates (outside `{44100, 48000, 88200, 96000, 176400, 192000}`) or unsupported/mismatched channel counts enter `MeasurementStatus::InvalidConfiguration` rather than silently defaulting to 48 kHz stereo.

### 2.4 Block Energy, Hop, and Two-Pass Gating
1. **100 ms Sub-Blocks & 400 ms Gating Blocks:**
   - Hop $L_h = \text{llround}(0.1 F_s)$ samples; gating block $L_w = 4 L_h$ samples (`400 ms`), left-aligned $[j L_h, j L_h + L_w)$.
   - Trailing incomplete blocks shorter than `400 ms` are excluded from completed block counts until completed by subsequent samples.
2. **Block Energy & Loudness:**
   $$z_j = \sum_{c=0}^{C-1} G_c \left(\frac{1}{4}\sum_{m=0}^{3} \text{mean\_sq}_{j+m, c}\right), \qquad l_j = -0.691 + 10\log_{10}(z_j)$$
3. **Absolute Gate (`-70.0 LUFS`):**
   Retains $J_{\text{abs}} = \{j : z_j > 10^{(-70.0 + 0.691)/10}\}$. If $|J_{\text{abs}}| = 0$, returns `MeasurementStatus::SilenceOrBelowGate` and $-\infty\text{ LUFS}$.
4. **Ungated Loudness & Relative Threshold (`-10.0 LU`):**
   $$\bar{z}_{\text{abs}} = \frac{1}{|J_{\text{abs}}|}\sum_{j \in J_{\text{abs}}} z_j, \qquad \Gamma_{\text{rel}} = -0.691 + 10\log_{10}(\bar{z}_{\text{abs}}) - 10.0$$
5. **Relative Gate & Final Integrated Loudness:**
   In energy domain, $l_j > \Gamma_{\text{rel}} \iff z_j > 0.1\,\bar{z}_{\text{abs}}$.
   $$I = -0.691 + 10\log_{10}\left(\frac{1}{|J_{\text{rel}}|}\sum_{j \in J_{\text{rel}}} z_j\right)$$

---

## 3. Bounded Preallocated Storage & Numerical Sanitization

- **All Allocations in `prepare()` Only (`768,432 B` default):**
  - `exactBlocks_`: `72,000` `double` slots (`576,000 B` = exact BS.1770-4 energy storage for 2 full hours of `> -70 LUFS` audio).
  - `histEnergySum_` + `histCount_`: `12,000` bins over `[-70.0, +50.0] LUFS` at `0.01 LU` width (`192,000 B`), storing exact per-bin energy sums so continuous streams exceeding `maxExactBlocks` switch seamlessly to `< 0.01 LU` bounded-memory operation with zero `processBlock()` allocations.
  - Scalar/object state + 4-slot 100 ms ring + 2x2 DF2T biquads = `432 B`.
- **Non-Finite Sanitization Policy:** Non-finite inputs (`NaN`, `+Inf`, `-Inf`) are counted (`nonFiniteSampleCount`) and replaced with `0.0` before K-weighting so filter delay lines cannot be poisoned. Extreme finite overflows (`!std::isfinite(y*y)`) trip `MeasurementStatus::NumericalError` and zero active filter states cleanly.
- **Discontinuity Support (`resetDiscontinuity()`):** Implements REV 3.10 Strategy A by zeroing K-weighting delay lines, active 100 ms sub-block accumulator, and 4-slot 400 ms ring while preserving committed programme-long gating history.

---

## 4. Implementation Status Matrix (Six Distinct Statuses)

| Aspect | Status | Notes |
|:---|:---|:---|
| Standalone DSP engine (`IntegratedLoudness`) | **Implemented** | Pure C++20 in `MixingDoctor/plugins/common/dsp/` |
| Static library & unit tests / benchmark | **Compiled** | `g++ 12.2.0 -std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror` (Linux x86_64) |
| Unit tests & 14 Phase 0.3.3 core tests | **Tested** | 15/15 C++ test executables passed (`0` failures, `0` RT/DSP allocations) |
| Performance benchmark | **Benchmarked** | Executed on host Linux x86_64 AMD CPU (NOT Apple M1 Pro) |
| Official EBU/ITU bitstream WAV validation | **Not yet validated** | Official WAV bitstreams absent from workspace; analytical BS.1770-4 vectors passed |
| TRACK / MASTER plugin runtime wiring | **Not yet integrated** | Scheduled for Step 2; Phase 0.3.3 plugin binaries & IPC V1 preserved untouched |
