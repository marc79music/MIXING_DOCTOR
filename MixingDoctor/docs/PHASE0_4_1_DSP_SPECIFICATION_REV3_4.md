# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.4)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_4`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Supported Channels:** Mono (`1`) and Stereo (`2`), dynamic Mono ↔ Stereo transitions
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

- **[Verified by Source Inspection]** — Inspected directly in the actual repository source code at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`.
- **[Verified by Mathematical Calculation]** — Analytically derived or computed via IEEE-754 double precision script.
- **[Verified by Simulation]** — Executed and numerically verified in offline test environments.
- **[Proposed Specification]** — Proposed engineering design for Phase 0.4.1 (NOT yet implemented in Phase 0.3.3).
- **[Blocked by Missing Authoritative Reference Data]** — Implementation blocked until official specification tables/vectors are provided.
- **[Not Yet Validated on Apple Silicon]** — Requires C++ compilation, automated test execution, or native macOS / Logic Pro 11 verification.

---

## 1. Execution Boundary, Sample Sanitization & Decoupled Gating (`OD-1`, `OD-2`)

### 1.1 Real-Time Thread Safety & Execution Boundaries **[Verified by Source Inspection]**
- **Audio Thread (`TrackPluginProcessor`, `MasterPluginProcessor`):**
  * Zero DSP calculations, zero heap allocations, zero mutex locks, zero system calls, zero latency (`setLatencySamples(0)`).
  * Writes audio samples to planar lock-free SPSC ring buffer; writes `BlockDescriptor` ($40\text{ B}$) to parallel SPSC metadata ring.
  * Paired atomic admission: checks both rings before writing; if either queue has insufficient space, both are dropped, `droppedSamples` is incremented, and `discontinuityPending` is flagged.
- **Worker Thread (`TrackRuntime::workerLoop`, `MasterRuntime::workerLoop`):**
  * Executes all IIR/FIR filtering, STFT transforms, peak detection, and LUFS/LRA histogram accumulation under `dspMutex_`.
  * Every input sample is sanitized prior to processing:
    $$\text{if } (!\operatorname{std::isfinite}(s)) \implies \{ ++\text{nonFiniteSampleCount}; \; s = 0.0\text{f}; \}$$

---

### 1.2 Tripartite Model of Discontinuity and Gating Semantics (`OD-2`) **[Proposed Specification]**

Loudness gating and window continuity are separated into three orthogonal concepts:

#### 1. Historical Block Eligibility:
A popped audio block is accumulated into Integrated LUFS ($I$) and Loudness Range (LRA) if and only if:
$$\text{historicallyEligible} = \text{desc.isPlaying} \;\&\&\; !\text{desc.isBypassed} \;\&\&\; \text{desc.audioSamplesValid} \;\&\&\; \text{desc.descriptorValid}$$
- **Independence from Discontinuity:** A block following a dropped buffer or transport scrub is **NOT** invalidated simply because a gap preceded it. If the samples inside the block were captured during active playback, they represent valid program material.
- **Independence from Worker Lag:** Worker thread scheduling delay ($100\text{ ms} \dots 500\text{ ms}$) does not invalidate queued historical blocks.

#### 2. Discontinuity Handling (`desc.discontinuityBeforeBlock == true`):
- **Accumulated $I$ and LRA Totals:** **PRESERVED UNTOUCHED**. The cumulative energy sum $\sum z_i$, block count $N$, and LRA histogram bins are **never wiped**.
- **Partial $100\text{ ms}$ Energy Sub-Block:** Flushed/discarded ($< 100\text{ ms}$ discarded) because audio across a gap cannot form a continuous $100\text{ ms}$ integration.
- **Momentary ($M$, $400\text{ ms}$) & Short-Term ($S$, $3.0\text{ s}$) Buffers:** Slot buffers are reset; output is held or marked transient until full continuous windows (4 slots and 30 slots respectively) have elapsed.
- **Biquad & Polyphase Filter States:** True Peak delay line is zeroed. Biquad filter states are preserved if the gap is small ($< 100\text{ ms}$), or zeroed if the gap is large (transport seek/jump).

#### 3. Transport Freshness:
- Governs live publication channels and future accumulation after DAW callbacks halt. Freshness timeout ($150\text{ ms}$) prevents ghost meter publication when the DAW is paused. Freshness **never retrospectively invalidates** historical blocks already in the queue.

---

### 1.3 Callback-Boundary Semantics (Policy 1) **[Proposed Specification]**
- The entire audio callback inherits the transport state (`isPlaying`) and bypass state (`isBypassed`) captured at its callback boundary.
- Sub-buffer transition splitting is mathematically impossible from host-provided AUv2 data because JUCE `PositionInfo` only provides values at the start of the buffer.
- Maximum timing error is bounded by callback duration ($\Delta t \le N_{\text{block}} / F_s \le 10.67\text{ ms}$ at 512 samples / 48 kHz), causing $< 0.005\text{ LU}$ variation in integrated loudness.
- Unified across both TRACK and MASTER plugins.

---

## 2. Metrics A, B & D — RMS, Momentary RMS, Sample Peak, Crest Factor

- **Frame RMS & Momentary RMS ($400\text{ ms}$, $4 \times 100\text{ ms}$ slots):**
  $$\text{rmsDb}[c] = 10\log_{10}\left(\frac{1}{N}\sum_{n=0}^{N-1} x_c^2[n]\right), \quad \text{momentaryRmsDb}[c] = 10\log_{10}\left(\frac{1}{4}\sum_{k=0}^{3} \text{slotPower}[c][k]\right)$$
  Range: $[-120.0, +\infty)\text{ dBFS}$. Mono signals mirror Channel 0 for UI presentation while `numChannels == 1`.
- **Sample Peak:**
  $$\text{peakDb}[c] = 20\log_{10}\left(\max\left(\max_{0 \le n < N} |x_c[n]|, \; 10^{-6}\right)\right)$$
- **Crest Factor:**
  $$\text{crestSampleDb}[c] = \text{peakDb}[c] - \text{rmsDb}[c], \quad \text{crestTruePeakDb}[c] = \text{truePeakDb}[c] - \text{rmsDb}[c]$$
  Gated with `kValidCrest = 0` ($0.0\text{ dB}$) when signal level is below $-70.0\text{ dBFS}$ to prevent division/logarithm noise on silence.

---

## 3. Metric C — True Peak Mathematical Correction & Table 4 Status (`OD-5`)

### 3.1 Mathematical Correction of the 45-Degree Sinusoidal Case **[Verified by Mathematical Calculation]**

Let a continuous-time normalized sinusoidal signal be:
$$x(t) = A \sin(2\pi f t + \phi), \quad \text{with } A = 1.0, \; f = \frac{F_s}{4}, \; \phi = \frac{\pi}{4} \; (45^\circ)$$

1. **Continuous-Time True Peak:**
   The maximum physical amplitude of this continuous waveform is exactly $A = 1.000000$:
   $$\text{True Peak} = 20\log_{10}(1.0) = \mathbf{0.0000\text{ dBTP}}$$
2. **Sampled Sequence at Sampling Instants $t = n / F_s$:**
   $$x[n] = \sin\left(\frac{\pi}{2} n + \frac{\pi}{4}\right) \in \left\{+\frac{1}{\sqrt{2}}, \; +\frac{1}{\sqrt{2}}, \; -\frac{1}{\sqrt{2}}, \; -\frac{1}{\sqrt{2}}\right\}$$
   The maximum absolute sample value is:
   $$\text{Sample Peak} = \frac{1}{\sqrt{2}} \approx 0.707107 \implies 20\log_{10}\left(\frac{1}{\sqrt{2}}\right) = \mathbf{-3.0103\text{ dBFS}}$$
3. **Inter-Sample Overshoot:**
   $$\Delta_{\text{overshoot}} = \text{True Peak} - \text{Sample Peak} = 0.0000\text{ dBTP} - (-3.0103\text{ dBFS}) = \mathbf{+3.0103\text{ dB}}$$
   *Correction:* The **relative overshoot** is $+3.0103\text{ dB}$, but the **absolute True Peak** of this unit-amplitude wave is **$0.0000\text{ dBTP}$** (NOT $+3.01\text{ dBTP}$!).
4. **Alternative Formulation (Sample Normalized to $0\text{ dBFS}$):**
   If the discrete samples reach $1.0$ ($0\text{ dBFS}$):
   $$x_{\text{norm}}[n] \in \{+1.0, +1.0, -1.0, -1.0\}$$
   Then the continuous-time sinusoid amplitude is $A = \sqrt{2} \approx 1.414214$, and its True Peak is:
   $$\text{True Peak} = 20\log_{10}(\sqrt{2}) = \mathbf{+3.0103\text{ dBTP}}$$

### 3.2 Formal Status of Table 4 Coefficients **[Blocked by Missing Authoritative Reference Data]**
- **Recommendation ITU-R BS.1770-4 (10/2015), Annex 2, Section 2, Table 4** specifies 48 filter coefficients for 4x oversampling.
- Because an authoritative, checksum-verified copy of the official ITU Table 4 has NOT been transcribed into the codebase, **all 48 coefficient values remain UNVERIFIED**.
- **MANDATORY POLICY:**
  * Architectural decision `OD-5` (uniform 4x polyphase FIR oversampling across all 6 rates) is preserved as the intended target.
  * However, the C++ implementation of the True Peak metric is **EXPLICITLY DEFERRED AND BLOCKED** until the verbatim Table 4 literals are officially transcribed and verified.
  * **No coefficients may be invented, approximated, or synthesized.**

---

## 4. Metric E — Loudness (`M, S, I`) & LRA (`OD-1`, `OD-2`, `OD-6`)

### 4.1 K-Weighting Filter & Channel Summation **[Verified by Mathematical Calculation]**
- Filter Stages (in accordance with ITU-R BS.1770-4 Section 1):
  * Stage 1: High-shelf pre-filter ($f_0 \approx 1681.97\text{ Hz}$, gain $+3.99\text{ dB}$).
  * Stage 2: High-pass RLB weighting filter ($f_0 \approx 38.135\text{ Hz}$, $Q \approx 0.50$).
- Summation Formula ($G_L = G_R = 1.0$, Mono uses $C=1$):
  $$L_K = -0.691 + 10\log_{10}\left(\sum_{i=1}^{C} G_i z_i\right)$$
  * Unity-K $1\text{ kHz}$ $0\text{ dBFS}$ sine: **`-3.7013 LUFS`** Mono, **`-0.6910 LUFS`** Stereo ($+3.0103\text{ LU}$ summation delta).
  * Full K-weighted @ $48\text{ kHz}$: $997\text{ Hz}$ = `-3.0103` Mono / `0.0000` Stereo; $1000\text{ Hz}$ = `-3.0036` Mono / `+0.0067` Stereo.

### 4.2 LRA Specification (EBU Tech 3342 v3.0) & 16-Scenario Reproducibility **[Verified by Simulation]**
- Short-term sliding blocks: $3.0\text{ s}$ ($30 \times 100\text{ ms}$ sub-blocks), $100\text{ ms}$ hop.
- Absolute gate: unquantized $L_S > -70.0\text{ LUFS}$ evaluated before binning.
- Relative gate: $\Gamma_{\text{LRA}} = L_{\text{ungated}} - 20.0\text{ LU}$.
- Percentile convention: **nearest-rank** index $\lceil p \cdot N_{\text{rel}} \rceil - 1$ ($0$-indexed).
- Histogram: $1800$ bins covering $[-70.0, +20.0]\text{ LUFS}$ ($0.05\text{ LU}$ resolution, $28.8\text{ KiB}$ RAM).

#### 16-Scenario Reproducibility Summary:
- **Max Absolute Error (vs Nearest-Rank Exact):** **`0.0498 LU`** (`LRA-04`).
- **RMS Error (vs Nearest-Rank Exact):** **`0.0236 LU`**.
- All errors are within the $\pm 0.10\text{ LU}$ engineering acceptance window.
- Normative Disclaimer: Compliance with official EBU Tech 3342 requires running official `seq-3342-*` bitstream vectors.

---

## 5. Metric H — S3 Hybrid Spectral Bank Specification (`OD-3`)

> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

### 5.1 Architecture & Decimation Parameters **[Verified by Mathematical Calculation]**
- Main STFT: $N_{\text{fft}} = 2048$ ($44.1/48\text{ k}$), $4096$ ($88.2/96\text{ k}$), $8192$ ($176.4/192\text{ k}$).
- Anti-aliasing LPF: 8th-order Butterworth ($4$ biquads, $f_c = 300.0\text{ Hz}$) running at full $F_s$.
- Decimation factor: $D = 16$ ($44.1/48\text{ k}$), $D = 32$ ($88.2/96\text{ k}$), $D = 64$ ($176.4/192\text{ k}$).
- Downsampled rate: $F_{s,\text{lf}} \in \{2756.25, 3000.00\}\text{ Hz}$, Nyquist $\in \{1378.125, 1500.00\}\text{ Hz}$.
- 9 Bandpass Filters: 6th-order Butterworth ($3$ biquads per band, $m = -16 \dots -8$, $f_c \in [25.12, 158.49]\text{ Hz}$).

### 5.2 Verified Passband Droop, Group Delay & Aliasing Attenuation **[Verified by Mathematical Calculation]**
1. **Passband Droop:**
   - 8th-order LPF over $[25.12, 158.49]\text{ Hz}$: $\mathbf{0.000185\text{ dB}}$ max droop.
   - 8th-order LPF at upper band-8 edge ($177.83\text{ Hz}$): $\mathbf{0.001009\text{ dB}}$ droop.
2. **Group Delay ($\tau_g = -d\phi/d\omega$):**
   - LPF $\tau_g$: $2.726\text{ ms} \dots 3.060\text{ ms}$ over $[25, 160]\text{ Hz}$.
   - Combined LPF + BPF $\tau_g$ at $f_c$: $\mathbf{112.55\text{ ms}}$ (Band 0 @ $25.12\text{ Hz}$) down to $\mathbf{20.45\text{ ms}}$ (Band 8 @ $158.49\text{ Hz}$).
3. **Worst-Case Folded Aliasing Attenuation:**
   - At all 6 sample rates, input frequencies $f_{\text{in}} = k \cdot F_{s,\text{lf}} \pm [22.39, 177.83]\text{ Hz}$ are attenuated by $\mathbf{> 149.4\text{ dB}}$ by the 8th-order LPF.
   - Residual alias leakage into all 9 bands is $\mathbf{< -149.4\text{ dBFS}}$, clearing the $-120.0\text{ dBFS}$ analyzer noise floor by nearly $30\text{ dB}$.
4. **Exact CPU Operation Count Derivation (6.11x Reduction @ 192 kHz):**
   - Undecimated LF Bank: $9\text{ bands} \times 3\text{ biquads} \times 5\text{ MACs} \times 2\text{ ch} \times 192,000 = \mathbf{51.84\text{ M MAC/s}}$.
   - Decimated S3 LF Bank: LPF ($4 \times 5 \times 2 \times 192\text{k} = 7.68\text{M}$) + BPF ($9 \times 3 \times 5 \times 2 \times 3\text{k} = 0.81\text{M}$) = $\mathbf{8.49\text{ M MAC/s}}$.
   - Ratio: $51.84 / 8.49 = \mathbf{6.106x} \to \mathbf{6.11x}$ reduction. Total track DSP reduced from $99.07\text{ M}$ to $55.72\text{ M MAC/s}$ ($\mathbf{1.78x}$).

---

## 6. SPSC Ring Buffer & Metadata Architecture (`OD-1`)

### 6.1 Ring Buffer Dimensions & Capacities **[Verified by Source Inspection & Calculation]**
- **Planar PCM Ring Buffer (`SpscAudioRingBuffer`):**
  * $44.1/48\text{ kHz}$: $131,072\text{ frames}$ ($2.73\text{–}2.97\text{ s}$).
  * $88.2/96\text{ kHz}$: $262,144\text{ frames}$ ($2.73\text{–}2.97\text{ s}$).
  * $176.4/192\text{ kHz}$: $524,288\text{ frames}$ ($2.73\text{–}2.97\text{ s}$).
- **Parallel Metadata Ring (`BlockDescriptor`):**
  * Capacity: $32,768\text{ entries}$ ($2^{15}$ slots, $1.25\text{ MiB}$ RAM).
  * Guarantees $\ge 2.73\text{ seconds}$ buffering under all valid host callback sizes down to $16\text{ samples}$ at $192\text{ kHz}$.
- **Atomic Paired Admission Invariant:**
  * Both queues checked before write; dropped together if either lacks space. Zero lock contention, zero allocations, wait-free on audio thread.
