# MIXING DOCTOR — PHASE 0.4.1 STEP 1: IMPLEMENTATION & DSP SPECIFICATION (CORRECTED)

- **Document ID:** `MD-PHASE-0.4.1-STEP1-IMPL-CORRECTED`
- **Revision:** Step 1 Corrected Audit & Validation
- **Target Scope:** Phase 0.4.1 Step 1 — Standalone ITU-R BS.1770-4 Integrated Loudness (`LUFS-I`) DSP Engine
- **Baseline Preserved:** Phase 0 Step 0.3.3 FINAL (reference commit `c0a9423a8ff6865d288861754572b57a58e9fdea`)
- **Specification Alignment:** Phase 0.4.1 REV 3.10

---

## 1. Pre-Implementation Baseline Audit & Corrective Scope

Before code changes, the Phase 0.3.3 repository baseline was verified:
- `MixingDoctor/CMakeLists.txt`: Defines C++20 static library `MixingDoctorCore` (`core/src/*`, zero JUCE dependency), optional JUCE 9.0.6 AUv2 plugins (`MD_ENABLE_JUCE`, `MD_BUILD_PLUGINS`), and `MD_BUILD_TESTS`.
- `MixingDoctor/core/include/md/` & `MixingDoctor/core/src/`: Host `BasicAnalyzer`, `SpscAudioRingBuffer`, `Protocol.hpp` (IPC V1), `TrackRuntime`, `MasterRuntime`, `SessionRegistry`, `UdsTransport`, `PluginStateController`, `Uuid`.
- `MixingDoctor/plugins/`: `TrackPluginProcessor` (`MxDr` / `Mdtr`) and `MasterPluginProcessor` (`MxDr` / `Mdms`), linking `MixingDoctorCore` + `juce::juce_audio_utils`.
- `MixingDoctor/tests/`: 18 repository files (`TestHarness.hpp` with `MD_ENABLE_ALLOC_HOOK` / `AllocationGuard`, 14 C++ test executables, `sim_track_client`, and `test_install_step0_3.sh`).
- **Module Placement:** `MixingDoctor/plugins/common/dsp/IntegratedLoudness.hpp` and `MixingDoctor/plugins/common/dsp/IntegratedLoudness.cpp`, compiled into standalone static library `MixingDoctorDsp` with zero JUCE dependency and zero modifications to `MixingDoctorCore`, `Protocol.hpp`, or TRACK/MASTER plugin processors.

### Corrective Audit Resolutions
1. **Histogram Domain Clamping Resolution (Defect 1):** The fallback histogram domain is expanded from `[-70.0, +50.0]` to `[-70.0, +80.0] LUFS` (15,000 bins @ `0.01 LU`), eliminating clamping distortion for high-amplitude synthetic or transient signals. Extreme levels $\ge +80.0\text{ LUFS}$ are isolated into dedicated preallocated overflow storage (`highOverflowExact_` 1,024 elements) rather than corrupting upper bin means.
2. **Sub-Bin Boundary Straddling Resolution (Defect 2):** When the relative gate threshold $\Gamma_{\text{rel}}$ falls inside a histogram bin in fallback mode, the bin's contribution is smoothly linearly interpolated ($f = (L_{\text{high}} - \Gamma_{\text{rel}}) / 0.01$), replacing discontinuous all-or-nothing quantization steps with continuous first-order estimation.
3. **Automated K-Weighting Frequency & Pole Audit:** Direct theoretical transfer function evaluation (`evaluateKWeightMagnitudeDb(freqHz)`) and biquad pole analysis (`getStage1PoleInfo()`, `getStage2PoleInfo()`) verify filter stability and $\le 0.0077\text{ dB}$ deviation vs 48 kHz across all 6 sample rates.

---

## 2. Normative Mathematical Specification (ITU-R BS.1770-4)

### 2.1 K-Weighting Filter Cascade (`double` Precision DF2T)
Each channel $c \in \{0, \dots, C-1\}$ passes through an independent cascade of two Direct Form II Transposed IEEE-754 `double` biquads (zero cross-channel state sharing):

1. **Stage 1 (Head-Diffraction High-Shelf, $+3.999843853973347\text{ dB}$):**
   - At $F_s = 48000\text{ Hz}$: uses exact ITU-R BS.1770-4 Table 1 double literals:
     $b_0 = 1.53512485958697$, $b_1 = -2.69169618940638$, $b_2 = 1.19839281085285$, $a_1 = -1.69065929318241$, $a_2 = 0.73248077421585$.
   - Across $44.1\text{ kHz} \dots 192\text{ kHz}$: prewarped bilinear transform from BS.1770-4 prototype ($f_0 = 1681.974450955533\text{ Hz}$, $G = 3.999843853973347\text{ dB}$, $Q = 0.7071752369554196$, $V_b = V_h^{0.4996667741545416}$).
   - **Pole Stability Margin:** Poles are complex conjugates with $|p| \in [0.844154, 0.961830]$, maintaining a strict stability margin $1 - |p| \ge 0.038170$ across all rates.
