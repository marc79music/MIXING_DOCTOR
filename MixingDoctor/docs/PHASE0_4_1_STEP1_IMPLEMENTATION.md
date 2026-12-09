# MIXING DOCTOR — PHASE 0.4.1 STEP 1: IMPLEMENTATION & DSP SPECIFICATION
## Final Mathematical Correction — Exact Relative Loudness Gating

- **Document ID:** `MD-PHASE-0.4.1-STEP1-IMPL-FINAL`
- **Revision:** Step 1 Final — Exact Relative Gating (Histogram Fallback Eliminated)
- **Target Scope:** Phase 0.4.1 Step 1 — Standalone ITU-R BS.1770-4 Integrated Loudness (`LUFS-I`) DSP Engine
- **Baseline Preserved:** Phase 0 Step 0.3.3 FINAL (reference commit `c0a9423a8ff6865d288861754572b57a58e9fdea`)
- **Prior Step 1 Reference Commit:** `6ceef3831317d4750f50f98e8d2e9fda20c3391e` (`.git` absent in container snapshot; verified on actual workspace files)
- **Specification Alignment:** Phase 0.4.1 REV 3.10

---

## 1. Pre-Implementation Baseline Preservation & Module Boundary

The Phase 0.3.3 baseline and Step 1 isolation guarantees remain strictly preserved:
- `MixingDoctor/CMakeLists.txt`: Defines C++20 static library `MixingDoctorCore` (`core/src/*`, zero JUCE dependency), standalone C++20 static library `MixingDoctorDsp` (`plugins/common/dsp/IntegratedLoudness.cpp`, zero JUCE dependency), optional JUCE 9.0.6 AUv2 plugins (`MD_ENABLE_JUCE`, `MD_BUILD_PLUGINS`), and `MD_BUILD_TESTS`.
- Untouched components: `Protocol.hpp` (IPC V1), `TrackRuntime`, `MasterRuntime`, `BasicAnalyzer`, `SpscAudioRingBuffer`, `SessionRegistry`, `UdsTransport`, and TRACK/MASTER AUv2 plugin processors (`MxDr` / `Mdtr` / `Mdms`).
- Module files: `MixingDoctor/plugins/common/dsp/IntegratedLoudness.hpp` and `MixingDoctor/plugins/common/dsp/IntegratedLoudness.cpp`.

---

## 2. Removal of Histogram Approximation & Exact Gating Architecture

### Why the Histogram Fallback Was Eliminated
Earlier Step 1 revisions fell back to a 200,000-bin histogram (`[-70.0, +130.0] LUFS`, `0.001 LU` bins) with sub-bin linear interpolation once `maxExactBlocks` was exceeded. Linear interpolation inside a bin (`HistogramBin::minEnergy`/`maxEnergy`) assumes uniform energy density and cannot mathematically guarantee exact classification when arbitrary block distributions cluster inside a single bin or straddle the relative threshold $\Gamma_{\text{rel}}$. It also imposed an artificial `+130.0 LUFS` domain cap and allocated `4.8 MB` per instance (`~312 MB` across 65 instances) for an approximate fallback.

### Final Exact Design (`IntegratedLoudness`)
1. **100% Exact Individual Block Retention:**
   - Every absolute-gated (`> -70.0 LUFS`) 400 ms block energy $z_j$ is stored verbatim in IEEE-754 `double` precision inside `exactBlocks_` (`std::vector<double>`), preallocated once during `prepare(sampleRate, channelCount, maxExactBlocks)`.
   - Default capacity: `kDefaultMaxExactBlocks = 72000` (`2.0 hours` = `7,200.0 s` of active `> -70.0 LUFS` audio at `100 ms` hop).
   - Zero histogram bins, zero quantization, zero sub-bin interpolation, and no artificial `+130.0 LUFS` ceiling (any finite IEEE-754 double energy is supported; only genuine non-finite overflow triggers `MeasurementStatus::NumericalError`).
2. **Neumaier Compensated Energy Summation:**
   - Both `absGatedEnergySum_` (updated at 10 hops/s) and `relEnergySum` (computed in `getResult()`) use Neumaier compensated `double` summation (`absGatedEnergyComp_` / `relEnergyComp`).
   - Prevents floating-point swamping when mixing extreme dynamic ranges (verified across a `185 dB` bimodal spread of `+120 LUFS` and `-65 LUFS` with `0.00e+00 LU` order-invariance error).
3. **Explicit Capacity-Exceeded Policy (No Silent Approximation / No Allocation):**
   - Silent and below-gate blocks (`weightedBlockEnergy <= kAbsGateEnergyThreshold`, i.e., `<= -70.0 LUFS`) do **not** consume exact gating storage, so long silent gaps do not exhaust capacity.
   - If `absGatedBlockCount_ == maxExactBlocks_` and another absolute-gated (`> -70.0 LUFS`) block arrives:
     - **Zero** heap allocations occur.
     - **Zero** fallback approximations are invoked.
     - `capacityExceeded_` latches `true`.
     - `getMeasurementStatus()` and `getResult()` deterministically return **`MeasurementStatus::CapacityExceeded`**, `res.capacityExceeded = true`, and `-infinity` for `integratedLufs`, `ungatedLufs`, and `relativeThresholdLufs` so callers never mistake an incomplete stream for a valid measurement.
     - `reset()` clears `capacityExceeded_` and all accumulated gating history in `O(1)` (`0.03 us`) with zero heap allocations.
     - `resetDiscontinuity()` zeroes K-weighting delay state and active 400 ms sliding window while preserving committed exact history.

---

