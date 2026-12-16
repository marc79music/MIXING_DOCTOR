# MIXING DOCTOR — Phase 0.4.1 Step 3: True Peak (`dBTP`) Implementation & Integration

## 1. Architecture Overview
- **DSP Engine:** `md::dsp::TruePeak` (`plugins/common/dsp/TruePeak.hpp`, `plugins/common/dsp/TruePeak.cpp`), registered in `MixingDoctorDsp`. Pure C++20, zero JUCE/OS dependencies, `472 B` fixed footprint, zero heap allocations across `prepare()`, `reset()`, `resetDiscontinuity()`, `processBlock()`, and `getResult()`.
- **Worker-Thread Host Adapter:** `md::TruePeakAnalysisHost` (`core/include/md/TruePeakTelemetry.hpp`) serialized strictly on the existing `TrackRuntime` / `MasterRuntime` worker thread under `dspMutex_` alongside `md::LoudnessAnalysisHost`.
- **No Separate Audio/Worker Queue or IPC Changes:** Reuses the existing lock-free planar `SpscAudioRingBuffer` framed-block transport; leaves `Protocol.hpp` (`V1` structs `16/120/104/112/48/32 B`) untouched; MASTER computes Stereo Out True Peak exclusively from its own incoming audio bus.

## 2. Standard & Filter Verification (ITU-R BS.1770-4 Annex 2 Table 4)
- **Filter Structure:** 48-tap even-length linear-phase parks-McClellan prototype decomposed into `4` polyphase branches (`12` taps/phase, `48` MAC/sample/channel = `18.432 M MAC/s` @ `192 kHz` stereo).
- **Exact Coefficients:** All 48 coefficients are exact multiples of `2^-13` (`1/8192`) matching ITU-R BS.1770-4 Annex 2 Table 4 verbatim (`Phase 3 = reverse(Phase 0)`, `Phase 2 = reverse(Phase 1)`).
- **Raw Sample Envelope Guard:** Each channel tracks `std::max({|x[n]|, |y0|, |y1|, |y2|, |y3|})`, ensuring True Peak never drops below raw digital Sample Peak on single-sample impulses (`-0.2452 dBTP` -> `0.0000 dBTP`) or near-Nyquist `20 kHz @ 44.1 kHz` while preserving exact ITU-R BS.1770-4 overshoot behavior (`+3.0929 dB` on `Fs/4` 45° sine and `{+1, +1, -1, -1}`).
- **Supported Formats:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`, Mono (`1`) and Stereo (`2`) channels.

## 3. Transport Precision Quantification (`float32` SPSC vs `double`)
- Quantization noise from existing `float32` planar `SpscAudioRingBuffer` transport (with internal `TruePeak` convolution and maxima accumulation running strictly in `double`) was measured across `0 dBFS`, `-1 dBFS`, `-18 dBFS`, `-60 dBFS`, `-90 dBFS`, `-120 dBFS`, and `-140 dBFS` (sinusoids across passband, `Fs/4`, near-Nyquist, and impulses).
- **Worst observed delta across all levels and phases:** `<= 4.366e-7 dBTP` (also verified `< 1e-5 dBTP` end-to-end inside `TrackRuntime` / `MasterRuntime` tests). Modifying SPSC transport to `double` would double ring RAM (`~1.0–4.0 MiB` per instance) without audible or display benefit (`>200,000x` finer than `0.1 dBTP` display).

## 4. Discontinuity, Reset, and UI Semantics
- **Discontinuities:** Playback pause/resume, forward/backward seeks, cycle loops, bypass re-entry, and SPSC overflows invoke `engine_.resetDiscontinuity()`, clearing the 12-tap-per-channel FIR delay lines so cross-gap samples never interpolate together, while **preserving** the session's observed `maxTruePeakLinear` / `maxTruePeakDbtp`.
- **Queue Overflow:** Latches `analysisGapDetected = true` (`ANALYSIS GAP` status in amber) while retaining the measured maximum until explicitly reset.
- **Independent Reset Controls:** TRACK and MASTER editors provide dedicated `"Reset"` buttons for `INTEGRATED LOUDNESS (LUFS-I)` (`resetLoudnessMeasurement()`) and `MAX TRUE PEAK (dBTP)` (`resetTruePeakMeasurement()`). Resetting one drains any buffered pre-reset audio into the other first, preventing cross-metric loss or ambiguity.
- **UI Status Mapping:** `MEASURING...`, `NO SIGNAL` (all digital zeros), `ANALYSIS GAP`, `UNSUPPORTED FORMAT`, `NUMERICAL ERROR`.

## 5. Verification & Performance Summary (Linux `x86_64`, `g++ 12.2.0`)
- All 18 test executables (14 Phase 0.3.3 + `test_integrated_loudness` + `test_step2_lufs_integration` + `test_true_peak` + `test_step3_true_peak_integration`) passed with `-O2` and `-O3` (`-Wall -Wextra -Wpedantic -Wconversion -Werror`).
- ASan+UBSan (8 suites) and TSan (6 concurrency suites) passed with zero findings.
- Mock-JUCE `-fsyntax-only -Werror` passed across all 4 TRACK/MASTER plugin TUs; `tests/test_install_step0_3.sh` passed 13/13 installer tests.
- `-O3` Standalone `TruePeak` stereo throughput: `435.04x RT` (`0.23%` 1-core @ `44.1 kHz`), `389.42x RT` (`0.26%` @ `48 kHz`), `199.60x RT` (`0.50%` @ `96 kHz`), `98.38x RT` (`1.02%` @ `192 kHz`).
- Native Apple Silicon macOS compilation, `auval`, and Logic Pro 11 testing remain **PENDING MACOS VALIDATION**.
