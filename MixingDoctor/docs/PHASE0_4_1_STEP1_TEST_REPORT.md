# MIXING DOCTOR — PHASE 0.4.1 STEP 1: TEST & VALIDATION REPORT
## Final Mathematical Correction — Exact Relative Loudness Gating

- **Document ID:** `MD-PHASE-0.4.1-STEP1-TEST-REPORT-FINAL`
- **Revision:** Step 1 Final — Exact Relative Gating
- **Target Scope:** `IntegratedLoudness` (`MixingDoctorDsp`) + Phase 0.3.3 C++ Core Regression Suite + Installer Tests
- **Baseline Preserved:** Phase 0 Step 0.3.3 FINAL (`c0a9423a8ff6865d288861754572b57a58e9fdea`)

---

## 1. Execution Environment

- **OS / Kernel:** `Linux localhost 4.19.0-gvisor x86_64`
- **Compiler:** `g++ (Debian 12.2.0-14+deb12u1) 12.2.0`
- **Release Test Flags:** `-std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror`
- **Sanitizer Flags:** `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Wconversion -Werror`
- **CMake / CTest Availability:** `cmake` and `ctest` are **not installed** in the Linux container; targets were compiled and executed directly via `g++` matching `MixingDoctor/CMakeLists.txt` and `MixingDoctor/tests/CMakeLists.txt`.
- **macOS / JUCE / Logic Pro Status:** AppleClang arm64, JUCE 9.0.6 AUv2 plugin builds, `auval`, and native macOS execution were **not executed** on this Linux container.

---

## 2. Independent Reference Methodology

`MixingDoctor/tests/test_integrated_loudness.cpp` includes an architecturally independent end-to-end reference (`IndependentExactReference`):
- Implements **Direct Form I** K-weighting biquad stages (distinct from production Direct Form II Transposed) and `long double` accumulation across the **exact same raw PCM audio streams and callback chunking** fed to `IntegratedLoudness`.
- Retains every 400 ms block energy in an unbounded `std::vector<double>` and executes exact two-pass ITU-R BS.1770-4 gating.
- Tracks exact equality of `totalBlocks400ms`, `absGatedBlockCount`, and `relGatedBlockCount`, plus `maxObservedDeltaLu` across all valid comparisons.

### Summary Across All Valid Independent Reference Comparisons
- **Total Exact-Reference Comparisons Executed:** **`53`**
- **Block Classification Mismatches (`absGatedBlockCount` or `relGatedBlockCount`):** **`0 / 53`**
- **Maximum Observed Loudness Delta:** **`3.268497e-13 LU`** (Case: `Suite3_Curve_50Hz`)

---

## 3. Step 1 Unit & Adversarial Test Results (`test_integrated_loudness`) — 16 / 16 PASSED

Verified cleanly under both `-O2` and `-fsanitize=address,undefined` (ASan + UBSan) with `md::test::AllocationGuard`:

