# MIXING DOCTOR — PHASE 0.4.1 DSP SPECIFICATION (REV 3)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz` (defensive clamp `[8000, 384000]`)
- **Supported Channels:** Mono (`1`) and Stereo (`2`), including dynamic Stereo ↔ Mono transitions
- **Status:** **SPECIFICATION ONLY — NO IMPLEMENTATION AUTHORIZED**

### Epistemic Classification Tags
- `[1. Mathematically established]`
- `[2. Supported by a published standard]`
- `[3. Proposed engineering choice]`
- `[4. Not yet experimentally validated]`

---

## 1. Execution Boundary & Sample Sanitization

- **[3. Proposed engineering choice]** All Phase 0.4.1 DSP executes strictly on the non-real-time worker threads (`TrackRuntime::workerLoop`, `MasterRuntime::workerLoop`) under `dspMutex_`.
- Audio callback threads (`tapAudioFloat` / `tapAudioDouble`) perform **zero** DSP, **zero** heap allocations, **zero** locks, and maintain **0 samples** of plugin latency (`setLatencySamples(0)`).
- Every input sample $s$ is sanitized **before** all DSP blocks (`if (!std::isfinite(s)) { ++nonFiniteSampleCount; s = 0.0f; }`) so `NaN` / `±Inf` never poison IIR/FIR/FFT state.
- Stateful IIR filters (K-weighting and Low-Frequency Butterworth bank) execute in IEEE-754 `double` precision using Direct Form II Transposed to prevent pole quantization drift and limit cycles at `192 kHz`.

---

## 2. Metric A & Metric B — RMS, Momentary RMS, and Sample Peak

- **Frame RMS (`[1. Mathematically established]`):** For $N > 0$ drained samples on channel $c \in \{0, 1\}$:
  $$P_c = \frac{1}{N}\sum_{i=0}^{N-1} x_c[i]^2, \qquad \text{rmsDb}[c] = \max\!\left(-120.0,\; 10\log_{10}(\max(P_c, 10^{-12}))\right)$$
- **Momentary 400 ms Sliding RMS (`[3. Proposed engineering choice]`):** Four $100\text{ ms}$ sub-block energy slots ($N_{\text{step}} = \text{round}(0.100 \cdot F_s)$) yield `momentaryRmsDb[2]` free of 66 ms worker-tick jitter.
- **Sample Peak (`[1. Mathematically established]`):**
  $$\text{pk}_c = \max_{0 \le i < N} |x_c[i]|, \qquad \text{peakDb}[c] = \max\!\left(-120.0,\; 20\log_{10}(\max(\text{pk}_c, 10^{-6}))\right)$$
- **Mono handling:** Compute channel `0` only; retain `rmsDb[1] = rmsDb[0]` and `peakDb[1] = peakDb[0]` strictly as dual-mono UI display copies while `numChannels == 1` preserves true mono semantics.

---

## 3. Metric C — True Peak (Correction D — Revalidated)

- **[2. Supported by a published standard]** ITU-R BS.1770-4 Annex 2 specifies estimating continuous-time inter-sample peaks (`dBTP`) using a 4x oversampling polyphase FIR interpolator (48 coefficients across 4 polyphase branches, 12 taps per phase).
- **[3. Proposed engineering choice — Uniform 4x Default (`OD-5`)]** Apply uniform **4x oversampling at all supported sample rates (`44.1..192 kHz`)** initially. Claims that `samplePeak == truePeak` at `176.4/192 kHz` or that `1x/2x` is sufficient are explicitly **rejected** because signals containing energy near $F_s/4..F_s/2$ still exhibit inter-sample overshoot (e.g., $+3.01\text{ dB}$ at $F_s/4, 45^\circ$ phase) at any sample rate (`[1. Mathematically established]`).

### 3.1 Coefficient Sourcing, Phase Indexing, and Integer-Sample Phase
- **Coefficient Source:** The implementation MUST transcribe verbatim the **48 published coefficients from ITU-R BS.1770-4 Annex 2, Table 4** (`12` taps × `4` polyphase branches $p \in \{0, 1, 2, 3\}$), NOT invent coefficients or rely solely on branch sum = 1.0 (`DC` unity is necessary but insufficient to validate stopband attenuation and passband ripple).
- **Order & Indexing Convention:** For input history $x[n - k]$ ($k = 0 \dots 11$), polyphase branch $p \in \{0,1,2,3\}$ computes:
  $$y_p[n] = \sum_{k=0}^{11} h_p[k]\, x[n - k]$$
  where $h_p[k] = H[4k + p]$ (or the exact reversed convolution order verified directly against Table 4 impulse response symmetry).
