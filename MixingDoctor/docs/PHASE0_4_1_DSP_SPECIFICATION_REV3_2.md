# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.2)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_2`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Supported Channels:** Mono (`1`) and Stereo (`2`), dynamic Mono ↔ Stereo transitions
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

### Epistemic Tags
- `[1. Mathematically established]` | `[2. Supported by a published standard]` | `[3. Proposed engineering choice]` | `[4. Not yet experimentally validated]`

---

## 1. Execution Boundary, Sample Sanitization & Transition-Accurate `OD-2` Processing

- Worker-thread-only execution under `dspMutex_` (`TrackRuntime::workerLoop`, `MasterRuntime::workerLoop`). Audio callbacks preserve **0 DSP, 0 heap allocs, 0 locks, 0 latency** (`setLatencySamples(0)`).
- Every sample sanitized (`!std::isfinite(s) -> ++nonFiniteSampleCount, s = 0.0f`) before IIR, FIR, or STFT stages.
- Both `TrackRuntime` and `MasterRuntime` consume audio via the **SPSC `BlockDescriptor` Queue + Callback-Anchored `150 ms` Freshness State Machine** (`PHASE0_4_1_REPOSITORY_AUDIT_REV3_2.md` Sections 2–3), guaranteeing sample-exact `OD-2` gating across block transitions (`play <-> stop`, `bypass <-> active`, `seek`, `loop wrap`, and ring drop):

```cpp
// Worker-side boundary transition rule prior to DspAnalysisEngine::pushSamplesBlock(...)
const bool newGateActive = desc.isPlaying && !desc.isBypassed && !freshnessExpired;
const bool discontinuity = desc.discontinuityBeforeBlock ||
    (prevDawTimeValid && desc.dawTimeValid && prevIsPlaying && desc.isPlaying &&
     (desc.dawTimeSec < expectedNextDawTimeSec - 0.005 ||
      std::abs(desc.dawTimeSec - expectedNextDawTimeSec) > 0.250));

if (discontinuity) {
    resetTruePeakDelayLines();       // Prevents FIR step spikes across dropped/spliced audio
    flushSlidingLoudnessWindows();   // Clears partial 100ms, 400ms (M), 3s (S) slots; preserves I & LRA totals
} else if (newGateActive != prevGateActive) {
    flushSlidingLoudnessWindows();   // Prevents stop/bypass tail or pre-play audio bleeding into I & LRA
}
```
- **Invariant (`OD-2`):** `I` and `LRA` accumulate ONLY blocks where `effectiveIsPlaying && !isBypassed`. `M`, `S`, RMS, Sample Peak, True Peak, Crest, Transients, Stereo, and Spectral bands update whenever audio flows (bypassed audio continues updating live pass-through meters `M`/`S` without entering `I`/`LRA`).

---

## 2. Metrics A, B & D — RMS, Momentary RMS, Sample Peak, Crest Factor

- **Frame RMS & Momentary RMS (`400 ms`, `4 x 100 ms` slots):** `rmsDb[2]`, `momentaryRmsDb[2]` (`[-120.0, +inf)` dBFS). Mono mirrors `ch 0` strictly for display while `numChannels == 1`.
- **Sample Peak:** `peakDb[2]` (`20 * log10(max(|x|, 1e-6))`, floored at `-120.0 dBFS`).
- **Crest Factor:** `crestSampleDb[c] = peakDb[c] - rmsDb[c]`, `crestTruePeakDb[c] = truePeakDb[c] - rmsDb[c]`; validity flag `kValidCrest = 0` (`0.0f`) when `rmsDb < -70.0` or `peakDb < -70.0`.

---

## 3. Metric C — True Peak & ITU-R BS.1770-4 Table 4 Validation Protocol (Issue E, `OD-5`)

- **`OD-5` Architecture (`[3. Proposed engineering choice]`):** Uniform **4x polyphase FIR oversampling across all 6 supported sample rates (`44.1..192 kHz`)** using a `48`-tap prototype (`4` polyphase branches $p \in \{0,1,2,3\}$, `12` taps per phase).

