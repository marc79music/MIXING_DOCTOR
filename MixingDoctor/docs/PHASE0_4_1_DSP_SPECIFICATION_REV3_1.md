# MIXING DOCTOR — PHASE 0.4.1 DSP SPECIFICATION (REV 3.1)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_1`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Supported Channels:** Mono (`1`) and Stereo (`2`), dynamic Mono ↔ Stereo transitions
- **Status:** **SPECIFICATION ONLY — NO IMPLEMENTATION AUTHORIZED**

### Epistemic Tags
- `[1. Mathematically established]` | `[2. Supported by a published standard]` | `[3. Proposed engineering choice]` | `[4. Not yet experimentally validated]`

---

## 1. Execution Boundary, Sample Sanitization & Playhead Integration (`OD-1`, `OD-2`)

- Worker-thread-only execution under `dspMutex_` (`TrackRuntime::workerLoop`, `MasterRuntime::workerLoop`). Audio callbacks retain **0 DSP, 0 heap allocs, 0 locks, 0 latency** (`setLatencySamples(0)`).
- Every sample sanitized (`!std::isfinite(s) -> ++nonFiniteSampleCount, s = 0.0f`) prior to IIR/FIR/STFT.
- Both `TrackRuntime` and `MasterRuntime` read host transport via **Option A (`<= 4` retries + `lastValidPlayhead_` with `150 ms` TTL & 10-case validity policy)** defined in `PHASE0_4_1_REPOSITORY_AUDIT_REV3_1.md` (`OD-1`, `OD-2`).

---

## 2. Metrics A, B & D — RMS, Momentary RMS, Sample Peak, Crest Factor

- **Frame RMS & Momentary RMS (`400 ms`, `4 x 100 ms` slots):** `rmsDb[2]`, `momentaryRmsDb[2]` (`[-120.0, +inf)` dBFS). Mono mirrors `ch 0` strictly for UI display while `numChannels == 1`.
- **Sample Peak:** `peakDb[2]` (`20 * log10(max(|x|, 1e-6))`, floored `-120.0`).
- **Crest Factor:** `crestSampleDb[c] = peakDb[c] - rmsDb[c]`, `crestTruePeakDb[c] = truePeakDb[c] - rmsDb[c]`; gated `kValidCrest = 0, 0.0f` when `rmsDb < -70.0` or `peakDb < -70.0`.

---

## 3. Metric C — True Peak & Table 4 Pre-Implementation Validation Procedure (Point Critique D, `OD-5`)

- **`OD-5` Architecture (`[3. Proposed engineering choice]`):** Uniform **4x polyphase FIR oversampling across all 6 sample rates (`44.1..192 kHz`)** using a `48`-tap prototype (`4` polyphase branches $p \in \{0..3\}$, `12` taps per phase).

### 3.1 Three Strictly Separated Verification Levels
1. **Safeguard Against Underestimation (`[1. Mathematically established]`):**
   $$\text{truePeakLinear}_c = \max\!\left(\max_{0 \le i < N} |x_c[i]|,\; \max_{0 \le i < N, \, p \in \{0..3\}} |y_{c,p}[i]|\right)$$
   Guarantees `truePeakDb[c] >= peakDb[c]` universally, regardless of fractional-delay alignment on Phase 0. **This invariant alone does NOT prove filter accuracy or BS.1770-4 compliance.**
2. **Interpolator Accuracy (`[2. Supported by a published standard]`):**
   Exact reconstruction of continuous inter-sample peaks (e.g., `+3.01 dB` overshoot at $f = F_s / 4, 45^\circ$, high-frequency near-Nyquist envelope up to $0.45 F_s$).
3. **Normative Compliance (`[4. Not yet experimentally validated]`):**
   **FORBIDDEN** to claim ITU-R BS.1770-4 Annex 2 compliance until verbatim coefficients are transcribed and all official ITU/EBU True Peak reference vectors pass.

