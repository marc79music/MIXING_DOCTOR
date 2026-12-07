# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN (REV 3)

- **Document ID:** `MD-PHASE-0.4.1-TESTS-REV3`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Status:** **SPECIFICATION ONLY — NO TESTS MODIFIED OR EXECUTED FOR 0.4.1**
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Supported Channels:** Mono (`1`) and Stereo (`2`), plus dynamic Mono ↔ Stereo switches

Each test specifies **Input**, **Expected Result**, **Tolerance**, **Pass Criterion**, and **Evidence Level** (`[calcul]`, `[standard]`, `[expérimentation]`). **Zero new Phase 0.4.1 tests have been written or executed.**

---

## 1. Metric A & B — RMS, Momentary RMS, Sample Peak

| ID | Test Name | Sample Rates | Input Signal | Expected Result | Tolerance | Pass Criterion | Evidence |
|---|---|---|---|---|---|---|---|
| `T01` | Silence Floor & Flags | All 6 | 2.0 s zeros (`0.0f`) Mono & Stereo | `rmsDb[c] = -120.0`, `peakDb[c] = -120.0`, `momentaryRmsDb[c] = -120.0`, `isSilent = true` | `±0.001 dB` | Exact floor & no NaN/Inf | `[calcul]` |
| `T02` | Mono 1 kHz 0 dBFS Peak Sine | All 6 | 1.0 s 1 kHz sine, amp `1.0`, `ch = 1` | `rmsDb[0] = -3.0103 dBFS`, `peakDb[0] = 0.000 dBFS`, `numChannels = 1` | `rms ±0.01 dB`, `pk ±0.005 dB` | Exact theoretical RMS/Peak; no stereo validity | `[calcul]` |
| `T03` | Stereo Dual-Mono 1 kHz Sine | All 6 | 1.0 s 1 kHz sine, amp `1.0`, `L = R` | `rmsDb = [-3.0103, -3.0103]`, `peakDb = [0.000, 0.000]` | `rms ±0.01 dB`, `pk ±0.005 dB` | Identical L/R meters | `[calcul]` |
| `T04` | Momentary 400 ms Sliding RMS | `48k, 96k, 192k` | 1 kHz `-12 dBFS` RMS burst fed in uneven `25..95 ms` chunks | `momentaryRmsDb` stabilizes at `-12.00 dBFS` after 400 ms across uneven drain chunks | `±0.05 dB` | Independent of 66 ms worker jitter | `[calcul]` |

---

## 2. Metric C — True Peak (Uniform 4x `OD-5`, BS.1770-4 Annex 2)

| ID | Test Name | Sample Rates | Input Signal | Expected Result | Tolerance | Pass Criterion | Evidence |
|---|---|---|---|---|---|---|---|
| `T05` | Quarter-Rate $45^\circ$ Inter-Sample Peak | **All 6 (`44.1..192k`)** | $x[n] = \sin(2\pi \frac{1}{4} n + \frac{\pi}{4})$ (`pk = 0.707107 = -3.01 dBFS`) | `peakDb ≈ -3.01 dBFS`, `truePeakDb ≈ 0.00 dBTP` (`+3.01 dB` inter-sample overshoot recovered at 44.1k AND 192k) | `±0.15 dBTP` | `truePeakDb > peakDb + 2.85 dB` at all 6 rates | `[calcul]` / `[standard]` |
| `T06` | Near-Nyquist High-Freq Stress | All 6 | $f = 0.42 F_s$, peak `0.8`, fractional phase sweep ($0..\pi$) | `truePeakDb >= peakDb` and recovers true continuous envelope | `±0.25 dBTP` vs analytical envelope | Pass once Table 4 vectors run | `[standard]` / `[expérimentation]` |
| `T07` | Universal Invariant & Table 4 Sanity | All 6 | Impulse, DC `1.0`, arbitrary phase sines | `truePeakDb[c] >= peakDb[c]` ALWAYS; DC sum = `1.0 ± 1e-6` per branch; Table 4 coeffs match verbatim | Exact inequality (`>=`) | Never reports `truePeak < samplePeak` | `[calcul]` / `[standard]` |
| `T08` | Ring Drop FIR State Reset | `48k, 192k` | Continuous `0.5` DC followed by simulated `droppedAudioSamples` delta $> 0$ then `-0.5` step | Delay line zeros on drop; no bogus $> +0.5$ overshoot across discontinuity | No overshoot above step Gibbs bound | `kAudioDiscontinuity` set & FIR reset | `[calcul]` |