| Suite | Coverage | Observed Outcome | Status |
|:---|:---|:---|:---|
| 1. Digital Silence | `0.0f` and `-0.0f` stereo for 1.0 s | `SilenceOrBelowGate`, `-inf LUFS`, `0` allocs | **PASS** |
| 2. Empty & Short Input | `0` samples; `399 ms` vs `400 ms` (`19,200` @ 48k) | `NoMeasurementYet` -> `Valid` at sample `19,200` | **PASS** |
| 3. Constant Sines & K-Weighting | `997 Hz` 0 dBFS; `1 kHz` @ `-23 LUFS`; `50/100/5k/10k Hz` | Matches analytical curve (`< 0.03 LU`) & DF1 ref (`<= 3.27e-13 LU`) | **PASS** |
| 4. Deterministic White Noise | Seed `0x4D44303431ULL`; bitwise repeatability & `-6.0206 dB` scaling | Bitwise identical repeats; ref match `< 1e-13 LU` | **PASS** |
| 5. Mono / Stereo / Asymmetric | Stereo `G_L=G_R=1` vs Mono `G=1` vs `17/32` asymmetry | `3.0103 LU` Mono/Stereo delta; exact ref match | **PASS** |
| 6. Absolute Gate Boundary | `-72.0 LUFS`, `-70.2 LUFS` vs `-69.5 LUFS` | `SilenceOrBelowGate` below `-70`, `Valid` above | **PASS** |
| 7. Relative Gate & `LUFS-01` | `10s@-23 + 20s@-40` (`297 -> 297 -> 100`, `I=-23.0643`) | Exact `100` surviving blocks; matches DF1 ref | **PASS** |
| 8. Callback Segmentation | `{1, 16, 32, 64, 128, 256, 512, 1024, 4096}` samples | Bitwise identical across all 9 callback sizes; `0` allocs | **PASS** |
| 9. All 6 Sample Rates | `44100..192000 Hz` (`-23 LUFS`) + `CalibrationInfo` | Exact match across all 6 rates; `maxSupportedDurationSeconds=7200.0` | **PASS** |
| 10. Robustness & Extreme Valid | Denormals; `NaN/+Inf/-Inf`; `memcmp` immutability; `+120, +150, +200 LUFS`; `1e160` overflow | `0` poisoning; `+120/+150/+200 LUFS` exact & `Valid`; `1e160` -> `NumericalError` | **PASS** |
| 11. Config & `CapacityExceeded` | Invalid config; silence `<= -70` excluded; `maxExactBlocks=50` exact vs `51` overflow; `reset()` & `resetDiscontinuity()` | `50` blocks `Valid`; `51` -> `CapacityExceeded` (`-inf LUFS`, `0` allocs); `reset()` restores cleanly (`0` allocs) | **PASS** |
| 12. Dense Frequency Sweep & Poles | 50 log frequencies (`20 Hz..20 kHz`) across 6 sample rates | Max dev $\le 0.0077\text{ dB}$; all poles stable (margins $\ge 0.0382$ / $\ge 0.0012$) | **PASS** |
| 13a. Tight Separation | `1534@-13` + `500@-25.006` + `500@-25.004` | `abs=2531, rel=2032`, Delta = **`8.8818e-15 LU`** | **PASS** |
| 13b. Dense Cluster Threshold Cut | `1534@-13` + `3000` blocks over `[-27.450, -27.350]` (`0.000033 LU` step) | `abs=4531, rel=3329`, Delta = **`7.1054e-15 LU`** | **PASS** |
| 13c. Edge Populations | Single peak, single excluded dip, balanced threshold split | `SinglePeak` `1.4211e-14 LU`, `SingleDip` `1.4211e-14 LU`, `BalancedSplit` **`0.0000e+00 LU`** | **PASS** |
| 13d. Extreme Bimodal Dynamic Range | `+120 LUFS` burst vs `-65 LUFS` bed (`185 dB` spread), forward & reversed | Ref Delta = **`1.4211e-14 LU`**, forward/reverse delta = **`0.0000e+00 LU`** | **PASS** |
| 13e. High-Level Exact Gating | `2048` blks (`+85/+95`), `10001` blks (`+82/+105`), `1000` blks (`+140/+165`) | Deltas: `2.8422e-14`, `1.4211e-14`, `2.8422e-14 LU` | **PASS** |
| 14. Reproducible Random (`0x5EED20260401`) | Uniform (`2000`), Gaussian (`3000`), Bimodal+Silence+TightCluster (`4000`), Skewed (`2500`) | Deltas: `0.0000e+00`, `3.5527e-15`, `0.0000e+00`, `8.8818e-16 LU` | **PASS** |
| 15. Scale & Full Capacity | `1,000`, `10,000`, `50,000`, `72,000` exact blocks, and `72,001` overflow block | `1k..72k` deltas $\le 5.3291\times 10^{-15}\text{ LU}$; `72,001` -> `CapacityExceeded` (`0` allocs, `-inf`) | **PASS** |
| 16. Gate Inequality Boundary | `nextafter` around `-70 LUFS` & `-69.9999 LUFS` | Exact inequality verified | **PASS** |

---

## 4. Phase 0.3.3 Core C++ Regression & Installer Suites — ALL PASSED

- **14 / 14** Phase 0.3.3 C++ core test executables (`-Wall -Wextra -Wpedantic -Wconversion -Werror`) passed with zero failures (`test_protocol_layout`, `test_uuid`, `test_spsc_ring_buffer`, `test_basic_analyzer`, `test_session_registry`, `test_uds_transport`, `test_audio_integrity` [600+600 pass-through, 0 allocs], `test_plugin_runtime`, `test_runtime_lifecycle`, `test_registration_race`, `test_plugin_state_lifecycle`, `test_playhead_snapshot`, `test_uds_lifecycle`, `test_ipc_multiprocess` [+ `sim_track_client`, 64 track processes, 0 dropped samples]).
- **13 / 13** `tests/test_install_step0_3.sh` transactional installer cases (mocked macOS tools) passed + `bash -n` syntax validation passed on all scripts in `scripts/` and `tests/`.

---

## 5. Tests Not Executed in This Environment

1. **Official EBU Tech 3341 / ITU-R BS.1770-4 WAV Bitstreams (`seq-3341-*.wav`):** External reference WAV files are absent from the repository.
2. **CMake / CTest Build Driver (`cmake` / `ctest`):** Not installed in this Linux container; compiled directly with `g++`.
3. **Apple Silicon M1 Pro / macOS / JUCE 9.0.6 / `auval` / Logic Pro 11:** Requires native macOS hardware.