### 3.2 Mandatory Pre-Implementation Control Procedure for BS.1770-4 Table 4
Before any unit test passes or compliance is claimed, execute this 9-point verification checklist:
1. **Official Normative Source & Verification Status (`[UNVERIFIED — NOT YET TRANSCRIBED]`):** Extract the 48 coefficients directly from **Recommendation ITU-R BS.1770-4 (10/2015), Annex 2, Section 2, Table 4** (*"Coefficients for the 48-tap 4-times oversampling polyphase FIR filter"*). Because the official ITU PDF table has **not** yet been transcribed into the workspace, **all 48 Table 4 numeric values remain UNVERIFIED and MUST NEVER be invented or guessed**.
2. **Exact Transcription & Cross-Check:** Verify all 48 decimal literals verbatim against the official ITU PDF and lock a compile-time `constexpr std::array<std::array<double, 12>, 4>` with a numeric checksum and branch-sum test.
3. **48-Value Sum & Branch Unity Check:** Verify each of the 4 polyphase branches $p \in \{0, 1, 2, 3\}$ satisfies $\sum_{k=0}^{11} h_p[k] = 1.0 \pm 10^{-6}$ (DC gain unity).
4. **Prototype Order & Polyphase Split:** Verify exact indexing convention between 48-tap prototype $H[n]$ ($n=0\dots 47$) and branches $h_p[k] = H[4k + p]$ (matched to input delay-line direction $x[n - k]$ so convolution reads chronologically without reversal error).
5. **Group Delay Check:** Verify impulse response delay of the 48-tap filter (`23.5` oversampled samples = `5.875` input samples if half-sample symmetric, or exact Table 4 layout peak position) — **do NOT assume Phase 0 equals `[0,...,1,...,0]`**.
6. **Initial Conditions:** Delay buffer (`24` `double` per channel for wrap-free reads) initialized to `0.0` in `prepare()` and `reset()`.
7. **Boundary & Startup Samples:** Document expected Gibbs overshoot ($\approx +0.8\text{..}+1.5\text{ dBTP}$) when a unit step starts from zero-padded history; support an explicit offline `flushTail(12 zeros)` helper for finite-length test vectors so final-edge peaks are not truncated.
8. **Discontinuity & Reset Behavior:** On `droppedAudioSamples` delta $> 0$, seek, or `reset()`, zero FIR delay lines cleanly before processing post-discontinuity samples so step edges across missing audio do not fabricate transient spikes.
9. **Reference Vector Suite (6 Mandatory Categories):** Pass (a) unit **impulse**, (b) **DC** (`+0.5`, `-1.0`), (c) **mid-band sine waves** (`997 Hz`, `1 kHz`), (d) **near-Nyquist sine** (`0.42 F_s .. 0.47 F_s`), (e) **inter-sample peak cases** ($F_s/4, 45^\circ$ `+3.01 dB` overshoot at all 6 rates), (f) **phase-sensitive stereo signals** (L/R arbitrary fractional phase offsets, anti-phase `L=-R`), and official **ITU-R BS.1770-4 / EBU Tech 3341 True Peak reference vectors**.

---

## 4. Metric E — Loudness (`M, S, I`) & LRA (Point Critique B, `OD-1`, `OD-2`, `OD-6`)

### 4.1 K-Weighting (`OD-6`) & Channel Summation (`-0.691`)
- Identical to Rev 3: exact BS.1770-4 Tables 1–2 at `48 kHz`; analytical bilinear (`b2 = [1, -2, 1]`) at `44.1, 88.2, 96, 176.4, 192 kHz` ($\le 0.036\text{ dB}$ analytical deviation over `50 Hz..15 kHz`, **`[4. Not yet experimentally validated]`** up to `20 kHz`).
- Summation $L_K = -0.691 + 10\log_{10}(\sum G_i z_i)$ ($G_L = G_R = 1.0$, Mono uses $C=1$ only): unity-K `1 kHz` `0 dBFS` sine = **`-3.7013 LUFS`** Mono / **`-0.6910 LUFS`** Stereo; full K-weighted @ `48 kHz` `997 Hz` = `-3.0103` / `0.0000 LUFS`, `1000 Hz` = `-3.0036` / `+0.0067 LUFS`.
- **Integrated ($I$, EBU Tech 3341):** `400 ms` blocks, `100 ms` hop, `-70.0 LUFS` absolute gate, `-10.0 LU` relative gate.

### 4.2 LRA Confrontation to EBU Tech 3342 v3.0 (Point Critique B)

| Algorithm Stage | Exact EBU Tech 3342 v3.0 Reference Section | Mixing Doctor Rev 3.1 Specification |
|---|---|---|
| **Short-Term Blocks ($S$)** | **Sec 2.1:** Sliding integration time $3.0\text{ s}$ (NOT $400\text{ ms}$ Integrated blocks and NOT instantaneous $M$). | $30$ consecutive $100\text{ ms}$ K-weighted energy sub-blocks ($3.0\text{ s}$). |
| **Minimum Overlap / Step** | **Sec 2.1:** Step size $\le 0.1\text{ s}$ (overlap $\ge 2.9\text{ s}$, update rate $\ge 10\text{ Hz}$). | Exact $100\text{ ms}$ hop (`round(0.100 * Fs)`), $2.9\text{ s}$ overlap (`10.0 Hz`). |
| **Absolute Gate** | **Sec 2.2 / Sec 2.3:** Threshold $-70.0\text{ LUFS}$ applied to Short-Term loudness blocks. | **Rev 3.1 Fix:** Check exact unquantized `L_S > -70.0 LUFS` **BEFORE** inserting into the histogram (eliminates `-70.0 LUFS` bin-straddling error completely!). |
| **Relative Gate** | **Sec 2.3:** Compute ungated mean power of all blocks passing the $-70\text{ LUFS}$ gate; $\Gamma_{\text{LRA}} = L_{\text{ungated}} - 20.0\text{ LU}$. | Exact accumulated double `energySum` and `count` across active blocks gives exact $\Gamma_{\text{LRA}}$ (zero histogram error in $\Gamma_{\text{LRA}}$ itself!). |
| **Distribution & Percentiles** | **Sec 2.3:** Retain blocks $\ge \Gamma_{\text{LRA}}$, sort values, compute 10th percentile ($P_{10}$) and 95th percentile ($P_{95}$). | Cumulative count lookup over sorted `0.05 LU` bins (`[-70.0, +20.0]`, `1800` bins, `28.8 KiB` RAM) at `ceil(0.10 * N_rel)` and `ceil(0.95 * N_rel)`. |
| **Final LRA** | **Sec 2.3:** $\text{LRA} = P_{95} - P_{10}\text{ (LU)}$. | `lra = p95 - p10` (clamped $\ge 0.0\text{ LU}$). |
| **Short Programs & Validity** | **Sec 3 / App A:** Undefined if active duration $< 3.0\text{ s}$ ($0$ Short-Term blocks) or $< 2$ blocks survive relative gating; short segments ($< 10\text{ s}$) show coarse discrete quantiles. | `kValidLra = 0` (`LRA = 0.0`) when active duration $< 3.0\text{ s}$ or `N_rel < 2`. Silence ($\le -70\text{ LUFS}$) emits no new blocks and preserves previous valid LRA. |

