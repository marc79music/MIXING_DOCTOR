# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.5)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_5`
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
  * Paired two-stage atomic admission: checks both rings before writing; if either queue has insufficient space, both are dropped, `droppedSamples` is incremented, and `discontinuityPending` is flagged.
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

#### 2. Discontinuity Handling Under Strategy A (Full Reset):
- **Accumulated $I$ and LRA Totals:** **PRESERVED UNTOUCHED**. The cumulative energy sum $\sum z_i$, block count $N$, and LRA histogram bins are **never wiped**.
- **Partial $100\text{ ms}$ Energy Sub-Block:** Flushed/discarded ($< 100\text{ ms}$ discarded) because audio across a gap cannot form a continuous $100\text{ ms}$ integration.
- **Momentary ($M$, $400\text{ ms}$) & Short-Term ($S$, $3.0\text{ s}$) Buffers:** Slot buffers are reset; output is held or marked transient until full continuous windows (4 slots and 30 slots respectively) have elapsed.
- **Filter Delay Lines:** True Peak FIR delay lines and STFT overlap buffers are zeroed. K-weighting and low-frequency biquad filter states are reset to zero to eliminate numerical drift.

#### 3. Transport Freshness:
- Governs live publication channels and future accumulation after DAW callbacks halt. Freshness timeout ($150\text{ ms}$) prevents ghost meter publication when the DAW is paused. Freshness **never retrospectively invalidates** historical blocks already in the queue.

---

### 1.3 Callback-Boundary Semantics (Policy 1) **[Proposed Specification]**
- The entire audio callback inherits the transport state (`isPlaying`) and bypass state (`isBypassed`) captured at its callback boundary.
- Sub-buffer transition splitting is mathematically impossible from host-provided AUv2 data because JUCE `PositionInfo` only provides values at the start of the buffer.
- Maximum timing uncertainty is bounded by host buffer size:
  * In Logic Pro 11 live mixing (max 1024 samples @ 44.1 kHz): $\Delta t \le \mathbf{23.22\text{ ms}}$.
  * Under offline stress tests (max 4096 samples @ 44.1 kHz): $\Delta t \le \mathbf{92.88\text{ ms}}$.
- For normal musical tracks ($T \ge 60\text{ s}$), loudness variation is $< 0.033\text{ LU}$ in Logic Pro 11.
- Unified across both TRACK and MASTER plugins.

---

## 2. Normative Loudness Window Definitions (ITU-R BS.1770-4 & EBU Tech 3342)

### 2.1 Integrated LUFS Windowing Architecture **[Verified by Mathematical Definition]**
1. **$100\text{ ms}$ Energy Sub-Block ($z_{c,k}$):**
   $$z_{c,k} = \frac{1}{N_k} \sum_{n=0}^{N_k-1} y_c^2[n], \quad N_k = 0.1 \times F_s$$
   where $y_c[n]$ is K-weighted audio.
2. **$400\text{ ms}$ Gating Block ($z_{c,j}$):**
   A gating block $j$ spans 4 contiguous $100\text{ ms}$ sub-blocks ($75\%$ overlap, $100\text{ ms}$ step):
   $$z_{c,j} = \frac{1}{4} \sum_{m=0}^{3} z_{c, j+m}$$
   Loudness of gating block $j$:
   $$l_j = -0.691 + 10\log_{10}\left(\sum_c G_c z_{c,j}\right), \quad G_L = G_R = 1.0$$
3. **Absolute Gate:** Discard all blocks with $l_j \le -70.0\text{ LUFS}$. Set $J_{\text{abs}} = \{j \mid l_j > -70.0\}$.
4. **Relative Gate:**
   $$L_{\text{ungated}} = -0.691 + 10\log_{10}\left(\frac{1}{|J_{\text{abs}}|} \sum_{j \in J_{\text{abs}}} \sum_c G_c z_{c,j}\right)$$
   $$\Gamma_{\text{rel}} = L_{\text{ungated}} - 10.0\text{ LU}$$
   Set $J_{\text{rel}} = \{j \in J_{\text{abs}} \mid l_j > \Gamma_{\text{rel}}\}$.
5. **Final Integrated Loudness ($I$):**
   $$I = -0.691 + 10\log_{10}\left(\frac{1}{|J_{\text{rel}}|} \sum_{j \in J_{\text{rel}}} \sum_c G_c z_{c,j}\right)$$