- **Important Correction on Phase 0 & Even-Length 48-Tap Symmetry:**
  - Do **not** assume a symmetric 48-tap FIR filter has an exact integer-delay unit-impulse branch `[0,...,1,...,0]`. A symmetric 48-tap prototype ($h[n] = h[47-n]$) has group delay $23.5$ oversampled samples ($5.875$ input samples), meaning fractional phase offsets apply across branches, OR if Table 4 uses a 48-tap asymmetric/zero-padded Nyquist layout, Phase 0's exact taps MUST be checked directly against the published Table 4 text during implementation.
  - **Mandatory Invariant Safeguard (`[1. Mathematically established]`):** Because `TruePeak >= SamplePeak` must hold universally regardless of phase-grid alignment, the detector MUST compute:
    $$\text{truePeakLinear}_c = \max\!\left(\max_{0 \le i < N} |x_c[i]|,\; \max_{0 \le i < N, \, p \in \{0..3\}} |y_{c,p}[i]|\right)$$
    $$\text{truePeakDb}[c] = \max\!\left(-120.0,\; 20\log_{10}(\max(\text{truePeakLinear}_c, 10^{-6}))\right)$$
- **Group Delay, Startup, End-of-Stream, Reset, and Discontinuities:**
  - Filter delay is $\approx 5.875\text{..}6.0$ input samples ($\sim 0.125\text{ ms}$ @ 48 kHz; $\sim 0.031\text{ ms}$ @ 192 kHz) — strictly on the worker thread (**0 audio latency**).
  - Delay lines (`12` samples per channel, doubled to `24` for wrap-free reads) are zero-initialized in `prepare()` and `reset()`.
  - Because zero-padded startup on a non-zero step ($0 \to +1.0$) represents a discontinuous signal, Gibbs overshoot ($\approx +0.8\text{..}+1.5\text{ dBTP}$) is physically expected.
  - On end-of-stream flush (tests/offline tail), optionally push 12 trailing zeros to observe full impulse tail; during continuous streaming, delay state carries across normal blocks.
  - On SPSC ring-buffer drop discontinuity (`droppedAudioSamples` delta $> 0$), zero the FIR delay lines to prevent bogus interpolation spikes across missing audio.
- **[4. Not yet experimentally validated]** No ITU-R BS.1770-4 Annex 2 compliance is claimed until verbatim Table 4 coefficients are transcribed and verified against ITU/EBU reference signals across `44.1..192 kHz` (including near-Nyquist and $F_s/4$ inter-sample peaks).

---

## 4. Metric D — Crest Factor

- **[1. Mathematically established]**
  $$\text{crestSampleDb}[c] = \text{peakDb}[c] - \text{rmsDb}[c], \qquad \text{crestTruePeakDb}[c] = \text{truePeakDb}[c] - \text{rmsDb}[c]$$
- **[3. Proposed engineering choice]** Validity bit `kValidCrest = 0` when frame is silent (`rmsDb < -70.0f` or `peakDb < -70.0f`), outputting `0.0f` rather than noisy floor differences.

---

## 5. Metric E — Loudness & LRA (Corrections A & E, OD-1, OD-2, OD-6)

### 5.1 K-Weighting Filter (`OD-6`)
- **[2. Supported by a published standard]** Two cascaded 2nd-order IIR filters in `double` precision Direct Form II Transposed:
  - **Stage 1 (Acoustic Head Shelf):** $f_0 = 1681.974450955533\text{ Hz}$, $G = +3.999843853973347\text{ dB}$, $Q = 0.7071752369554196$.
  - **Stage 2 (RLB High-Pass):** $f_0 = 38.13547087602444\text{ Hz}$, $Q = 0.5003270373238773$.