### 4.3 Theoretical Error Analysis & Acceptance Criteria of the `0.05 LU` Histogram
- **Quantization error (`[1. Mathematically established]`):**
  - On steady/smooth distributions without mass concentrated within $\pm 0.025\text{ LU}$ of $\Gamma_{\text{LRA}}$, binning `P_10` and `P_95` to `0.05 LU` bin centers bounds absolute error to **$\le 0.05\text{ LU}$** (`0.0498 LU` worst bin-boundary stress across all 12 deterministic tests in `PHASE0_4_1_TEST_PLAN_REV3_1.md`).
  - **Pathological gate-straddling risk (`[1. Mathematically established]`):** Because the $\Gamma_{\text{LRA}}$ comparison tests quantized bin center `center >= gamma_rel` rather than raw sample values, if $\ge 10\%$ of surviving blocks cluster within $\pm 0.025\text{ LU}$ right on $\Gamma_{\text{LRA}}$, all blocks in that bin flip together across the gate, potentially shifting $P_{10}$ disproportionately. (Note: `-70.0 LUFS` straddling is eliminated by gating raw $L_S$ prior to insertion.)
- **Explicit Acceptance Thresholds (`[3. Proposed engineering choice]`):**
  - **Engineering Approximation Tolerance (MIXING DOCTOR internal):** **`|LRA_hist - LRA_ref| <= 0.10 LU`** across non-pathological programs $\ge 5\text{ s}$ (`<= 0.05 LU` typical quantization + margin), and **`<= 0.25 LU`** on marginal `3.0..4.9 s` programs (`nearest-rank` vs linear quantile sensitivity).
  - **Normative Prohibition:** MIXING DOCTOR **explicitly does NOT claim EBU R128 / EBU Tech 3342 normative meter compliance** solely on the basis of this `0.05 LU` histogram approximation; normative compliance may only be stated if/when official **EBU Tech 3342 vectors (`seq-3342-*`)** pass within EBU tolerances (or if exact `std::vector<float>` percentile sorting is enabled for offline/compliance verification).

---

## 5. Metric F & Metric G — Transients & Stereo Analysis

- **Metric F (Transient Density):** Identical to Rev 3 ($C=100.0$, `[40 Hz, min(18 kHz, 0.45 Fs)]`, `-65 dBFS` gate, `500 ms` EMA, $\delta_{\text{abs}}=0.025$, $\delta_{\text{floor}}=0.015$, $\lambda=2.4$, `50 ms` refractory). Parameters explicitly marked **`[4. Not yet experimentally validated]`** for real audio corpus tuning.
- **Metric G (Stereo):** `stereoCorrelation`, `sideEnergyRatio`, `midSideBalanceDb`, `lrBalance`; disabled (`0` validity, `0.0f`) on Mono (`numChannels == 1`) or `!frameHadCh1_`; `kValidStereoCorrelation = 0` on hard-panned signals ($E_L \le \epsilon$ or $E_R \le \epsilon$).

---

## 6. Metric H — S3 Hybrid Spectral Bank: Complete Equations & Verified Coefficients (Point Critique C, `OD-3`)

> **Mandatory Normative Disclaimer (Preserved Verbatim):**
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

### 6.1 Decimation & 8th-Order Butterworth Anti-Aliasing LPF ($f_c = 300\text{ Hz}$)

#### Exact Sample-Rate Parameters & Verified Amplitude Response (`[1. Mathematically established]`)
| Input $F_s$ (`Hz`) | Decimation $D$ | $F_{s,\text{lf}}$ (`Hz`) | Post-Decim Nyquist (`Hz`) | Gain @ `25.12 Hz` (`dB`) | Gain @ `158.49 Hz` (`dB`) | Gain @ `177.83 Hz` (`dB`) | Gain @ `300 Hz` (`dB`) | Gain @ `1200 Hz` (`dB`) | Lowest Alias $(F_{s,\text{lf}}-177.8\text{ Hz})$ (`dB`) |
|---|---|---|---|---|---|---|---|---|---|
| `44,100` | `16` | `2,756.25` | `1,378.125` | `0.000000` | `-0.000160` | `-0.001007` | `-3.0103` | `-96.49` | `-150.25` |
| `48,000` | `16` | `3,000.00` | `1,500.000` | `0.000000` | `-0.000160` | `-0.001007` | `-3.0103` | `-96.46` | `-156.54` |
| `88,200` | `32` | `2,756.25` | `1,378.125` | `0.000000` | `-0.000160` | `-0.001008` | `-3.0103` | `-96.37` | `-149.67` |
| `96,000` | `32` | `3,000.00` | `1,500.000` | `0.000000` | `-0.000160` | `-0.001008` | `-3.0103` | `-96.36` | `-155.95` |
| `176,400` | `64` | `2,756.25` | `1,378.125` | `0.000000` | `-0.000160` | `-0.001009` | `-3.0103` | `-96.34` | `-149.53` |
| `192,000` | `64` | `3,000.00` | `1,500.000` | `0.000000` | `-0.000160` | `-0.001009` | `-3.0103` | `-96.34` | `-155.80` |