---

## 3. Metric D — Crest Factor

| ID | Test Name | Sample Rates | Input Signal | Expected Result | Tolerance | Pass Criterion | Evidence |
|---|---|---|---|---|---|---|---|
| `T09` | Sine, Multi-Tone, & Silence Gate | `48k, 96k` | (a) 1 kHz sine; (b) 4-tone sum (`CF = 12.00 dB`); (c) `-80 dBFS` noise | (a) `crestSampleDb = 3.01 dB`; (b) `12.00 dB`; (c) `kValidCrest == 0`, `0.0` | `±0.05 dB` | Matches `peakDb - rmsDb` & silent gate | `[calcul]` |

---

## 4. Metric E — LUFS (`M, S, I`) & LRA (Corrections A & E, `OD-1`, `OD-2`, `OD-6`)

| ID | Test Name | Sample Rates | Input Signal | Expected Result | Tolerance | Pass Criterion | Evidence |
|---|---|---|---|---|---|---|---|
| `T10` | **Unity-K** Channel Summation Reference | `48k` | 1 kHz `0 dBFS` peak sine (`amp = 1.0`), K-filter bypassed (`\|H_K\| = 1`) | **Mono:** `-3.7013 LUFS` (`~ -3.70`); **Stereo L=R:** `-0.6910 LUFS` (`~ -0.69`); delta `+3.0103 LU` | `±0.01 LU` | Verifies `-0.691 + 10log10(sum G_i z_i)` | `[calcul]` / `[standard]` |
| `T11` | **Full K-Weighted** `997 Hz` & `1000 Hz` (`OD-6`) | **All 6** | (a) `997 Hz` `0 dBFS` peak; (b) `1000 Hz` `0 dBFS` peak (Mono & Stereo) | `997 Hz`: Mono `-3.0103`, Stereo `0.0000 LUFS`; `1000 Hz`: Mono `-3.0036`, Stereo `+0.0067 LUFS` | `±0.05 LU` (`44.1..192k`) | Exact 48k Table 1/2; analytical bilinear within `0.05 LU` | `[calcul]` / `[standard]` / `[expérimentation]` |
| `T12` | Gating Scenario 1: Steady Single Level | All 6 | `10.0 s` stereo `997 Hz` @ `-23.0 LUFS` (`97` blocks) | `M = S = I = -23.0000 LUFS` | `±0.05 LU` | All blocks valid after `400 ms` / `3.0 s` | `[calcul]` |
| `T13` | Gating Scenario 2: **Corrected Two-Level Exclusion (`-23 / -40`)** | `48k, 96k, 192k` | `10.0 s @ -23.0 LUFS` + `20.0 s @ -40.0 LUFS` (`297` blocks: `97` @ `-23`, `3` transitions `-24.2206, -25.9245, -28.7681`, `197` @ `-40`) | `z_abs_mean = -27.6220`, $\Gamma_r = -37.6220$ (`197` `-40 LUFS` blocks **excluded**); `100` blocks retained → **`I = -23.0643 LUFS`** | `±0.10 LU` (unbinned) / `±0.15 LU` (`0.05 LU` hist) | Proves $-10\text{ LU}$ relative gate excludes `-40 LUFS` tail | `[calcul]` |
| `T14` | Gating Scenario 3: **Non-Exclusion Regression Guard (`-23 / -36`)** | `48k` | `10.0 s @ -23.0 LUFS` + `20.0 s @ -36.0 LUFS` (`297` blocks) | `z_abs_mean = -27.3753`, $\Gamma_r = -37.3753$ (`-36.0 > -37.3753` → **ALL 297 blocks kept**) → **`I = -27.3753 LUFS`** | `±0.10 LU` | Explicitly verifies `-36` is NOT excluded (prevents Rev 2 regression) | `[calcul]` |
| `T15` | Gating Scenario 4: Two-Level Both Kept (`-20 / -26`) | `48k` | `10.0 s @ -20.0 LUFS` + `10.0 s @ -26.0 LUFS` (`197` blocks) | $\Gamma_r = -32.0371$ → all 197 kept → **`I = -22.0371 LUFS`** | `±0.10 LU` | Exact gated power mean of unequal blocks | `[calcul]` |
| `T16` | Gating Scenario 5: Silent Prefix & Suffix | `48k` | `5.0 s @ -90.0` + `10.0 s @ -23.0` + `5.0 s @ -90.0` (`103` active blocks > `-70`) | `-90` blocks gated by `-70.0 LUFS`; `6` boundary `100 ms` fade blocks included → **`I = -23.1284 LUFS`** | `±0.10 LU` | Matches exact 400 ms hop transition math | `[calcul]` |
| `T17` | Gating Scenario 6: Sub-Threshold Silence | `48k` | `20.0 s @ -75.0 LUFS` | Zero blocks $> -70.0$ → `kValidLufsIntegrated == 0`, `lufsIntegrated = -120.0` | Exact flag `0` | Never divides by 0 (`0` blocks) | `[calcul]` |
| `T18` | Gating Scenario 7: Transport Gate (`OD-2`) & Playhead Contention | `48k, 192k` | `5 s` playing `-23 LUFS` → `5 s` paused (`isPlaying=false`) @ `-10 LUFS` → `5 s` playing `-23 LUFS`; PLUS concurrent writer/worker stress test on `TrackRuntime` | `I` & `LRA` remain `-23.00` (ignore `-10 LUFS` while stopped); `M`/`S` reflect `-10 LUFS`; `0` spurious false-pauses under TSan contention | `±0.05 LU`, `0` false pauses | Validates `OD-2` & fixes `TrackRuntime.cpp:742` | `[calcul]` |
| `T19` | Gating Scenario 8: **LRA Tech 3342 (`3 s` blocks, `-20 LU`, `0.05 LU` hist)** | `48k, 96k` | (a) `2.5 s` active; (b) `10 s` steady `-23`; (c) `10 s @ -18` + `10 s @ -28`; (d) `4.0 s` edge check; (e) EBU Tech 3342 vectors | (a) `kValidLra=0`; (b) `0.00 LU`; (c) compares `0.05 LU` histogram vs exact unbinned `P95 - P10` (error `<= 0.05 LU` for `>= 10 s`, `< 0.20 LU` documented at `4.0 s`) | `±0.05 LU` (`>=10 s`), `±0.25 LU` (`4 s`) | `LRA` uses `3 s` blocks, `-20 LU` gate | `[calcul]` / `[standard]` / `[expérimentation]` |