- **Exact `48 kHz` vs Other Sample Rates (`OD-6`):**
  - At $F_s = 48000\text{ Hz}$, use exact published ITU-R BS.1770-4 Table 1 & Table 2 coefficients (`b2 = [1.0, -2.0, 1.0]`, unnormalized by $a_0 \approx 1.004995$, $+0.0433\text{ dB}$ passband offset).
  - For $F_s \in \{44100, 88200, 96000, 176400, 192000\}\text{ Hz}$, compute analytical bilinear coefficients from $(f_0, G, Q, F_s)$ keeping Stage 2 numerator `[1.0, -2.0, 1.0]` for consistency with 48 kHz (`[3. Proposed engineering choice]`).
  - **[1. Mathematically established]** Analytical magnitude deviation relative to 48 kHz across $50\text{ Hz}\dots 15\text{ kHz}$ is $\le 0.0045\text{ dB}$ @ 44.1 kHz, $\le 0.025\text{ dB}$ @ 96 kHz, and $\le 0.036\text{ dB}$ @ 192 kHz (whereas normalizing Stage 2 by $1/a_0$ shifts 48 kHz by $-0.0433\text{ dB}$).
  - **[4. Not yet experimentally validated]** Bilinear scaling alone does not prove BS.1770-4 compliance at non-48 kHz rates (especially near $20\text{ kHz}$ warping); EBU/ITU verification at all 6 sample rates is required.

### 5.2 Channel Summation and the `-0.691` Offset (Corrected)
- **[2. Supported by a published standard]** + **[1. Mathematically established]**
  $$L_K = -0.691 + 10\log_{10}\!\left(\sum_{i=0}^{C-1} G_i z_i\right), \quad G_0 = 1.0\text{ (Mono)}, \; G_L = G_R = 1.0\text{ (Stereo)}$$
  BS.1770-4 **sums** channel mean-square powers $z_i$ rather than averaging them. For a $1\text{ kHz}$ sine with peak amplitude $1.0$ ($0\text{ dBFS}$ peak), raw mean square is $z_{\text{raw}} = 0.5$ ($-3.0103\text{ dBFS}$):
  1. **Under Unity K-Weighting Gain ($|H_K(1\text{ kHz})| = 1.0$, $0\text{ dB}$):**
     - **Mono ($C=1$):** $L_K = -0.691 + 10\log_{10}(0.5) = -3.7013\text{ LUFS} \approx \mathbf{-3.70\text{ LUFS}}$.
     - **Stereo dual-mono ($C=2, L=R$):** $L_K = -0.691 + 10\log_{10}(0.5 + 0.5) = -0.6910\text{ LUFS} \approx \mathbf{-0.69\text{ LUFS}}$.
     - Difference $= +10\log_{10}(2) = +3.0103\text{ LU}$ strictly from 2-channel power summation.
  2. **Under Full BS.1770-4 K-Weighting Cascade (Stage 1 + Stage 2 @ 48 kHz):**
     At $997\text{ Hz}$, $|H_K| = +0.6910\text{ dB}$ (Stage 1: $+0.6604\text{ dB}$, Stage 2: $+0.0306\text{ dB}$); at $1000\text{ Hz}$, $|H_K| = +0.6977\text{ dB}$. The `-0.691` offset in BS.1770-4 cancels this $+0.691\text{ dB}$ filter gain:
     - **$997\text{ Hz}$, $0\text{ dBFS}$ peak:** Mono $= \mathbf{-3.0103\text{ LUFS}}$, Stereo dual-mono $= \mathbf{0.0000\text{ LUFS}}$.
     - **$1000\text{ Hz}$, $0\text{ dBFS}$ peak:** Mono $= \mathbf{-3.0036\text{ LUFS}}$, Stereo dual-mono $= \mathbf{+0.0067\text{ LUFS}}$.
  - **Rule:** NEVER introduce arbitrary calibration offsets, and NEVER sum duplicated ch1 on Mono tracks (`numChannels == 1`).