### 3.1 Three Strictly Separated Verification Levels
1. **Safeguard Against Underestimation (`[1. Mathematically established]`):**
   $$\text{truePeakLinear}_c = \max\!\left(\max_{0 \le i < N} |x_c[i]|,\; \max_{0 \le i < N,\, p \in \{0..3\}} |y_{c,p}[i]|\right)$$
   Mathematically guarantees `truePeakDb[c] >= peakDb[c]` for all signals. **This invariant alone does NOT establish interpolator accuracy or ITU-R BS.1770-4 conformity.**
2. **Interpolator Accuracy (`[2. Supported by a published standard]`):**
   Accurate continuous-time peak reconstruction (e.g., `+3.01 dB` inter-sample overshoot at $f = F_s/4, \phi = 45^\circ$; near-Nyquist envelope accuracy up to $0.45 F_s$).
3. **Normative Compliance (`[4. Not yet experimentally validated]`):**
   **FORBIDDEN** to claim ITU-R BS.1770-4 Annex 2 conformity until official Table 4 coefficients are transcribed verbatim and all 7 vector categories + official ITU/EBU vectors pass.

### 3.2 Mandatory 9-Point Pre-Implementation Control Procedure (Table 4)
1. **Official Normative Source (`[UNVERIFIED — NOT YET TRANSCRIBED]`):**
   Coefficients MUST be transcribed verbatim from **Recommendation ITU-R BS.1770-4 (10/2015), Annex 2, Section 2, Table 4** (*"Coefficients for the 48-tap 4-times oversampling polyphase FIR filter"*). Because that official ITU PDF table is NOT yet present in this workspace, **all 48 numeric values remain UNVERIFIED and MUST NEVER be invented, approximated, or guessed**.
2. **Verbatim Lock & Compile-Time Checksum:** Store in `constexpr std::array<std::array<double, 12>, 4>` with static checksum + unit-test branch-sum checks.
3. **Polyphase Branch DC Unity Check:** Each branch $p \in \{0,1,2,3\}$ must satisfy $\sum_{k=0}^{11} h_p[k] = 1.0 \pm 10^{-6}$.
4. **Exact Prototype Ordering & Phase Indexing:** For prototype $H[n]$ ($n = 0 \dots 47$), phase branch $p \in \{0,1,2,3\}$ maps $h_p[k] = H[4k + p]$ ($k = 0 \dots 11$), convolved chronologically against delay history $x[n - k]$:
   $$y_{c,p}[n] = \sum_{k=0}^{11} h_p[k]\, x_c[n - k]$$
   Verify convolution direction matches impulse peak position without accidental coefficient reversal.
5. **Group Delay & Integer-Sample Phase Clarification:** A 48-tap half-sample-symmetric prototype has oversampled group delay `23.5` samples (`5.875` input samples) — **NO polyphase branch $p$ equals an identity `[0, ..., 1, ..., 0]` Dirac impulse**! That is precisely why direct sample-peak inclusion ($\max |x_c[i]|$) is explicitly mandated alongside all 4 interpolated phases $p \in \{0..3\}$.
6. **Initial Conditions & Delay Line:** `24` `double` circular/mirrored slots per channel (`2 x 12` for branchless contiguous read) zero-initialized in `prepare()` and `reset()`.
7. **Boundary Behavior & Test Flush:** Document expected causal step Gibbs overshoot (`~ +0.8..+1.5 dBTP` from zero history) and provide an offline `flushTail(12 zeros)` helper for finite-length test vectors so final samples are not truncated before group-delay peak emission.
8. **Discontinuity / Drop Reset:** On `kDiscontinuityBeforeBlock` (ring drop, loop wrap, seek), zero FIR delay lines prior to processing post-discontinuity audio.
9. **7 Mandatory Vector Categories (`[4. Not yet experimentally validated]`):**
   (a) Unit impulse (`1.0` at $n=0$ + `flushTail(12)`), (b) DC (`+0.5, -1.0`), (c) mid-band sine (`997 Hz`, `1 kHz`), (d) near-Nyquist sine (`0.42 F_s .. 0.47 F_s`), (e) inter-sample peak ($F_s/4, 45^\circ$ `+3.01 dB` overshoot at all 6 rates), (f) phase-sensitive stereo (`L=-R`, arbitrary fractional inter-channel phase offsets), (g) buffer-edge wrap & discontinuity-reset vectors + official **ITU-R BS.1770-4 / EBU Tech 3341** True Peak files.

