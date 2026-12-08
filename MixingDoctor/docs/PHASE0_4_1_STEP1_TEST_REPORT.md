# MIXING DOCTOR — PHASE 0.4.1 STEP 1: TEST & VALIDATION REPORT

- **Document ID:** `MD-PHASE-0.4.1-STEP1-TEST-REPORT`
- **Target Scope:** `IntegratedLoudness` (`MixingDoctorDsp`) + Phase 0.3.3 C++ Core Regression Suite

---

## 1. Execution Environment

- **OS / Kernel:** `Linux localhost 4.19.0-gvisor x86_64`
- **Compiler:** `g++ (Debian 12.2.0-14+deb12u1) 12.2.0`
- **Flags:** `-std=c++20 -O2 -Wall -Wextra -Wpedantic -Wconversion -Werror -pthread`
- **CMake / CTest Availability:** `cmake` and `ctest` are **not installed** in the Linux container; targets were compiled and run directly via `g++` using the exact target sources and warning flags defined in `MixingDoctor/CMakeLists.txt` and `MixingDoctor/tests/CMakeLists.txt`.
- **macOS / JUCE / Logic Pro Status:** AppleClang arm64, JUCE 9.0.6 AUv2 plugin builds, `auval`, and `tests/test_install_step0_3.sh` runtime execution were **not executed** on this Linux container (`bash -n` syntax check passed on all scripts).

---

## 2. New Step 1 Unit Tests (`test_integrated_loudness`) — EXECUTED & PASSED

Source: `MixingDoctor/tests/test_integrated_loudness.cpp` (with `#define MD_ENABLE_ALLOC_HOOK` and `md::test::AllocationGuard`).

| Test Group | Coverage | Reference Truth Origin | Observed Outcome |
|:---|:---|:---|:---|
| 1. Digital Silence | `0.0f` and `-0.0f` stereo for 1.0 s | Normative BS.1770-4 (`< -70 LUFS` -> `-inf`) | **PASS** (`SilenceOrBelowGate`, `-inf`, `0` allocs) |
| 2. Empty & Short Input | `0` samples; `399 ms` vs exact `400 ms` (`19,200` @ 48k) | Normative BS.1770-4 left-aligned `400 ms` rule | **PASS** (`NoMeasurementYet` -> `Valid` at sample `19,200`) |
| 3. Constant Sines & K-Weighting | `997 Hz` 0 dBFS stereo; `1 kHz` @ `-23 LUFS`; `50/100/5k/10k Hz` curve | Analytically evaluated from BS.1770-4 Tables 1 & 2 transfer functions | **PASS** (`997 Hz = +0.000014 LUFS`, `1 kHz = -23.000 LUFS`, curve within `0.03 LU`) |
| 4. Deterministic White Noise | Seed `0x4D44303431ULL`; repeatability & `-6.0206 dB` scaling | Independently generated (`mt19937_64`) + analytical amplitude scaling | **PASS** (`< 1e-12 LU` repeat, `-6.0206 LU` scale delta `< 1e-4 LU`) |
| 5. Mono / Stereo / Asymmetric | Stereo `G_L=G_R=1` vs Mono `G=1` vs `17/32` L/R asymmetry | Normative BS.1770-4 channel weights & analytical power sum | **PASS** (`3.0103 LU` Mono/Stereo delta; asymmetric `< 1e-4 LU`) |
| 6. Absolute Gate Boundary | `-72.0 LUFS`, `-70.2 LUFS` vs `-69.5 LUFS` | Normative `-70.0 LUFS` threshold | **PASS** (`SilenceOrBelowGate` below `-70`, `Valid` above) |
| 7. Relative Gate & `LUFS-01` | `10s@-23 + 20s@-40` (`LUFS-01`); `-20 / -26` two-level energy mean | REV 3.10 analytical derivation (`-23.0643 LUFS`, `J_rel = 100`) & energy sum | **PASS** (`297 -> 297 -> 100`, `I = -23.0643`, `< 0.01 LU`) |
| 8. Callback Segmentation | `{1, 16, 32, 64, 128, 256, 512, 1024, 4096}` samples, 6s stereo | Bit-exact invariance across all 9 callback sizes (`0` allocs) | **PASS** (`< 1e-12 LU` deviation across all 9 block sizes) |
| 9. All 6 Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000 Hz` (`-23 LUFS` 997 Hz) + `CalibrationInfo` | Prewarped bilinear match to 48 kHz + explicit `highFrequencyExtendedCalibrated=false` | **PASS** (`< 0.01 LU` across all 6 rates; `27` blocks each) |
| 10. Robustness & Sanitization | Denormals; `NaN/+Inf/-Inf`; `std::memcmp` immutability; `1e6` large finite; `1e160` double overflow | Analytical scaling (`+120 dB`), zero-contamination policy, IEEE-754 bounds | **PASS** (`0` filter poisoning, `nonFiniteSampleCount=3`, `NumericalError` clean) |
| 11. Config, Discontinuity & Long Stream | Invalid SR/Ch, mismatch, Mono<->Stereo re-prepare, `maxExactBlocks=50` overflow (`15 s` stream), `resetDiscontinuity` | Analytical steady-state (`-18.5 LUFS`) & Strategy A preservation | **PASS** (`usingHistogramFallback=true` `< 0.01 LU`, `0` allocs) |

---

## 3. Existing Phase 0.3.3 C++ Regression Suite — 14 / 14 PASSED

All 14 existing C++ test executables compiled without warning (`-Werror`) and passed:
- `test_protocol_layout` — **PASS**
- `test_uuid` — **PASS**
- `test_spsc_ring_buffer` — **PASS**
- `test_basic_analyzer` — **PASS**
- `test_session_registry` — **PASS**
- `test_uds_transport` — **PASS**
- `test_audio_integrity` — **PASS** (`600` TrackRuntime + `600` MasterRuntime pass-through combinations, `0` allocs)
- `test_plugin_runtime` — **PASS**
- `test_runtime_lifecycle` — **PASS**
- `test_registration_race` — **PASS**
- `test_plugin_state_lifecycle` — **PASS**
- `test_playhead_snapshot` — **PASS**
- `test_uds_lifecycle` — **PASS**
- `test_ipc_multiprocess` (+ `sim_track_client`) — **PASS** (`64` track processes, `0` dropped audio samples)

---

## 4. Tests Not Executed in This Environment & Reasons

1. **Official EBU Tech 3341 / ITU-R BS.1770-4 WAV Bitstreams (`seq-3341-*.wav`):** Files are not present in the repository; therefore official external bitstream compliance remains **pending**, and no official compliance claim is made.
2. **CMake / CTest Driver (`cmake --build` / `ctest`):** `cmake` is not installed in the Linux execution container; CMake files were updated and must be verified on the user's macOS build host.
3. **macOS Apple Silicon AUv2 Plugin Targets (`MixingDoctorTrack`, `MixingDoctorMaster`), `auval`, and `tests/test_install_step0_3.sh`:** Require macOS, Xcode/AppleClang arm64, JUCE 9.0.6, AudioComponentRegistrar, and Logic Pro 11.
4. **High-Frequency K-Weighting Validation (`20–40 kHz`):** Uncalibrated in BS.1770-4; explicitly exposed via `LoudnessCalibrationInfo::highFrequencyExtendedCalibrated == false`.