### 5.3 Momentary ($M$), Short-Term ($S$), Integrated ($I$), and `LRA`
- **Momentary ($M$):** $400\text{ ms}$ sliding window (4 consecutive $100\text{ ms}$ sub-blocks, **$100\text{ ms}$ hop**, 75% overlap). Invalid before $400\text{ ms}$. (`[2. Supported by a published standard]`)
- **Short-Term ($S$):** $3.0\text{ s}$ sliding window (30 consecutive $100\text{ ms}$ sub-blocks, **$100\text{ ms}$ hop**, 96.7% overlap). Invalid before $3.0\text{ s}$. (`[2. Supported by a published standard]`)
- **Integrated Loudness ($I$, EBU Tech 3341 / BS.1770-4):** Computed over overlapping $400\text{ ms}$ blocks ($100\text{ ms}$ hop):
  1. Absolute gate: $J_{\text{abs}} = \{j : l_j > -70.0\text{ LUFS}\}$. If $J_{\text{abs}} = \emptyset$, `kValidLufsIntegrated = 0`.
  2. Relative threshold: $\Gamma_r = -0.691 + 10\log_{10}\!\left(\frac{1}{|J_{\text{abs}}|}\sum_{j\in J_{\text{abs}}} z_j\right) - 10.0$.
  3. Relative gate: $J_{\text{rel}} = \{j : l_j > \Gamma_r \land l_j > -70.0\} \implies L_I = -0.691 + 10\log_{10}\!\left(\frac{1}{|J_{\text{rel}}|}\sum_{j\in J_{\text{rel}}} z_j\right)$.
- **Loudness Range (`LRA`, EBU Tech 3342 — Correction E):**
  - Distinct from Integrated $I$: operates on **$3.0\text{ s}$ Short-Term blocks** ($100\text{ ms}$ hop, `2.9 s` overlap), NOT $400\text{ ms}$ blocks!
  - Step 1 (Absolute gate): Retain 3 s blocks $m$ with $L_S[m] \ge -70.0\text{ LUFS}$.
  - Step 2 (Ungated power & $-20\text{ LU}$ relative gate): Compute ungated mean power $P_{\text{abs}}$ over blocks $\ge -70.0\text{ LUFS}$; $\Gamma_{\text{LRA}} = -0.691 + 10\log_{10}(P_{\text{abs}}) - 20.0$. Keep blocks $L_S[m] \ge \max(-70.0, \Gamma_{\text{LRA}})$.
  - Step 3 (Percentiles & Definition): Over the sorted gated set $\{L_S\}$ of size $N_{\text{rel}}$, find 10th percentile $L_{10}$ and 95th percentile $L_{95}$ (`index = ceil(p * N_rel) - 1`); $\text{LRA} = L_{95} - L_{10}\text{ (LU)}$.
  - **Validity on Short Programs & Silence:** `< 3.0 s` active audio produces zero 3 s blocks (`kValidLra = 0`, `LRA = 0.0`). On programs `3.0..10.0 s` with `< 2` gated blocks, `kValidLra = 0`. Silence ($\le -70\text{ LUFS}$) yields no new blocks; prior valid LRA is preserved. Note that EBU Tech 3342 statistical stability assumes programs long enough for meaningful distribution (typically $\ge 10\text{ s}$); short programs (`3..5 s`) have coarse discrete quantile steps.
- **Fixed-Memory Histogram Approximation & Quantified Error (`[3. Proposed engineering choice]`):**
  - To guarantee $O(1)$ bounded RAM across multi-hour DAW sessions without dynamic allocations, store `I` ($0.05\text{ LU}$ bins over $[-70.0, +20.0]\text{ LUFS}$, $1800$ bins storing `{uint64_t count, double energySum}`, `28.8 KB`) and `LRA` ($0.05\text{ LU}$ bins, $1800$ bins storing `{uint64_t count, double energySum}`, `28.8 KB`).
  - **Explicit Approximation Error (`[1. Mathematically established]`):**
    - Bin quantization error per block on $P_{10}, P_{95}$, and near $\Gamma_r / \Gamma_{\text{LRA}}$ is $\le 0.05\text{ LU}$ on steady/long programs (`err = 0.038 LU` measured analytically on a 30 s 3-level test).
    - On short programs (`4.0 s`, `11` 3 s blocks), discrete quantile index rounding plus `0.05 LU` bin width can produce up to $\sim 0.20\text{ LU}$ difference vs unbinned `floor`/`ceil` interpolation.
    - Threshold boundary uncertainty: blocks within $\pm 0.05\text{ LU}$ of $\Gamma_r$ or $\Gamma_{\text{LRA}}$ may flip together if binned by bin center; explicitly documented as an **$O(1)$-memory engineering approximation**, NOT bit-exact unbinned reference Tech 3341/3342 until validated within $\pm 0.1\text{ LU}$ on official EBU vectors.