---

## 4. Metric E — Loudness (`M, S, I`) & LRA (Issue D, `OD-1`, `OD-2`, `OD-6`)

### 4.1 K-Weighting (`OD-6`) & Summation (`-0.691`)
- `48 kHz`: exact ITU-R BS.1770-4 Tables 1–2 (`f_0 = 1681.97 Hz`, `f_0 = 38.135 Hz`).
- `44.1, 88.2, 96, 176.4, 192 kHz`: analytical bilinear transform (preserving unnormalized Stage 2 `b2 = [1, -2, 1]`), $\le 0.036\text{ dB}$ deviation over `50 Hz..15 kHz` (`[4. Not yet experimentally validated]` up to `20 kHz`).
- Summation $L_K = -0.691 + 10\log_{10}(\sum_{i=1}^{C} G_i z_i)$ ($G_L = G_R = 1.0$, Mono uses $C = 1$):
  - Unity-K `1 kHz` `0 dBFS` sine: **`-3.7013 LUFS`** Mono / **`-0.6910 LUFS`** Stereo (`+3.0103 LU` summation delta).
  - Full K-weighted @ `48 kHz`: `997 Hz` = `-3.0103` / `0.0000 LUFS`; `1000 Hz` = `-3.0036` / `+0.0067 LUFS`.
- **Integrated (`I`, EBU Tech 3341):** `400 ms` blocks (`4 x 100 ms`), `100 ms` hop, `-70.0 LUFS` absolute gate, `-10.0 LU` relative gate.

### 4.2 LRA (`EBU Tech 3342 v3.0`) & `0.05 LU` Histogram Specification

| Algorithm Stage | EBU Tech 3342 v3.0 Reference | Mixing Doctor Rev 3.2 Specification |
|---|---|---|
| **Short-Term Blocks ($S$)** | **Sec 2.1:** `3.0 s` sliding power integration (`30 x 100 ms`), hop $\le 0.1\text{ s}$. | Exact `30 x 100 ms` sliding K-weighted power slots (`10.0 Hz` step). |
| **Absolute Gate** | **Sec 2.2 / 2.3:** `-70.0 LUFS` applied to Short-Term blocks. | **Unquantized pre-check `L_S > -70.0 LUFS` BEFORE histogram insertion** (eliminates `-70.0 LUFS` straddling error). |
| **Relative Gate** | **Sec 2.3:** $\Gamma_{\text{LRA}} = L_{\text{ungated}} - 20.0\text{ LU}$ over blocks $> -70.0\text{ LUFS}$. | Exact `double` `energySum` & `count` across all raw blocks $> -70.0\text{ LUFS}$ yields exact $\Gamma_{\text{LRA}}$. |
| **Percentile Convention** | **Sec 2.3:** Retain blocks $\ge \Gamma_{\text{LRA}}$, compute $P_{10}$ and $P_{95}$. | Sorted `0.05 LU` bins (`[-70.0, +20.0]`, `1800` bins, `28.8 KiB` RAM); **nearest-rank lookup** at cumulative ranks $\lceil 0.10 N_{\text{rel}} \rceil$ and $\lceil 0.95 N_{\text{rel}} \rceil$ (`0`-indexed: `ceil(p * N_rel) - 1`). |
| **Linear vs Nearest-Rank Note** | Some reference implementations interpolate linearly (`p*(N-1)`). | On $\ge 10\text{ s}$ smooth signals difference is `< 0.03 LU`; on small-$N$ stepped transitions (e.g., `LRA-05` `N_rel=50`, `LRA-07` `4.0 s`), nearest-rank and linear interpolation can diverge up to `0.73 LU`. Convention is explicitly locked to **nearest-rank `ceil(p * N_rel) - 1`**. |
| **Short / Silent Programs** | Undefined `< 3.0 s` or `N_rel < 2`. | `kValidLra = 0` (`LRA = 0.0 LU`) when active duration $< 3.0\text{ s}$ or `N_rel < 2`; silent blocks ($\le -70\text{ LUFS}$) do not enter histogram and preserve prior valid LRA. |