### 2.2 Loudness Range (LRA, EBU Tech 3342 v3.0) **[Verified by Mathematical Definition]**
- Short-term loudness ($S_j$) computed over $3.0\text{ s}$ sliding blocks ($30 \times 100\text{ ms}$ sub-blocks) with $100\text{ ms}$ step.
- Absolute gate: $S_j > -70.0\text{ LUFS}$.
- Relative gate: $\Gamma_{\text{LRA}} = S_{\text{ungated}} - 20.0\text{ LU}$.
- Percentiles: 10th percentile $P_{10}$ and 95th percentile $P_{95}$ computed using **nearest-rank convention**:
  $$k = \lceil p \cdot N_{\text{rel}} \rceil - 1 \quad (0\text{-indexed})$$
- $$\text{LRA} = P_{95} - P_{10}$$
- Minimum valid programme duration: $\ge 3.0\text{ seconds}$.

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

### 3.2 Formal Status of Table 4 Coefficients **[Blocked by Missing Authoritative Reference Data]**
- The 48 filter coefficients for 4x polyphase FIR oversampling specified in ITU-R BS.1770-4 Annex 2 Table 4 remain unverified in the codebase.
- Architectural decision `OD-5` is preserved as the target architecture.
- **The C++ implementation of the True Peak metric is EXPLICITLY DEFERRED AND BLOCKED** until the verbatim Table 4 literals are officially transcribed and verified.

---

## 4. Metric H — S3 Hybrid Spectral Bank Specification (`OD-3`)

> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

### 4.1 Architecture & Decimation Parameters **[Verified by Mathematical Calculation]**
- Main STFT: $N_{\text{fft}} = 2048$ ($44.1/48\text{ k}$), $4096$ ($88.2/96\text{ k}$), $8192$ ($176.4/192\text{ k}$).
- Anti-aliasing LPF: 8th-order Butterworth ($4$ biquads, $f_c = 300.0\text{ Hz}$) running at full $F_s$.
- Decimation factor: $D = 16$ ($44.1/48\text{ k}$), $D = 32$ ($88.2/96\text{ k}$), $D = 64$ ($176.4/192\text{ k}$).
- Downsampled rate: $F_{s,\text{lf}} \in \{2756.25, 3000.00\}\text{ Hz}$, Nyquist $\in \{1378.125, 1500.00\}\text{ Hz}$.
- 9 Bandpass Filters: 6th-order Butterworth ($3$ biquads per band, $m = -16 \dots -8$, $f_c \in [25.12, 158.49]\text{ Hz}$).
- Stopband attenuation $> 149.4\text{ dB}$, ensuring alias leakage $< -149.4\text{ dBFS}$.
- Reconciled LF CPU reduction: **$6.11\times$** ($51.84\text{ M} \to 8.49\text{ M MAC/s}$) at $192\text{ kHz}$.

---

## 5. SPSC Ring Buffer & Metadata Architecture (`OD-1`)

### 5.1 Reconciled Ring Buffer Dimensions & Capacities **[Verified by Source Inspection & Calculation]**
- **Planar PCM Audio Ring (`SpscAudioRingBuffer`):**
  * $44.1/48\text{ kHz}$: $131,072\text{ frames}$ ($2.73\text{–}2.97\text{ s}$, $1.05\text{ MB}$).
  * $88.2/96\text{ kHz}$: $262,144\text{ frames}$ ($2.73\text{–}2.97\text{ s}$, $2.10\text{ MB}$).
  * $176.4/192\text{ kHz}$: $524,288\text{ frames}$ ($2.73\text{–}2.97\text{ s}$, $4.19\text{ MB}$).
- **Parallel Metadata Ring (`BlockDescriptor`):**
  * Capacity: $32,768\text{ entries}$ ($2^{15}$ slots, $1.31\text{ MB} = 1.25\text{ MiB}$).
  * Guarantees $\ge 2.73\text{ seconds}$ buffering under all valid host callback sizes down to $16\text{ samples}$ at $192\text{ kHz}$.
- **Atomic Two-Stage Paired Admission Invariant:**
  * Space checked in both rings before writing. Drop-both policy on overflow.
  * Descriptor published with release semantics as commit gate. Consumer polls descriptor first, ensuring zero orphan audio or metadata.