- **Scope & Transport Gating (`OD-1`, `OD-2`):**
  - `OD-1`: Run $M, S, I, \text{LRA}$ on BOTH `TrackRuntime` and `MasterRuntime`.
  - `OD-2`: Accumulate `I` and `LRA` ONLY when `playhead.isPlaying && !isBypassed`, while keeping `M` and `S` live whenever audio flows. **Consequence of stopping transport:** When `isPlaying` flips `false`, `I` and `LRA` freeze cleanly without resetting; resuming playback continues accumulating, and explicit discontinuity reset of the partial $100\text{ ms}$ step + sliding $400\text{ ms}/3\text{ s}$ ring prevents idle/re-started fade gaps from corrupting the boundary when transport restarts or ring drops occur.
- **[4. Not yet experimentally validated]** Formal EBU R128 / BS.1770-4 / Tech 3341 / Tech 3342 compliance MUST NOT be claimed until official EBU test vectors pass.

---

## 6. Metric F — Transient Density (Correction G — Operational Definition)

### 6.1 Algorithmic Definition (`[3. Proposed engineering choice]`)
Executes on the worker thread using the main rate-scaled STFT ($N_{\text{fft}} \in \{2048, 4096, 8192\}$, `hop = N_fft / 4`, periodic Hann window, $\Delta t_{\text{hop}} = 10.67\text{ ms}$ @ 48/96/192 kHz, $11.61\text{ ms}$ @ 44.1/88.2/176.4 kHz):
1. **Spectrum Normalization:** Let $\overline{P}_m[k]$ be the channel-averaged linear power spectrum normalized by $1 / (N_{\text{fft}} \cdot \sum w^2)$ (`BasicAnalyzer` convention), and $M_m[k] = \sqrt{\overline{P}_m[k]}$ be the RMS magnitude spectrum.
2. **Active Bins:** Sum over positive bins $k \in [k_{\min}, k_{\max}]$ covering $[40\text{ Hz}, \min(18000\text{ Hz}, 0.45 F_s)]$ ($K_{\text{act}} = k_{\max} - k_{\min} + 1$, e.g., $k \in [2 \dots 768]$ at 48 kHz / 2048, invariant in physical Hz across all 6 sample rates!).
3. **Log-Compressed Half-Wave Spectral Flux:**
   $$\text{SF}[m] = \frac{1}{K_{\text{act}}} \sum_{k=k_{\min}}^{k_{\max}} \max\!\Big(0,\; \ln(1 + C\, M_m[k]) - \ln(1 + C\, M_{m-1}[k])\Big)$$
   where compression constant $C = 100.0$ boosts low-amplitude high-frequency transients (`-40..-12 dBFS`) while compressing steady-state bass.
4. **Gain-Invariant Local Adaptive Threshold & Noise Gate:**
   - **Noise Gate:** If STFT frame RMS $<-65.0\text{ dBFS}$ (`silence gate`), reset local peak state, emit `SF_gated = 0`, and skip detection (zero false triggers in silence or `-90 dBFS` dither noise).
   - **Causal Adaptive Memory (`500 ms` EMA):** $\mu_{\text{SF}}[m] = (1 - \alpha)\,\mu_{\text{SF}}[m-1] + \alpha\,\text{SF}[m]$, with $\alpha = 1 - \exp(-\Delta t_{\text{hop}} / 0.500)$ ($\alpha \approx 0.0211$ @ 48 kHz) initialized to $\text{SF}[0]$ on first non-silent frame.
   - **Threshold Rule:** An onset is triggered at frame $m$ iff:
     $$\text{SF}[m] > \max\!\big(\delta_{\text{abs}},\; \lambda \cdot \mu_{\text{SF}}[m-1] + \delta_{\text{floor}}\big)$$
     AND $\text{SF}[m] \ge \text{SF}[m-1]$ (rising/peak check) AND time since previous onset $\ge T_{\text{refract}} = 50\text{ ms}$ (max rate $20\text{ Hz}$).
   - **Proposed Initial Parameters (`[3. Proposed engineering choice]`):**
     - $C = 100.0$
     - $\delta_{\text{abs}} = 0.025$ (absolute minimum flux floor to reject gentle $+1\text{ dB}$ slow fader rides or soft vibrato)
     - $\delta_{\text{floor}} = 0.015$ (additive floor above local mean)
     - $\lambda = 2.4$ (multiplicative adaptive factor; responds to relative attack jumps even under gradual overall track gain changes)
     - $T_{\text{refract}} = 50\text{ ms}$, rolling density window $= 2.0\text{ s}$.
   - **Parameters Requiring Experimental Calibration (`[4. Not yet experimentally validated]`):** $C$, $\delta_{\text{abs}}$, $\delta_{\text{floor}}$, $\lambda$, and $T_{\text{refract}}$ have NOT yet been tuned on real acoustic/electronic multi-track mixes and may require adjustment after audio corpus testing.