- **Droop Verification (Point 5.2):** Inside the passband centers `25.12..158.49 Hz` (`25..160 Hz` target), worst-case LPF droop is **`-0.000160 dB` (< `0.001 dB` confirmed)**. At the upper `-3 dB` edge of Band 8 (`177.83 Hz`), droop is `-0.001007..-0.001009 dB` ($\approx 0.001\text{ dB}$).

#### Reproducible LPF Design Equations (`4` Cascaded DF-II-T `double` Biquads)
With $K = 2 F_s$, $\omega_c = K \tan(\pi \cdot 300.0 / F_s)$, and analog angles $\theta_k = \frac{\pi(2k + 9)}{16}$ for $k \in \{0, 1, 2, 3\}$:
$$c_0 = K^2 - 2 K \omega_c \cos\theta_k + \omega_c^2, \quad c_1 = -2K^2 + 2\omega_c^2, \quad c_2 = K^2 + 2 K \omega_c \cos\theta_k + \omega_c^2$$
$$b_0 = b_2 = \frac{\omega_c^2}{c_0}, \quad b_1 = 2 b_0, \quad a_1 = \frac{c_1}{c_0}, \quad a_2 = \frac{c_2}{c_0}$$

Minimum pole distance to unit circle across all rates (`192 kHz` $k=0$): `1 - |p| = 1.913e-3` (fully stable in 53-bit IEEE-754 `double`). Exact coefficients (`b0, b1, b2, a1, a2`) computed from these equations:
- **`44,100 Hz`:**
  - `S0`: `b=[4.528909205278e-4, 9.057818410555e-4, 4.528909205278e-4]`, `a=[1, -1.981653951536, 0.9834655152184]`
  - `S1`: `b=[4.460767097757e-4, 8.921534195513e-4, 4.460767097757e-4]`, `a=[1, -1.951837925091, 0.9536222319297]`
  - `S2`: `b=[4.409982910082e-4, 8.819965820164e-4, 4.409982910082e-4]`, `a=[1, -1.929616970415, 0.9313809635789]`
  - `S3`: `b=[4.382977989193e-4, 8.765955978386e-4, 4.382977989193e-4]`, `a=[1, -1.917800790014, 0.9195539812093]`
- **`48,000 Hz`:**
  - `S0`: `b=[3.825518347624e-4, 7.651036695249e-4, 3.825518347624e-4]`, `a=[1, -1.983267807661, 0.9847980149996]`
  - `S1`: `b=[3.772533853611e-4, 7.545067707222e-4, 3.772533853611e-4]`, `a=[1, -1.955798996448, 0.9573080099893]`
  - `S2`: `b=[3.732962420737e-4, 7.465924841473e-4, 3.732962420737e-4]`, `a=[1, -1.935283933706, 0.9367771186739]`
  - `S3`: `b=[3.711890773980e-4, 7.423781547961e-4, 3.711890773980e-4]`, `a=[1, -1.924359736024, 0.9258444923331]`
- **`88,200 Hz`:**
  - `S0`: `b=[1.137055677232e-4, 2.274111354463e-4, 1.137055677232e-4]`, `a=[1, -1.991241731545, 0.9916965538157]`
  - `S1`: `b=[1.128399292974e-4, 2.256798585947e-4, 1.128399292974e-4]`, `a=[1, -1.976082444340, 0.9765338040572]`
  - `S2`: `b=[1.121862509689e-4, 2.243725019378e-4, 1.121862509689e-4]`, `a=[1, -1.964635057966, 0.9650838029698]`
  - `S3`: `b=[1.118356314140e-4, 2.236712628281e-4, 1.118356314140e-4]`, `a=[1, -1.958494916339, 0.9589422588647]`
- **`96,000 Hz`:**
  - `S0`: `b=[9.601200003839e-5, 1.920240000768e-4, 9.601200003839e-5]`, `a=[1, -1.991984496327, 0.9923685443267]`
  - `S1`: `b=[9.533980240453e-5, 1.906796048091e-4, 9.533980240453e-5]`, `a=[1, -1.978038247268, 0.9784196064779]`
  - `S2`: `b=[9.483164948663e-5, 1.896632989733e-4, 9.483164948663e-5]`, `a=[1, -1.967495474138, 0.9678748007357]`
  - `S3`: `b=[9.455889166847e-5, 1.891177833369e-4, 9.455889166847e-5]`, `a=[1, -1.961836500834, 0.9622147364009]`
- **`176,400 Hz`:**
  - `S0`: `b=[2.848633371423e-5, 5.697266742846e-5, 2.848633371423e-5]`, `a=[1, -1.995725458203, 0.9958394035374]`
  - `S1`: `b=[2.837725467119e-5, 5.675450934238e-5, 2.837725467119e-5]`, `a=[1, -1.988083484148, 0.9881969931666]`
  - `S2`: `b=[2.829433188971e-5, 5.658866377943e-5, 2.829433188971e-5]`, `a=[1, -1.982273992912, 0.9823871702395]`
  - `S3`: `b=[2.824965619562e-5, 5.649931239123e-5, 2.824965619562e-5]`, `a=[1, -1.979144056256, 0.9792570548813]`