### 4.3 Verified 16-Scenario Error Statistics & Normative Disclaimer (`[1. Mathematically established]`)
Across **all 16** deterministic scenarios (`LRA-01 .. LRA-16` in `PHASE0_4_1_TEST_PLAN_REV3_2.md`, verified in Python):
- **Max Absolute Error (vs nearest-rank exact reference):** **`0.0498 LU`** (`LRA-04`, theoretical worst-case opposite bin boundaries `< 0.05 LU`).
- **RMS Error (across all 16 scenarios):** **`0.0236 LU`**.
- **Internal Engineering Acceptance Criterion:** `<= 0.10 LU` for programs $\ge 5.0\text{ s}$ (`<= 0.25 LU` for marginal `3.0..4.9 s`).
- **Normative Prohibition:** MIXING DOCTOR **does NOT claim EBU R128 / EBU Tech 3342 normative conformity** from the `0.05 LU` histogram approximation; conformity requires passing official **EBU Tech 3342 (`seq-3342-*`)** vectors (or optional offline exact-sort verification).

---

## 5. Metric F & Metric G — Transients & Stereo Analysis

- **Metric F (Transient Density):** $C=100.0$, `[40 Hz, min(18 kHz, 0.45 Fs)]`, `-65 dBFS` gate, `500 ms` EMA, $\delta_{\text{abs}}=0.025$, $\delta_{\text{floor}}=0.015$, $\lambda=2.4$, `50 ms` refractory (`[4. Not yet experimentally validated]` on real stems).
- **Metric G (Stereo):** `stereoCorrelation`, `sideEnergyRatio`, `midSideBalanceDb`, `lrBalance`; strictly disabled (`0` validity, `0.0f`) on Mono (`numChannels == 1`) or `!frameHadCh1_`; `kValidStereoCorrelation = 0` on hard-panned signals ($E_L \le \epsilon$ or $E_R \le \epsilon$).

---

## 6. Metric H — S3 Hybrid Spectral Bank: Ripple, Group Delay, Aliasing & `6.11x` (Issue F, `OD-3`)

> **Mandatory Normative Disclaimer (Preserved Verbatim):**
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

### 6.1 Decimation & 8th-Order Butterworth Anti-Aliasing LPF ($f_c = 300\text{ Hz}$)

Design equations ($K = 2 F_s$, $\omega_c = K \tan(\pi \cdot 300 / F_s)$, $\theta_k = \frac{\pi(2k + 9)}{16}$, $k \in \{0..3\}$):
$$c_0 = K^2 - 2 K \omega_c \cos\theta_k + \omega_c^2, \quad c_1 = -2K^2 + 2\omega_c^2, \quad c_2 = K^2 + 2 K \omega_c \cos\theta_k + \omega_c^2$$
$$b_0 = b_2 = \frac{\omega_c^2}{c_0}, \quad b_1 = 2 b_0, \quad a_1 = \frac{c_1}{c_0}, \quad a_2 = \frac{c_2}{c_0}$$
Exact 4-biquad coefficients (`S0..S3` across all 6 rates) remain identical to Rev 3.1 (`min(1 - |p|) = 1.913e-3` at `192 kHz` $k=0$).

#### LPF Magnitude, Passband Ripple (`25..160 Hz`) & Analytical Group Delay Across All 6 Rates (`[1. Mathematically established]`)