5. **Outputs:**
   - `transientDensityHz`: onsets per second in rolling $2.0\text{ s}$ window (`[0.0, 20.0] Hz`).
   - `transientStrength`: normalized $\min(1.0, \text{SF}_{\text{peak}} / (\lambda \mu_{\text{SF}} + \delta_{\text{floor}} + 10^{-6}) - 1.0)$ or `[0..1]` peak contrast.
   - `transientCountDelta`: discrete onset count in current 66 ms feature tick.

### 6.2 Expected Behavior on Synthetic Test Signals
- **Silence (`-120 dBFS` / `-80 dBFS`):** Gated by `-65 dBFS` noise gate → `0` onsets (`transientDensityHz == 0.0`).
- **Steady Harmonic Signals (1 kHz sine, static sawtooth/chord):** $\text{SF}[m] \to 0$ after frame 1 → `0` onsets.
- **Slow Gain Sweep ($+6\text{ dB}$ over $2\text{ s}$ on sine):** Slow frame-to-frame delta $< \delta_{\text{abs}}$ → `0` onsets.
- **Isolated Transient Impulse ($1\text{ ms}$ burst or exponential-decay kick/snare every $1.0\text{ s}$):** Triggers `1` onset per burst (`transientDensityHz -> 1.0 Hz` during 2 s window, decays to `0` after 2 s of sustain/silence).
- **Rapid Percussion (`16th notes @ 150 BPM` = $10\text{ Hz}$, `100 ms` spacing $> 50\text{ ms}$ refractory):** Detects `10.0 Hz` cleanly.

---

## 7. Metric G — Stereo Analysis (Unambiguous Definitions)

- **[3. Proposed engineering choice]** Strictly disabled (`kValidStereoBasic = 0`, `kValidStereoCorrelation = 0`, all 4 fields = `0.0f`) when `numChannels == 1` or `!frameHadCh1_`. Mono signals NEVER produce synthetic stereo measurements.
- **[1. Mathematically established]** Over non-silent stereo samples $L = x_0[i], R = x_1[i]$ ($E_L = \sum L^2$, $E_R = \sum R^2$, $E_{LR} = \sum L R$, $E_M = \frac{1}{2}\sum(L+R)^2$, $E_S = \frac{1}{2}\sum(L-R)^2$, where $E_M + E_S = E_L + E_R$):
  1. **Phase Correlation (`stereoCorrelation` $\in [-1, +1]$):**
     $$r = \frac{E_{LR}}{\sqrt{E_L E_R}}$$
     Requires **both** $E_L > \epsilon$ and $E_R > \epsilon$ (above silence floor). On hard-panned signals ($E_R = 0$), clear `kValidStereoCorrelation = 0` and output `0.0f` (`0/0` undefined).
  2. **Side-Energy Ratio (`sideEnergyRatio` $\in [0, 1]$):**
     $$\text{sideEnergyRatio} = \frac{E_S}{E_M + E_S}$$
     (`0.0` = $L=R$; `0.5` = hard-panned or uncorrelated stereo; `1.0` = $L=-R$).
  3. **Mid/Side Balance (`midSideBalanceDb` $\in [-60, +60]\text{ dB}$):**
     $$\text{midSideBalanceDb} = \text{clamp}\!\left(10\log_{10}\!\left(\frac{E_M + 10^{-12}}{E_S + 10^{-12}}\right), -60.0, +60.0\right)$$
  4. **Left/Right Energy Balance (`lrBalance` $\in [-1, +1]$):**
     $$\text{lrBalance} = \frac{E_R - E_L}{E_L + E_R}$$
     (`-1.0` = hard Left; `0.0` = equal L/R energy including $L=-R$; `+1.0` = hard Right).

---

## 8. Metric H — Spectral Analysis & S3 Hybrid Low-Frequency Architecture (Correction F, OD-3)