- **`192,000 Hz`:**
  - `S0`: `b=[2.404945927265e-5, 4.809891854530e-5, 2.404945927265e-5]`, `a=[1, -1.996080596629, 0.9961767944662]`
  - `S1`: `b=[2.396481121364e-5, 4.792962242727e-5, 2.396481121364e-5]`, `a=[1, -1.989054894046, 0.9891507532906]`
  - `S2`: `b=[2.390042587505e-5, 4.780085175011e-5, 2.390042587505e-5]`, `a=[1, -1.983710976597, 0.9838065783002]`
  - `S3`: `b=[2.386572485355e-5, 4.773144970709e-5, 2.386572485355e-5]`, `a=[1, -1.980830827196, 0.9809262900951]`

---

### 6.2 Nine 6th-Order Butterworth Bandpass Filters ($m = -16 \dots -8$, `25..160 Hz`)

#### Reproducible Generation Equations (`Fs_lf in {2756.25, 3000.0} Hz`)
For band index $m \in \{-16 \dots -8\}$, $f_c = 1000 \cdot 10^{m/10}$, $f_1 = f_c \cdot 10^{-1/20}$, $f_2 = f_c \cdot 10^{+1/20}$, $K = 2 F_{s,\text{lf}}$, $\Omega_1 = K\tan(\pi f_1 / F_{s,\text{lf}})$, $\Omega_2 = K\tan(\pi f_2 / F_{s,\text{lf}})$, $\Omega_0^2 = \Omega_1\Omega_2$, $B = \Omega_2 - \Omega_1$.
From 3rd-order Butterworth roots ($p_0 = -1$, $p_1 = -\frac{1}{2} + j\frac{\sqrt{3}}{2}$):
- $r_A, r_B = \frac{1}{2}\big(B p_1 \pm \sqrt{(B p_1)^2 - 4\Omega_0^2}\big)$
- Real quadratic pairs $(\alpha_j, \beta_j) \in \{(B, \Omega_0^2),\; (-2\operatorname{Re}(r_A), |r_A|^2),\; (-2\operatorname{Re}(r_B), |r_B|^2)\}$ ($j \in \{0, 1, 2\}$):
$$c_{0,j} = K^2 + \alpha_j K + \beta_j, \quad b_{0,j} = -b_{2,j} = \frac{B K}{c_{0,j}}, \quad b_{1,j} = 0, \quad a_{1,j} = \frac{-2K^2 + 2\beta_j}{c_{0,j}}, \quad a_{2,j} = \frac{K^2 - \alpha_j K + \beta_j}{c_{0,j}}$$
Finally divide $b_{0,0}, b_{2,0}$ of section $S_0$ by $|H(e^{j 2\pi f_c / F_{s,\text{lf}}})|$ so peak gain at $f_c$ equals $1.0$ ($0.0000\text{ dB}$).

#### Exact Verification Table (`[1. Mathematically established]`, computed for `Fs_lf = 3000.0 Hz` & `2756.25 Hz`)
| Band (`m`) | $f_c$ (`Hz`) | $[f_1, f_2]$ (`Hz`) | $f_c$ (`dB`) | $f_1 / f_2$ (`dB`) | $-1/3 / +1/3\text{ oct}$ (`3k Hz`) | $-1 / +1\text{ oct}$ (`3k Hz`) | `ENBW/BW` (`dB`) | `min(1-|p|)` (`3k / 2.756k`) |
|---|---|---|---|---|---|---|---|---|
| `0 (-16)` | `25.12` | `[22.39, 28.18]` | `0.0000` | `-3.010` | `-18.30 / -18.30` | `-48.77 / -48.79` | `1.04719 (+0.2003)` | `0.00273 / 0.00297` |
| `1 (-15)` | `31.62` | `[28.18, 35.48]` | `0.0000` | `-3.010` | `-18.30 / -18.30` | `-48.77 / -48.80` | `1.04719 (+0.2002)` | `0.00343 / 0.00374` |
| `2 (-14)` | `39.81` | `[35.48, 44.67]` | `0.0000` | `-3.010` | `-18.29 / -18.31` | `-48.76 / -48.82` | `1.04718 (+0.2002)` | `0.00432 / 0.00470` |
| `3 (-13)` | `50.12` | `[44.67, 56.23]` | `0.0000` | `-3.010` | `-18.29 / -18.31` | `-48.76 / -48.85` | `1.04717 (+0.2002)` | `0.00544 / 0.00592` |
| `4 (-12)` | `63.10` | `[56.23, 70.79]` | `0.0000` | `-3.010` | `-18.29 / -18.32` | `-48.75 / -48.89` | `1.04716 (+0.2001)` | `0.00684 / 0.00745` |
| `5 (-11)` | `79.43` | `[70.79, 89.13]` | `0.0000` | `-3.010` | `-18.28 / -18.33` | `-48.73 / -48.95` | `1.04713 (+0.2000)` | `0.00861 / 0.00937` |
| `6 (-10)` | `100.00` | `[89.13, 112.20]` | `0.0000` | `-3.010` | `-18.27 / -18.34` | `-48.71 / -49.06` | `1.04710 (+0.1999)` | `0.01084 / 0.01179` |
| `7 (-9)` | `125.89` | `[112.20, 141.25]` | `0.0000` | `-3.010` | `-18.26 / -18.36` | `-48.66 / -49.22` | `1.04704 (+0.1996)` | `0.01363 / 0.01484` |
| `8 (-8)` | `158.49` | `[141.25, 177.83]` | `0.0000` | `-3.010` | `-18.23 / -18.40` | `-48.60 / -49.50` | `1.04694 (+0.1992)` | `0.01716 / 0.01867` |