| $F_s$ (`Hz`) | $D$ | $F_{s,\text{lf}}$ (`Hz`) | Gain `[25, 160] Hz` (`dB`) | Passband Droop `<=160 Hz` (`dB`) | Edge `177.83 Hz` (`dB`) | `300 Hz` (`dB`) | Worst Alias $(F_{s,\text{lf}}-177.83\text{ Hz})$ (`dB`) | LPF $\tau_g$ `[25, 160] Hz` (`ms`) | LPF $\tau_g$ `[25, 160] Hz` (`samples`) |
|---|---|---|---|---|---|---|---|---|---|
| `44,100` | `16` | `2,756.25` | `[-0.000185, 0.000000]` | **`0.000185`** | `-0.001007` | `-3.0103` | `2578.42 Hz`: **`-150.25`** | `2.7256 .. 3.0601` | `120.20 .. 134.95` |
| `48,000` | `16` | `3,000.00` | `[-0.000185, 0.000000]` | **`0.000185`** | `-0.001008` | `-3.0103` | `2822.17 Hz`: **`-156.54`** | `2.7257 .. 3.0602` | `130.83 .. 146.89` |
| `88,200` | `32` | `2,756.25` | `[-0.000185, 0.000000]` | **`0.000185`** | `-0.001009` | `-3.0103` | `2578.42 Hz`: **`-149.67`** | `2.7259 .. 3.0603` | `240.43 .. 269.91` |
| `96,000` | `32` | `3,000.00` | `[-0.000185, 0.000000]` | **`0.000185`** | `-0.001009` | `-3.0103` | `2822.17 Hz`: **`-155.95`** | `2.7259 .. 3.0603` | `261.69 .. 293.78` |
| `176,400` | `64` | `2,756.25` | `[-0.000185, 0.000000]` | **`0.000185`** | `-0.001009` | `-3.0103` | `2578.42 Hz`: **`-149.53`** | `2.7260 .. 3.0603` | `480.86 .. 539.83` |
| `192,000` | `64` | `3,000.00` | `[-0.000185, 0.000000]` | **`0.000185`** | `-0.001009` | `-3.0103` | `2822.17 Hz`: **`-155.80`** | `2.7260 .. 3.0603` | `523.39 .. 587.57` |

*(LPF group delay at `fc = 300 Hz` is `4.853..4.855 ms` across all 6 rates. Because Butterworth is maximally flat monotonic, in-band passband ripple across `25..160 Hz` is zero oscillatory ripple and `0.000185 dB` total droop.)*

### 6.2 Nine 6th-Order Butterworth Bandpass Filters (`25.12..158.49 Hz`) — Passband Ripple & Group Delay (`[1. Mathematically established]`)

Design equations ($K = 2F_{s,\text{lf}}$, $\Omega_1 = K\tan(\pi f_1 / F_{s,\text{lf}})$, $\Omega_2 = K\tan(\pi f_2 / F_{s,\text{lf}})$, $B = \Omega_2 - \Omega_1$, $\Omega_0^2 = \Omega_1\Omega_2$) and all 54 biquad coefficients (`b1 = 0`, `b2 = -b0`) remain identical to Rev 3.1 (`min(1-|p|) = 0.00273` at `25.12 Hz / 3000 Hz`).

#### Exact Per-Band Amplitude, Ripple, & Group Delay ($\tau_g(\omega) = -d\phi/d\omega$)

| Band (`m`) | $f_c$ (`Hz`) | $[f_1, f_2]$ (`Hz`) | $f_c$ / $[f_1,f_2]$ (`dB`) | $\tau_g @ f_c$ (`ms`) | $\tau_g @ [f_1, f_2]$ (`ms`) | $\tau_g$ Min/Max in $[f_1,f_2]$ (`ms`) | $\tau_g @ f_c$ (`LF samp: 3k / 2.756k`) | Combined LPF+BPF $\tau_g @ f_c$ (`ms`) |
|---|---|---|---|---|---|---|---|---|
| `0 (-16)` | `25.12` | `[22.39, 28.18]` | `0.000 / -3.010` | `109.825` | `155.04 / 123.18` | `109.12 .. 166.46` | `329.48 / 302.71` | **`112.55 ms`** |
| `1 (-15)` | `31.62` | `[28.18, 35.48]` | `0.000 / -3.010` | `87.237` | `123.15 / 97.85` | `86.68 .. 132.21` | `261.71 / 240.45` | `89.97 ms` |
| `2 (-14)` | `39.81` | `[35.48, 44.67]` | `0.000 / -3.010` | `69.294` | `97.81 / 77.74` | `68.85 .. 105.01` | `207.88 / 190.99` | `72.04 ms` |
| `3 (-13)` | `50.12` | `[44.67, 56.23]` | `0.000 / -3.010` | `55.042` | `77.68 / 61.76` | `54.69 .. 83.40` | `165.13 / 151.71` | `57.80 ms` |
| `4 (-12)` | `63.10` | `[56.23, 70.79]` | `0.000 / -3.010` | `43.721` | `61.69 / 49.07` | `43.44 .. 66.24` | `131.16 / 120.50` | `46.50 ms` |
| `5 (-11)` | `79.43` | `[70.79, 89.13]` | `0.000 / -3.010` | `34.728` | `48.99 / 39.00` | `34.51 .. 52.60` | `104.18 / 95.72` | `37.54 ms` |
| `6 (-10)` | `100.00` | `[89.13, 112.20]` | `0.000 / -3.010` | `27.584` | `38.89 / 31.00` | `27.41 .. 41.76` | `82.75 / 76.03` | `30.44 ms` |
| `7 (-9)` | `125.89` | `[112.20, 141.25]` | `0.000 / -3.010` | `21.910` | `30.86 / 24.65` | `21.77 .. 33.14` | `65.73 / 60.39` | `24.84 ms` |
| `8 (-8)` | `158.49` | `[141.25, 177.83]` | `0.000 / -3.010` | `17.402` | `24.48 / 19.61` | `17.29 .. 26.29` | `52.21 / 47.96` | **`20.45 ms`** |