### 8.1 Why 2048-pt STFT Alone Cannot Resolve Low 1/3-Octave Bands (`[1. Mathematically established]`)
At `48 kHz / 2048`, $\Delta f = 23.44\text{ Hz}$ (Hann `ENBW = 35.16 Hz`), while ISO 1/3-octave bandwidths are `5.79 Hz` (`25 Hz`), `7.30 Hz` (`31.5 Hz`, **0 bins**), `9.19 Hz` (`40 Hz`, **0 bins**), `11.58 Hz` (`50 Hz`), and `14.59 Hz` (`63 Hz`). Bin interpolation fabricates values from adjacent-bin leakage rather than resolving those bands.

### 8.2 Main STFT Responsibilities (`2048` @ $\le 50\text{k}$, `4096` @ $\le 100\text{k}$, `8192` @ $> 100\text{k}$, `hop = N/4`)
- Resolves `binHz = 21.53..23.44 Hz` across **all 6 sample rates**, ensuring **2 resolved bins (`~23.4 Hz`, `~46.9 Hz`) inside `[20, 60) Hz`** for the legacy 8-band vector `bandEnergyDb[8]` (fixing Finding A-1).
- Computes: `bandEnergyDb[8]`, **mid/high 1/3-octave bands (`200 Hz .. 20 kHz`, bands `9..29`)**, **Spectral Flux / Transient Density (Metric F)**, **Spectral Centroid (Hz)**, **Spectral Rolloff (85%, Hz)**, **Spectral Flatness (`[0..1]`)**, and **Spectral Slope (`dB/oct` over `[60 Hz, 16 kHz]`)**.
- Low-frequency 1/3-octave resolution (`25..160 Hz`, bands `0..8`) is **NOT** attributed to the main STFT.