*(At `2756.25 Hz`: `fc = 0.0000 dB`, `f1/f2 = -3.010 dB`, `-1/3..+1/3 = -18.22..-18.42 dB`, `-1..+1 oct = -48.57..-49.63 dB`, `ENBW/BW = 1.04690..1.04719 (+0.1990..+0.2003 dB)`. Minimum pole distance `0.00273` (`2.73e-3`) replaces Rev 3's `0.006` estimate and yields $\sim 10^{12}$ margin above `double` quantization noise floor.)*

#### Exact Verification of Claims (Point 5.2)
- `0 dB` at $f_c$, `-3.01 dB` at $f_1/f_2$, $\approx -18.30\text{ dB}$ at $\pm 1/3\text{ oct}$ (`-18.22..-18.42`), $\approx -48.78\text{ dB}$ at $\pm 1\text{ oct}$ (`-48.57..-49.63`), `ENBW = pi/3 * BW` (`+0.200 dB`): **Mathematically demonstrated**.
- `Droop < 0.001 dB`: **Confirmed** across `25.12..158.49 Hz` (`-0.000160 dB` max); exact **`-0.00101 dB`** at upper band-8 edge `177.83 Hz`.
- `11x CPU reduction at 192 kHz`: **CORRECTED to `6.11x`** on the LF filter subsystem (`51.84M -> 8.49M MAC/s`, saving `43.35M MAC/s` per stereo track; `1.78x` total pipeline reduction `99.07M -> 55.72M MAC/s`).

### 6.3 Exact Verified Bandpass Biquad Coefficients (`b1 = 0`, `a0 = 1`, `double`) & Numerical Tolerance
- **Numerical Tolerance (`[1. Mathematically established]`):** With minimum pole distance `1 - |p| = 0.00273` (`2.73e-3` at `25.12 Hz` / `3000 Hz`) and `53`-bit IEEE-754 `double` mantissa (`eps = 2.22e-16`), DF-II-T coefficient sensitivity and state round-off stay $< 10^{-11}$ (`<< 0.001 dB`); practical amplitude verification tolerance is `±0.02 dB` at $f_c$ and `±0.03 dB` at $f_1/f_2$.

#### `Fs_lf = 3000.0 Hz` (`48 kHz` / `96 kHz` / `192 kHz`)
- `m=-16 (25.12 Hz)`: `S0 b0=-b2=6.033652703244e-3, a1=-1.985182305902, a2=0.9879326945935`; `S1 b0=-b2=6.054492429463e-3, a1=-1.992289032871, a2=0.9945487708612`; `S2 b0=-b2=6.049163037269e-3, a1=-1.989980334302, a2=0.9933481046872`
- `m=-15 (31.62 Hz)`: `S0 b0=-b2=7.584124450268e-3, a1=-1.980480034289, a2=0.9848317510995`; `S1 b0=-b2=7.617391170846e-3, a1=-1.989563277173, a2=0.9931418039112`; `S2 b0=-b2=7.608267439947e-3, a1=-1.986301348943, a2=0.9916334468040`
- `m=-14 (39.81 Hz)`: `S0 b0=-b2=9.529241887464e-3, a1=-1.974059421229, a2=0.9809415162251`; `S1 b0=-b2=9.582440635408e-3, a1=-1.985707444206, a2=0.9913730144193`; `S2 b0=-b2=9.566632525960e-3, a1=-1.981039998155, a2=0.9894794886292`
- `m=-13 (50.12 Hz)`: `S0 b0=-b2=1.196729102203e-2, a1=-1.965188371647, a2=0.9760654179559`; `S1 b0=-b2=1.205255179417e-2, a1=-1.980183172741, a2=0.9891500160064`; `S2 b0=-b2=1.202481571429e-2, a1=-1.973423329065, a2=0.9867753839088`
- `m=-12 (63.10 Hz)`: `S0 b0=-b2=1.501981030997e-2, a1=-1.952783420537, a2=0.9699603793801`; `S1 b0=-b2=1.515682784451e-2, a1=-1.972171738408, a2=0.9863571129183`; `S2 b0=-b2=1.510753555047e-2, a1=-1.962271670198, a2=0.9833834472509`
- `m=-11 (79.43 Hz)`: `S0 b0=-b2=1.883640697607e-2, a1=-1.935230880360, a2=0.9623271860479`; `S1 b0=-b2=1.905733565045e-2, a1=-1.960422314581, a2=0.9828494772737`; `S2 b0=-b2=1.896860968796e-2, a1=-1.945779496370, a2=0.9791334550093`
- `m=-10 (100.00 Hz)`: `S0 b0=-b2=2.360019177200e-2, a1=-1.910117956733, a2=0.9527996164560`; `S1 b0=-b2=2.395787995614e-2, a1=-1.943018753696, a2=0.9784458001934`; `S2 b0=-b2=2.379618461008e-2, a1=-1.921181639991, a2=0.9738163580403`
- `m=-9 (125.89 Hz)`: `S0 b0=-b2=2.953369415949e-2, a1=-1.873833922504, a2=0.9409326116810`; `S1 b0=-b2=3.011570789257e-2, a1=-1.917024394031, a2=0.9729188687871`; `S2 b0=-b2=2.981754253226e-2, a1=-1.884252335181, a2=0.9671779250976`
- `m=-8 (158.49 Hz)`: `S0 b0=-b2=3.690497080980e-2, a1=-1.820992160781, a2=0.9261900583804`; `S1 b0=-b2=3.785783973648e-2, a1=-1.877949552343, a2=0.9659831429970`; `S2 b0=-b2=3.730190671358e-2, a1=-1.828571979004, a2=0.9589135144353`

#### `Fs_lf = 2756.25 Hz` (`44.1 kHz` / `88.2 kHz` / `176.4 kHz`)
- `m=-16 (25.12 Hz)`: `S0 b0=-b2=6.563753495331e-3, a1=-1.983615999816, a2=0.9868724930093`; `S1 b0=-b2=6.588502913220e-3, a1=-1.991391669815, a2=0.9940680249318`; `S2 b0=-b2=6.582016207328e-3, a1=-1.988773710886, a2=0.9927621023317`
- `m=-15 (31.62 Hz)`: `S0 b0=-b2=8.249325904962e-3, a1=-1.978349690932, a2=0.9835013481901`; `S1 b0=-b2=8.288857884579e-3, a1=-1.988299438426, a2=0.9925373719364`; `S2 b0=-b2=8.277704638989e-3, a1=-1.984583135081, a2=0.9908971772908`
- `m=-14 (39.81 Hz)`: `S0 b0=-b2=1.036328907795e-2, a1=-1.971127952817, a2=0.9792734218441`; `S1 b0=-b2=1.042655484010e-2, a1=-1.983904477783, a2=0.9906132900315`; `S2 b0=-b2=1.040714171115e-2, a1=-1.978562691705, a2=0.9885549494971`
- `m=-13 (50.12 Hz)`: `S0 b0=-b2=1.301196801285e-2, a1=-1.961105810666, a2=0.9739760639743`; `S1 b0=-b2=1.311345778939e-2, a1=-1.977579021230, a2=0.9881954111932`; `S2 b0=-b2=1.307923583806e-2, a1=-1.969809712397, a2=0.9856153109108`
- `m=-12 (63.10 Hz)`: `S0 b0=-b2=1.632663666771e-2, a1=-1.947029499511, a2=0.9673467266646`; `S1 b0=-b2=1.648992241328e-2, a1=-1.968366567389, a2=0.9851580672154`; `S2 b0=-b2=1.642881586032e-2, a1=-1.956944793484, a2=0.9819293014509`
- `m=-11 (79.43 Hz)`: `S0 b0=-b2=2.046857069034e-2, a1=-1.927028422653, a2=0.9590628586193`; `S1 b0=-b2=2.073222599098e-2, a1=-1.954804000766, a2=0.9813439542514`; `S2 b0=-b2=2.062172586589e-2, a1=-1.937855627865, a2=0.9773131596681`
- `m=-10 (100.00 Hz)`: `S0 b0=-b2=2.563468176637e-2, a1=-1.898303665288, a2=0.9487306364673`; `S1 b0=-b2=2.606228304452e-2, a1=-1.934648953996, a2=0.9765560989124`; `S2 b0=-b2=2.586001580450e-2, a1=-1.909308588163, a2=0.9715419232861`
- `m=-9 (125.89 Hz)`: `S0 b0=-b2=3.206354698401e-2, a1=-1.856669268395, a2=0.9358729060320`; `S1 b0=-b2=3.276079459868e-2, a1=-1.904466585823, a2=0.9705474681488`; `S2 b0=-b2=3.238626193535e-2, a1=-1.866370264999, a2=0.9643432965139`
- `m=-8 (158.49 Hz)`: `S0 b0=-b2=4.004147725868e-2, a1=-1.795895595963, a2=0.9199170454826`; `S1 b0=-b2=4.118598868164e-2, a1=-1.859015185231, a2=0.9630070744621`; `S2 b0=-b2=4.048493687049e-2, a1=-1.801571917090, a2=0.9553933726686`

### 6.4 Rigorous S3 Anti-Aliasing Protocol & Alias-Zone Calculations (Correction C)

1. **Why a `1200 Hz` Single-Tone Check Is Insufficient (`[1. Mathematically established]`):**
   After decimation by $D \in \{16, 32, 64\}$, $F_{s,\text{lf}} \in \{2756.25, 3000.0\}\text{ Hz}$ gives post-decimation Nyquist $F_{s,\text{lf}}/2 \in \{1378.125, 1500.0\}\text{ Hz}$. Therefore **`1200 Hz` does NOT alias into `[22.39, 177.83] Hz`** — it sits inside the baseband below Nyquist and is merely rejected by the bandpass filters! True aliasing into the 9 LF bands (`[22.39, 177.83] Hz`) originates ONLY from frequencies around integer multiples $k \cdot F_{s,\text{lf}}$ ($k = 1 \dots \lfloor D/2 \rfloor$):
   $$f_{\text{alias\_zone}}(k, [f_1, f_2]) = k \cdot F_{s,\text{lf}} \pm [22.39,\; 177.83]\text{ Hz}$$
2. **Exact Calculated Alias Frequencies & 8th-Order LPF Attenuation Across All 6 Sample Rates (`[1. Mathematically established]`):**

| $F_s$ (`Hz`) | $D$ | $F_{s,\text{lf}}$ (`Hz`) | Worst-Case $k=1$ Lower Edge ($F_{s,\text{lf}} - 177.83\text{ Hz}$) | $k=1$ Center ($F_{s,\text{lf}} - f_c$) (`25 Hz` band) | $k=1$ Upper ($F_{s,\text{lf}} + 177.83\text{ Hz}$) | $k=2$ Edge ($2F_{s,\text{lf}} - 177.83\text{ Hz}$) | Broadband White Alias Leakage @ `158.5 Hz` |
|---|---|---|---|---|---|---|---|
| `44,100` | `16` | `2,756.25` | `2,578.42 Hz`: **`-150.25 dB`** | `2,731.13 Hz`: **`-154.35 dB`** | `2,934.08 Hz`: **`-159.47 dB`** | `5,334.67 Hz`: **`-203.45 dB`** | **`-150.17 dB`** |
| `48,000` | `16` | `3,000.00` | `2,822.17 Hz`: **`-156.54 dB`** | `2,974.88 Hz`: **`-160.29 dB`** | `3,177.83 Hz`: **`-165.00 dB`** | `5,822.17 Hz`: **`-209.55 dB`** | **`-156.32 dB`** |
| `88,200` | `32` | `2,756.25` | `2,578.42 Hz`: **`-149.67 dB`** | `2,731.13 Hz`: **`-153.69 dB`** | `2,934.08 Hz`: **`-158.71 dB`** | `5,334.67 Hz`: **`-200.84 dB`** | **`-149.56 dB`** |
| `96,000` | `32` | `3,000.00` | `2,822.17 Hz`: **`-155.95 dB`** | `2,974.88 Hz`: **`-159.63 dB`** | `3,177.83 Hz`: **`-164.25 dB`** | `5,822.17 Hz`: **`-206.92 dB`** | **`-155.70 dB`** |
| `176,400` | `64` | `2,756.25` | `2,578.42 Hz`: **`-149.53 dB`** | `2,731.13 Hz`: **`-153.53 dB`** | `2,934.08 Hz`: **`-158.52 dB`** | `5,334.67 Hz`: **`-200.21 dB`** | **`-149.41 dB`** |
| `192,000` | `64` | `3,000.00` | `2,822.17 Hz`: **`-155.80 dB`** | `2,974.88 Hz`: **`-159.47 dB`** | `3,177.83 Hz`: **`-164.06 dB`** | `5,822.17 Hz`: **`-206.28 dB`** | **`-155.55 dB`** |

3. **Passband Amplitude & Phase Behavior (`25..160 Hz`):**
   - Amplitude droop of the LPF across `25.12..158.49 Hz` is $\le 0.00016\text{ dB}$; combined with the 6th-order Butterworth BPF (`0.000 dB` @ $f_c$, `-3.01 dB` @ edges).
   - **Phase behavior:** Both the 8th-order LPF and 6th-order BPF exhibit nonlinear phase / frequency-dependent group delay ($\tau_{90\%} \approx 121\text{ ms}$ @ `25 Hz` down to $\approx 19\text{ ms}$ @ `158.5 Hz`). By Parseval's theorem, phase nonlinearity preserves steady-state RMS band energy accurately while smearing sub-20 ms impulses across filter decay.
4. **How to Avoid Confusing Genuine LF Energy with Aliased HF Energy:**
   - **Stimulus isolation:** Inject strictly HF-only signals (`f_in >= 2000 Hz` fixed tones at $k \cdot F_{s,\text{lf}} \pm \{f_1, f_c, f_2\}$, swept sines `[500 Hz .. 0.49 Fs]`, and broadband white noise **high-pass filtered at `500 Hz` (`> 140 dB` stopband below `180 Hz`)**). Because input energy in `[22, 178] Hz` is `< -140 dBFS`, **any** energy detected in bands `0..8` above `-120 dBFS` is unambiguously aliased HF energy!
   - **Differential reference check:** Feed the identical HF stimulus through an **undecimated** 6th-order BPF bank running at full $F_s$; genuine bandpass skirt leakage appears equally in both, whereas decimation aliasing appears *only* in the decimated S3 output.
5. **Pass/Fail Thresholds:**
   - LPF attenuation at $F_{s,\text{lf}} - 177.83\text{ Hz}$: $\ge 140\text{ dB}$ (`-149.5..-156.5 dB` expected).
   - Residual aliased energy in **every** LF band `0..8` under `0 dBFS` fixed tones (`k=1, 2, ...`), sweeps (`500 Hz..Fs/2`), and `>500 Hz` white noise across all 6 sample rates: **`<= -120.0 dBFS`** (analyzer floor, clearing with `~29 dB` theoretical safety margin — **no design change to 8th-order LPF `@ 300 Hz` needed**).