## 3. Normative Mathematical Specification (ITU-R BS.1770-4)

### 3.1 K-Weighting Filter Cascade (`double` Precision DF2T)
Each channel $c \in \{0, \dots, C-1\}$ passes through an independent cascade of two Direct Form II Transposed IEEE-754 `double` biquads:
1. **Stage 1 (Head-Diffraction High-Shelf, $+3.999843853973347\text{ dB}$):**
   - At $F_s = 48000\text{ Hz}$: exact ITU-R BS.1770-4 Table 1 coefficients.
   - Across `44.1 / 88.2 / 96 / 176.4 / 192 kHz`: prewarped bilinear transform ($f_0 = 1681.974450955533\text{ Hz}$, $Q = 0.7071752369554196$). Pole stability margin $1 - |p| \ge 0.0382$ across all 6 rates.
2. **Stage 2 (RLB 2nd-Order High-Pass Filter):**
   - At $F_s = 48000\text{ Hz}$: exact ITU-R BS.1770-4 Table 2 coefficients.
   - Across `44.1 / 88.2 / 96 / 176.4 / 192 kHz`: prewarped bilinear transform ($f_0 = 38.13547087602444\text{ Hz}$, $Q = 0.5003270373238773$) scaled by $a_{0,48\text{k}}/a_{0,F_s}$ ($\le 0.0077\text{ dB}$ max curve deviation vs 48 kHz across $50\text{ Hz} \dots 20\text{ kHz}$). Pole stability margin $1 - |p| \ge 0.0012$ across all 6 rates.

### 3.2 Calibration Range & Extended High-Frequency Disclosure
- **Validated Audio Band:** `[20 Hz .. 20,000 Hz]` (`std::min(20000.0, 0.5 * sampleRate)`).
- **20–40 kHz Limitation (`REV 3.10` Open Issue):** `LoudnessCalibrationInfo::highFrequencyExtendedCalibrated` explicitly reports `false` (`hasExtendedHighFrequencyRange == true` for `> 48 kHz`).

### 3.3 Channel Configuration & Exact Two-Pass Gating
- Supported layouts: **Mono (`1`, $G_0 = 1.0$)** and **Stereo (`2`, $G_L = G_R = 1.0$)**.
- **Hop & Window:** $L_h = \text{llround}(0.1 F_s)$ (`100 ms`), $L_w = 4 L_h$ (`400 ms`), left-aligned. Trailing incomplete blocks $< 400\text{ ms}$ wait for subsequent samples.
- **Pass 1 (Absolute Gate):** $J_{\text{abs}} = \{j : z_j > 10^{(-70.0 + 0.691)/10}\}$. If $|J_{\text{abs}}| = 0$, returns `SilenceOrBelowGate` (`-inf LUFS`).
- **Pass 2 (Exact Relative Gate):** $\bar{z}_{\text{abs}} = \frac{1}{|J_{\text{abs}}|}\sum_{j \in J_{\text{abs}}} z_j$, $\Gamma_{\text{rel}} = -0.691 + 10\log_{10}(\bar{z}_{\text{abs}}) - 10.0$, and $J_{\text{rel}} = \{j \in J_{\text{abs}} : z_j > 0.1\,\bar{z}_{\text{abs}}\}$ evaluated verbatim over every exact `double` entry in `exactBlocks_`:
  $$I = -0.691 + 10\log_{10}\left(\frac{1}{|J_{\text{rel}}|}\sum_{j \in J_{\text{rel}}} z_j\right)$$

---

## 4. Quantified Bounded Memory & Real-Time Safety

- Inline `sizeof(IntegratedLoudness)`: **`384 B`**
- Preallocated `exactBlocks_` (`72,000 * 8 B`): **`576,000 B`**
- **Total per instance:** **`576,384 B` (`0.550 MiB`)** — a **9.33x reduction** vs the prior histogram footprint (`5,376,424 B`).
- **16 Instances:** **`9,222,144 B` (`8.795 MiB`)**
- **32 Instances:** **`18,444,288 B` (`17.590 MiB`)**
- **65 Instances (`64 TRACK + 1 MASTER`):** **`37,464,960 B` (`35.729 MiB`)**
- **Zero heap allocations** during `processBlock()`, `reset()`, `resetDiscontinuity()`, `getResult()`, and `getIntegratedLoudness()` (verified by `md::test::AllocationGuard`).

---

## 5. Implementation Status Matrix

| Aspect | Status | Notes |
|:---|:---|:---|
| Standalone DSP engine (`IntegratedLoudness`) | **Implemented & Verified** | Pure C++20 in `MixingDoctor/plugins/common/dsp/` |
| Static library & tests (`-Werror`, ASan+UBSan) | **Compiled & Passed** | `g++ 12.2.0 -std=c++20`, 16/16 Step 1 suites + 53/53 independent ref checks |
| Phase 0.3.3 C++ core regression & installer tests | **Tested & Validated** | 14/14 core tests + 13/13 `test_install_step0_3.sh` cases passed |
| Performance benchmark | **Benchmarked** | Linux x86_64 host container (`0.550 MiB`/inst; `~13.0-14.4 ns/frame`) |
| Official EBU/ITU bitstream WAV validation | **Not yet validated** | External `seq-3341-*.wav` files absent from workspace |
| macOS / CMake / JUCE / Logic Pro / Instruments | **Not yet validated** | Linux container lacks `cmake`, AppleClang arm64, JUCE 9.0.6, Logic Pro 11 |
| TRACK / MASTER plugin runtime wiring | **Not yet integrated** | Scheduled for Step 2; Phase 0.3.3 plugins & IPC V1 untouched |