### 8.3 S3 Hybrid Low-Frequency Multi-Band IIR Filter Bank (`25..160 Hz`, Bands `0..8`)
- **Architecture (`[3. Proposed engineering choice]`):**
  1. **Decimation Stage (for sample-rate invariance in CPU, RAM, and pole precision):**
     Decimate input ($L, R$) by factor $D \in \{16\text{ @ }44.1/48\text{k},\; 32\text{ @ }88.2/96\text{k},\; 64\text{ @ }176.4/192\text{k}\}$ to $F_{s,\text{lf}} \in \{2756.25\text{ Hz}, 3000.0\text{ Hz}\}$ using an **8th-order Butterworth low-pass anti-aliasing filter** (4 cascaded `double` biquads, $-3\text{ dB}$ at $f_c = 300\text{ Hz}$: passband droop $< 0.001\text{ dB}$ at $160\text{ Hz}$ and $< 0.06\text{ dB}$ at $178\text{ Hz}$; $> 96\text{ dB}$ aliasing rejection at $1200\text{ Hz}$).
  2. **9 Bandpass Filters (`m = -16 .. -8`, `25..160 Hz`):**
     Exact IEC 61260 base-10 center frequencies $f_c(m) = 1000 \cdot 10^{m/10}$, lower edge $f_1 = f_c \cdot 10^{-1/20}$, upper edge $f_2 = f_c \cdot 10^{+1/20}$:
     - Band 0 (`25 Hz`): $f_c = 25.12\text{ Hz}$ ($[22.39, 28.18]\text{ Hz}$, $\text{BW} = 5.79\text{ Hz}$)
     - Band 1 (`31.5 Hz`): $f_c = 31.62\text{ Hz}$ ($[28.18, 35.48]\text{ Hz}$, $\text{BW} = 7.30\text{ Hz}$)
     - Band 2 (`40 Hz`): $f_c = 39.81\text{ Hz}$ ($[35.48, 44.67]\text{ Hz}$, $\text{BW} = 9.19\text{ Hz}$)
     - Band 3 (`50 Hz`): $f_c = 50.12\text{ Hz}$ ($[44.67, 56.23]\text{ Hz}$, $\text{BW} = 11.57\text{ Hz}$)
     - Band 4 (`63 Hz`): $f_c = 63.10\text{ Hz}$ ($[56.23, 70.79]\text{ Hz}$, $\text{BW} = 14.56\text{ Hz}$)
     - Band 5 (`80 Hz`): $f_c = 79.43\text{ Hz}$ ($[70.79, 89.13]\text{ Hz}$, $\text{BW} = 18.33\text{ Hz}$)
     - Band 6 (`100 Hz`): $f_c = 100.00\text{ Hz}$ ($[89.13, 112.20]\text{ Hz}$, $\text{BW} = 23.08\text{ Hz}$)
     - Band 7 (`125 Hz`): $f_c = 125.89\text{ Hz}$ ($[112.20, 141.25]\text{ Hz}$, $\text{BW} = 29.05\text{ Hz}$)
     - Band 8 (`160 Hz`): $f_c = 158.49\text{ Hz}$ ($[141.25, 177.83]\text{ Hz}$, $\text{BW} = 36.57\text{ Hz}$)
  3. **Filter Order, Transfer Function, and Coefficients:**
     **6th-order Butterworth bandpass** per band ($3$ cascaded 2nd-order digital biquad sections transformed bilinearly from a 3rd-order analog Butterworth low-pass prototype $s_k \in \{-1, -\frac{1}{2} \pm j\frac{\sqrt{3}}{2}\}$ mapped via $s \mapsto \frac{s^2 + \Omega_0^2}{B s}$ with prewarped $\Omega_1 = 2 F_{s,\text{lf}}\tan(\pi f_1/F_{s,\text{lf}})$, $\Omega_2 = 2 F_{s,\text{lf}}\tan(\pi f_2/F_{s,\text{lf}})$, $\Omega_0 = \sqrt{\Omega_1\Omega_2}$, $B = \Omega_2 - \Omega_1$, using $s = 2 F_{s,\text{lf}} \frac{1 - z^{-1}}{1 + z^{-1}}$).
  4. **Normalization:**
     Normalize overall cascade linear gain so $|H(e^{j 2\pi f_c / F_{s,\text{lf}}})| = 1.0$ ($0.000\text{ dB}$ for sine at $f_c$); note for broadband white/pink noise integration, 3rd-order Butterworth effective noise bandwidth equals $\frac{\pi}{3} \cdot \text{BW}$ ($+0.20\text{ dB}$ relative to ideal brickwall), so specify **0 dB sine peak gain** at $f_c$ and document the $+0.20\text{ dB}$ ENBW correction when aligning bands `0..8` (IIR) to bands `9..29` (STFT) on broadband noise!
  5. **Verified Amplitude Tolerances & Out-of-Band Attenuation (`[1. Mathematically established]`):**
     - Center peak at $f_c$: $0.000\text{ dB} \pm 0.01\text{ dB}$ across all 6 sample rates.
     - Band edges $f_1, f_2$: $-3.01\text{ dB} \pm 0.02\text{ dB}$.
     - Adjacent center rejection ($\pm 1/3\text{ oct}$): **$-18.30\text{ dB}$**; $\pm 1\text{ oct}$: **$-48.78\text{ dB}$**.
  6. **Settling Time & Phase Behavior:**
     - $90\%$ energy step settling time $\tau_{90\%} \approx 2.2 / (\pi \cdot \text{BW})$: from $\sim 121\text{ ms}$ at $25.12\text{ Hz}$ down to $\sim 19\text{ ms}$ at $158.49\text{ Hz}$.
     - Nonlinear phase (varying group delay near $f_1, f_2$) **does not distort steady-state RMS energy** by Parseval's theorem (`[1. Mathematically established]`), while transient impulse energy smears over the filter's impulse duration.
  7. **Double-Precision Numerical Stability Across All 6 Sample Rates:**
     Running after decimation at $F_{s,\text{lf}} \in \{2756.25, 3000\}\text{ Hz}$ keeps $f_c / F_{s,\text{lf}} \ge 0.0083$ (minimum pole distance from unit circle $\approx 0.006$), eliminating all 192 kHz precision hazards in `double` precision (`53`-bit mantissa).
  8. **Terminology / Standards Disclaimer:**
     This filter bank is **NOT** claimed to satisfy the IEC 61260 / ANSI S1.11 **Class 1** attenuation mask (which demands steeper skirts such as $\ge 60\text{..}70\text{ dB}$ at $\pm 2\text{ oct}$ and stricter flat-top ripple). It is designated as a **custom 1/3-octave 6th-order Butterworth IIR filter bank** meeting MIXING DOCTOR's stated $\pm 0.02\text{ dB}$ edge / $-18.3\text{ dB}$ adjacent / $-48.8\text{ dB}$ octave tolerances.