---

## 5. Metric F, G, H, Sanitization & Concurrency

| ID | Test Name | Sample Rates | Input Signal | Expected Result | Tolerance | Pass Criterion | Evidence |
|---|---|---|---|---|---|---|---|
| `T20` | Transient Negative Controls (Correction G) | All 6 | (a) `-80 dBFS` noise; (b) steady `1 kHz` sine; (c) `+6 dB / 2 s` linear gain ramp | `0` onsets triggered; `transientDensityHz = 0.0`, `transientCountDelta = 0` | Exact `0` | Noise gate & adaptive threshold suppress false positives | `[calcul]` / `[expérimentation]` |
| `T21` | Transient Rate & Refractory (`50 ms`) | `44.1k, 48k, 96k, 192k` | (a) 1 ms impulse / `1.0 s`; (b) `150 BPM` 16th perc (`10 Hz`); (c) `25 ms` double-hit | (a) `1.0 Hz`; (b) `10.0 Hz`; (c) second hit suppressed (`<= 20 Hz`) | `±0.5 Hz` steady | Invariant across `N_fft` (`2048/4096/8192`) | `[calcul]` / `[expérimentation]` |
| `T22` | Stereo Metrics & Mono Protection | `48k, 192k` | (a) `L=R`; (b) `L=-R`; (c) Hard-left (`R=0`); (d) **Mono** (`numChannels=1`); (e) dynamic Stereo→Mono switch | (a) corr `+1`, side `0`; (b) corr `-1`, side `1`; (c) `kValidStereoCorrelation=0`, side `0.5`, lr `-1`; (d)/(e) `kValidStereoBasic=0`, `0.0f` | `±0.01` | Mono NEVER produces synthetic stereo metrics | `[calcul]` |
| `T23` | High-Rate `bandEnergyDb[0]` `[20, 60) Hz` Fix | `176.4k, 192k` | `40 Hz` `-12 dBFS` sine (`N_fft = 8192`, `binHz ≈ 23.4 Hz`) | `bandEnergyDb[0]` reports `~ -12 dBFS` (NOT `-120 dBFS` as in Phase 0.3.3!) | `±1.5 dB` | Fixes Finding A-1 | `[calcul]` |
| `T24` | S3 Decimated LF Bank (`25..160 Hz`, Correction F) | **All 6 (`44.1..192k`)** | Swept sines across bands `0..8` (`f_c`, `f_1`, `f_2`, `±1/3 oct`, `±1 oct`) + `1200 Hz` alias stress | `0.000 dB` at $f_c$; `-3.01 dB` at $f_1/f_2$; `-18.30 dB` at `±1/3 oct`; `-48.78 dB` at `±1 oct`; `>90 dB` alias attenuation | `±0.05 dB` peak/edge; `±0.5 dB` stopband | Rate-invariant across all 6 rates; `double` stable | `[calcul]` / `[expérimentation]` |
| `T25` | Spectral Descriptors, `NaN/Inf`, Zero-Alloc & TSan | `48k, 192k` | White noise, `1 kHz` sine, injected `NaN`/`+Inf`, plus 60s `-fsanitize=thread` `TrackRuntime`/`MasterRuntime` stress | Centroid `1 kHz` on sine; Flatness `~1.0` on white noise; `nonFiniteSampleCount` exact; **0 heap allocs** in audio & worker loops; **0 TSan races** | Centroid `±25 Hz`, Flatness `>0.9` | Sanitizes before IIR/FIR/FFT; TSan clean | `[calcul]` |

---

## 6. Build Script & Native Apple Silicon / Logic Pro 11 Matrix *(NOT EXECUTED)*

| ID | Test Name | Platform | Scope / Procedure | Pass Criterion | Status |
|---|---|---|---|---|---|
| `T26` | Proposed `build_and_install.sh` Mock Harness | macOS / Linux Bash 3.2 | Non-destructive harness mocking `build_step0_3.sh`, `install_step0_3.sh`, `lipo`, `tee` failure, missing bundle, exit codes `0`, `1`, `2` | Exact exit code propagation (`0/1/2`), unwritable log dir fails with `1`, wrong arch aborts before install, `0` partial state left | **NOT EXECUTED** |
| `T27` | Apple Silicon macOS + Logic Pro 11 Regression & CPU Benchmark | Apple Silicon macOS (M1 Pro) | Native Release `arm64` build → `auval -v aufx Mdtr MxDr` & `Mdms MxDr` → Logic Pro 11 (`48/96/192 kHz`): `1, 16, 32, 64` tracks, Session Groups `1..4`, close/reopen, duplication, 2 projects | 100% Phase 0.3.3 parity, `auval` PASS, `droppedAudioSamples == 0`, empirically measured CPU/RAM recorded | **NOT EXECUTED** |