- **Passband Ripple Summary (`[1. Mathematically established]`):**
  - Individual BPF passband flatness (`[f1, f2]`): maximally flat Butterworth (`0.0000 dB` ripple inside passband, `0.0000 dB` peak at $f_c$, `-3.0103 dB` at $f_1, f_2$).
  - Composite 9-band power-sum response $\sum_{m=-16}^{-8} |H_m(f)|^2$ across `[25.12, 158.49] Hz`: **`[+0.0054, +0.3188] dB`** at `3000 Hz` (`0.3134 dB` peak-to-peak crossover ripple) and **`[+0.0053, +0.3193] dB`** at `2756.25 Hz` (`0.3140 dB` peak-to-peak crossover ripple).
- **Operational Impact of Group Delay:** Because Band 0 (`25.12 Hz`) has `112.55 ms` combined group delay (`5,402` samples @ `48k`; `21,609` samples @ `192k`, peaking at `169.2 ms` near `22.39 Hz`) while `kFeatureInterval = 66 ms`, steady-state sub-bass RMS power satisfies Parseval's theorem accurately, whereas short impulses at `25 Hz` span `2–3` feature frames in decay.

### 6.3 Verified Alias Zones & `6.11x` Arithmetic Derivation (`[1. Mathematically established]`)
- **Alias Zones ($k \cdot F_{s,\text{lf}} \pm [22.39, 177.83]\text{ Hz}$, $k = 1 \dots \lfloor D/2 \rfloor$):**
  - `44.1k / 88.2k / 176.4k` ($F_{s,\text{lf}} = 2756.25\text{ Hz}$): $k=1$ worst-case edge `2578.42 Hz` reaches **`-150.25 / -149.67 / -149.53 dB`**; broadband `> 500 Hz` white-noise alias leakage in Band 8 is **`-150.17 / -149.56 / -149.41 dBFS`**.
  - `48k / 96k / 192k` ($F_{s,\text{lf}} = 3000.00\text{ Hz}$): $k=1$ worst-case edge `2822.17 Hz` reaches **`-156.54 / -155.95 / -155.80 dB`**; broadband `> 500 Hz` white-noise alias leakage in Band 8 is **`-156.32 / -155.70 / -155.55 dBFS`**.
  - Pass threshold across all 6 rates & all 9 bands: **`<= -120.0 dBFS`** (`~29 dB` theoretical safety margin).
- **Exact `6.11x` LF Subsystem CPU Reduction at `192 kHz` (`5` MAC/biquad DF-II-T):**
  - Undecimated LF bank (`9 bands x 3 biquads x 5 MACs x 2 ch x 192,000`): **`51.84M MAC/s`**.
  - Decimated S3 LF bank (`D = 64`): LPF (`4 biquads x 5 MACs x 2 ch x 192,000 = 7.68M MAC/s`) + 9 BPFs at `3,000 Hz` (`9 x 3 x 5 x 2 x 3,000 = 0.81M MAC/s`) = **`8.49M MAC/s`**.
  - Ratio: `51.84 / 8.49 = 6.106x` $\to$ **`6.11x`** LF reduction (`4.75x` @ `44.1/48k`, `5.57x` @ `88.2/96k`; `1.78x` total per-track DSP pipeline reduction at `192 kHz`). *(Note: if BPF `b1 = 0` is algebraically elided to 4 MACs/biquad, undecimated `41.47M` vs decimated `8.33M` yields `4.98x`.)*