2. **Stage 2 (RLB 2nd-Order High-Pass Filter):**
   - At $F_s = 48000\text{ Hz}$: uses exact ITU-R BS.1770-4 Table 2 double literals:
     $b = [1.0, -2.0, 1.0]$, $a_1 = -1.99004745483398$, $a_2 = 0.99007225036621$.
   - Across $44.1\text{ kHz} \dots 192\text{ kHz}$: prewarped bilinear transform ($f_0 = 38.13547087602444\text{ Hz}$, $Q = 0.5003270373238773$) with numerator scaled by $g = a_{0,\text{48k}} / a_{0,F_s}$ so the $48\text{ kHz}$ Table 2 passband scaling is preserved across all 6 sample rates ($\le 0.0077\text{ dB}$ max deviation vs $48\text{ kHz}$ across $50\text{ Hz} \dots 20\text{ kHz}$).
   - **Pole Stability Margin:** Poles are complex conjugates with $|p| \in [0.994585, 0.998754]$, maintaining a strict stability margin $1 - |p| \ge 0.001246$ across all rates.

### 2.2 Calibration Range & Extended High-Frequency Disclosure
- **Validated Audio Band:** `[20 Hz .. 20,000 Hz]` (up to `min(20000.0, 0.5 * sampleRate)`).
- **20–40 kHz Limitation (`REV 3.10` Open Issue):** ITU-R BS.1770-4 specifies normative coefficients only at `48 kHz` (`<= 24 kHz` Nyquist). For `88.2 / 96 / 176.4 / 192 kHz`, `LoudnessCalibrationInfo::highFrequencyExtendedCalibrated` explicitly reports `false` (`hasExtendedHighFrequencyRange == true`) rather than claiming unverified ultrasonic compliance.

### 2.3 Channel Configuration & Weighting
- Supported layouts: **Mono (`1` channel, $G_0 = 1.0$)** and **Stereo (`2` channels, $G_L = 1.0, G_R = 1.0$)**.
- Unsupported sample rates or channel counts enter `MeasurementStatus::InvalidConfiguration`.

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

## 3. Dual Storage Architecture: Bounded Exact & Hardened Fallback

1. **Exact Storage Mode ($N \le \text{maxExactBlocks}$, default $72,000$ blocks = $2.0$ hours):**
   - $100\%$ exact double precision storage of every gating block energy $z_j$.
   - Bit-for-bit ITU-R BS.1770-4 compliance with zero approximation, zero binning error, and zero quantization.
2. **Hardened Fallback Histogram Mode ($N > \text{maxExactBlocks}$):**
   - **Range:** `[-70.0, +80.0] LUFS` across $15,000$ bins at $0.01\text{ LU}$ width.
   - **Sub-Bin Linear Interpolation:** When $\Gamma_{\text{rel}}$ falls inside bin $b$, the fraction $f = \frac{L_{\text{high}} - \Gamma_{\text{rel}}}{0.01} \in [0.0, 1.0]$ scales the bin's energy and count, eliminating boundary straddling step errors.
   - **High Overflow Storage:** Extreme blocks $\ge +80.0\text{ LUFS}$ are stored in a preallocated $1,024$-element array `highOverflowExact_` and dedicated accumulator, preventing distortion of bounded bins.
3. **Zero Heap Allocations on Audio / DSP Paths:**
   - All memory is preallocated during `prepare()`.
   - `processBlock()`, `reset()`, `resetDiscontinuity()`, `getResult()`, and `getIntegratedLoudness()` perform **zero allocations**.
4. **Memory Footprint:**
   - Inline object: $\approx 480\text{ B}$
   - `exactBlocks_` ($72,000 \times 8\text{ B}$): $576,000\text{ B}$
   - `histEnergySum_` ($15,000 \times 8\text{ B}$): $120,000\text{ B}$
   - `histCount_` ($15,000 \times 8\text{ B}$): $120,000\text{ B}$
   - `highOverflowExact_` ($1,024 \times 8\text{ B}$): $8,192\text{ B}$
   - **Total per instance:** **$824,680\text{ B}$** ($\approx 805.35\text{ KiB}$ / $0.786\text{ MiB}$)
   - **65 Instances (64 TRACK + 1 MASTER):** **$53,604,200\text{ B}$** ($\approx 51.12\text{ MiB}$)

---

## 4. Implementation Status Matrix

| Aspect | Status | Notes |
|:---|:---|:---|
| Standalone DSP engine (`IntegratedLoudness`) | **Implemented & Hardened** | Pure C++20 in `MixingDoctor/plugins/common/dsp/` |
| Static library & unit tests / benchmark | **Compiled** | `g++ 12.2.0 -std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror` (Linux x86_64) |
| Unit tests (12 suites) & 14 Phase 0.3.3 core tests | **Tested & Validated** | All 12 Step 1 suites + all 14 Phase 0.3.3 core tests passed (`0` failures) |
| Performance benchmark | **Benchmarked** | Host Linux x86_64 container; isolated worker-thread `getResult()` percentiles measured |
| Official EBU/ITU bitstream WAV validation | **Not yet validated** | External WAV bitstreams absent from workspace; analytical vectors passed |
| TRACK / MASTER plugin runtime wiring | **Not yet integrated** | Scheduled for Step 2; Phase 0.3.3 plugin binaries & IPC V1 preserved untouched |
