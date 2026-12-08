# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.7)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_7`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 non-doc files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Supported Channels:** Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo transitions
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

- **`[EXISTING — SOURCE VERIFIED]`** *(Cat A)* — Verified directly in baseline C++ files (`TrackRuntime.cpp`, `MasterRuntime.cpp`, `SpscAudioRingBuffer.hpp`, `BasicAnalyzer.cpp`, `TrackPluginProcessor.cpp`, `MasterPluginProcessor.cpp`).
- **`[PROPOSED — NOT IMPLEMENTED]`** *(Cat F)* — Specified Phase 0.4.1 architecture absent from Phase 0.3.3 source.
- **`[MATHEMATICALLY DERIVED]`** *(Cat B/C)* — Derived analytically or computed via IEEE-754 double-precision calculations.
- **`[NOT EXECUTED]` / `[NOT TESTED]`** *(Cat C/D/E)* — Untested on C++ DSP harness, Apple Silicon, or Logic Pro 11.
- **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** *(Cat G)* — Blocked pending official Table 4 literals, EBU bitstreams, or empirical hardware traces.

---

## 1. Execution Boundary & Admission Contract (`OD-1`, `OD-2`)

### 1.1 Audio Thread Real-Time Boundary `[EXISTING — SOURCE VERIFIED]` & `[PROPOSED — NOT IMPLEMENTED]`
- **Preserved Phase 0.3.3 Invariants (`[EXISTING — SOURCE VERIFIED]`):** Zero heap allocations (`malloc`/`new`), zero mutexes, zero syscalls, `setLatencySamples(0)`, lock-free `audioGate_` lifetime fencing, and planar `SpscAudioRingBuffer` (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k).
- **Proposed `BlockDescriptor` (40 B, `[PROPOSED — NOT IMPLEMENTED]`):** Does NOT exist in Phase 0.3.3. Carries per-callback `uint64_t sampleOffset`, `uint32_t numSamples`, `uint16_t channelCount`, `uint16_t flags` (`isPlaying`, `isBypassed`, `dawTimeValid`, `discontinuityBefore`), `double dawTimeSec`, `double bpm`, `uint64_t steadyTimestampNs` (`8+4+2+2+8+8+8 = 40 B`).
- **SPSC Metadata Queue (`descRing_`):** `32,768` (`2^15`) slots = `1,310,720 B` (`1.250 MiB`), **NOT YET IMPLEMENTED**.

### 1.2 Option A: Atomic Whole-Callback Admission & `pushBlockDouble` `[PROPOSED — NOT IMPLEMENTED]`
Fixes baseline `tapAudioDouble()` chunking defect (`TrackRuntime.cpp:549–576`, `MasterRuntime.cpp:254–281`):
1. **`numSamples == 0` (`DISC-11`):** Updates live playhead seqlock and bypass state only (`0` audio frames written, `0` descriptors pushed).
2. **Non-zero `numSamples` (`1 .. 4096+`):** Single-producer reservation check:
   $$\text{hasAudio} = (\text{audioRing.availableToWrite}() \ge \text{numSamples}), \quad \text{hasDesc} = (\text{descRing.availableToWrite}() \ge 1)$$
3. **SPSC Race-Free Proof:** Only the audio thread increments `writePos_` (reducing free space). The worker consumer only advances `readPos_` (monotonically *increasing* free space). Thus `hasAudio && hasDesc` cannot shrink concurrently.
4. **Admit Both or Drop Both:**
   - **Admit:** `pushBlock` (`float`) or inline `pushBlockDouble` (`double -> float` directly into ring slots, zero scratch buffer), then push 1 `BlockDescriptor` with `memory_order_release` commit.
   - **Drop Both:** Write `0` frames and `0` descriptors; `droppedSamples += numSamples`, `++droppedAudioCallbacks`, `discontinuityPending_.store(true, release)`.
5. **`TRACK` / `MASTER` Parity Fix:** Baseline `MasterRuntime.cpp:216, 232` ignores `isBypassed` and `:376-385` ignores playhead seqlock. Phase 0.4.1 requires unified `BlockDescriptor` admission and gating for both plugins.

---

## 2. Tripartite Historical Eligibility & Mandatory Discontinuity Policy (`OD-2`) `[PROPOSED — NOT IMPLEMENTED]`

1. **Pillar A — Historical Block Eligibility:**
   $$\text{blockEligible} = \text{desc.isPlaying} \land \neg\text{desc.isBypassed} \land \neg\text{bufferCorrupt}$$
   Evaluated per dequeued block *historically* in worker thread (tolerant of `500 ms+` OS scheduling lag, unlike live transport). Missing `dawTimeValid` does NOT block loudness accumulation (`TIME-02`).
2. **Pillar B — Preceding Discontinuity Handling (`Strategy A: Full Reset`):**
   Triggered when `desc.discontinuityBefore` is set (overflow drop, `isPlaying` `0->1`, `!isBypassed -> active` or `active -> bypassed`, negative DAW jump $\Delta t_{\text{daw}} < 0$, or forward jump $|\Delta t_{\text{daw}} - \Delta t_{\text{expected}}| > 0.5\text{ s}$).
3. **Pillar C — Live Transport Freshness (`150 ms`):**
   UI telemetry freshness timeout = `150 ms` when displaying playhead activity; independent of historical block accumulation.

### 2.1 Mandatory Component Discontinuity & Reset Policy Table (`Strategy A`) `[PROPOSED — NOT IMPLEMENTED]`

| Component / State | Action on Discontinuity Event | Exact Rationale |
|:---|:---|:---|
| **Cumulative Integrated Loudness ($I$)** (`$\sum z_j, |J_{\text{abs}}|$`, retained block powers) | **PRESERVED UNTOUCHED** | Programme-long loudness must accumulate across stops, scrubs, and bypass toggles (`DISC-04`, `DISC-07`, `DISC-08`). |
| **LRA Histogram (`1,800` bins & count)** | **PRESERVED UNTOUCHED** | Programme-long dynamic distribution persists across transport discontinuities. |
| **Active Partial `100 ms` Sub-Block** (`$< 0.1 F_s$`) | **DISCARDED & ZEROED** | Prevents blending discontiguous pre-jump and post-jump acoustic energy into one 100 ms cell. |
| **Momentary (`M`, 400 ms / 4-slot) & Short-Term (`S`, 3.0 s / 30-slot) Buffers** | **RESET / CLEARED** | Sliding windows must only emit valid meters once 4 / 30 *contiguous* 100 ms sub-blocks complete. |
| **K-Weighting IIR Biquads (Stage 1 + Stage 2)** | **ZERO DELAY LINES** | Eliminates IIR impulse ringing across amplitude/phase steps. |
| **True Peak 4x Polyphase FIR Delay (`[BLOCKED OD-5]`)** | **ZERO DELAY LINE (12 taps/ch)** | Eliminates false inter-sample overshoots across discontinuous splice points. |
| **S3 Anti-Aliasing LPF (4 biquads) & 9 BPFs (27 biquads)** | **ZERO ALL 31 BIQUAD STATES + DECIM PHASE** | Prevents narrowband LF resonance artifacts from step impulses. |
| **STFT Frame Accumulation & 50% Overlap Buffer** | **ZERO BUFFER & RESET `fillPos=0`** | Prevents spectral leakage across discontinuous splice inside an FFT frame. |
| **Live Sample Telemetry (RMS / Peak / Phase / Transient)** | **RESET WINDOW & CLEAR EMA HOLD** | Live display reflects continuous post-discontinuity audio only. |

---

## 3. Normative Loudness Specification (ITU-R BS.1770-4) & Exact Reconciliation

### 3.1 Equations `[MATHEMATICALLY DERIVED]`
Two-stage K-weighting per channel $c \in \{L, R\}$ (Stage 1 `+4 dB` high-shelf + Stage 2 RLB high-pass); 100 ms sub-block mean-square energy $z_{c,k}$ ($N_k = 0.1 F_s$); 400 ms gating block $z_{c,j} = \frac{1}{4}\sum_{m=0}^{3} z_{c,j+m}$; block loudness $l_j = -0.691 + 10\log_{10}(\sum_c G_c z_{c,j})$ with $G_L=G_R=1.0$. Absolute gate $l_j > -70.0\text{ LUFS}$; ungated average $L_{\text{ungated}}$; relative gate $\Gamma_{\text{rel}} = L_{\text{ungated}} - 10.0\text{ LU}$; integrated loudness $I = -0.691 + 10\log_{10}(\frac{1}{|J_{\text{rel}}|}\sum_{j \in J_{\text{rel}}} \sum_c z_{c,j})$.

### 3.2 Proof of Overlapping 400 ms Windows (`LUFS-01`) `[MATHEMATICALLY DERIVED]`
For `LUFS-01` ($10\text{ s @ }-23\text{ LUFS} + 20\text{ s @ }-40\text{ LUFS}$ @ $48\text{ kHz}$, $J=297$ blocks $[j\cdot 4800, j\cdot 4800 + 19200)$):
- With $p_{-23} = 10^{(-23+0.691)/10}$ and $p_{-40} = 10^{(-40+0.691)/10}$:
  * $j=0 \dots 96$ (97 blocks): pure $-23.0000\text{ LUFS}$
  * $j=97$ (75% @ `-23`, 25% @ `-40`): $-0.691 + 10\log_{10}(0.75\,p_{-23} + 0.25\,p_{-40}) = \mathbf{-24.2206\text{ LUFS}}$
  * $j=98$ (50% @ `-23`, 50% @ `-40`): $\mathbf{-25.9245\text{ LUFS}}$
  * $j=99$ (25% @ `-23`, 75% @ `-40`): $\mathbf{-28.7681\text{ LUFS}}$
  * $j=100 \dots 296$ (197 blocks): pure $-40.0000\text{ LUFS}$
- **Root Cause of Prior REV 3.6 Contradiction:** REV 3.6 Repo Audit listed `-24.91, -26.61, -29.46` by applying `-0.691 + 10*log10(f1*10^-2.3 + (1-f1)*10^-4.0)` (double-subtracting `-0.691`), while REV 3.6 DSP Spec quoted `-25.79 / -35.79` (for 10s+10s) and rounded `-25.99, -28.98`.
- **Correct Gating Outcome:** $L_{\text{ungated}} = \mathbf{-27.6220\text{ LUFS}}$, $\Gamma_{\text{rel}} = \mathbf{-37.6220\text{ LUFS}}$. All 3 mixed blocks ($j=97,98,99$) are strictly $> \Gamma_{\text{rel}}$ and retained ($|J_{\text{rel}}| = 100$), yielding exact **$I = \mathbf{-23.0643\text{ LUFS}}$** (verified within `0.000004 LU` against a 48 kHz K-weighted 1 kHz stereo sine reference).

### 3.3 Complete 10-Scenario Boundary Quantization Analysis (`LUFS-01` .. `LUFS-10`) `[MATHEMATICALLY DERIVED]`

| Scenario ID | Profile ($F_s = 48\text{ kHz}$ nominal) | $J$ | $J_{\text{rel}}$ | $L_{\text{ung}}$ (LUFS) | $\Gamma_{\text{rel}}$ (LUFS) | Nominal $I_0$ (LUFS) | Max $|\Delta I|$ 512@48k | Max $|\Delta I|$ 1024@44.1k | Max $|\Delta I|$ 4096@48k |
|:---|:---|---:|---:|---:|---:|---:|---:|---:|---:|
| `LUFS-01` | 10s@-23 + 20s@-40 | 297 | 100 | -27.6220 | -37.6220 | **-23.0643** | 0.0377 LU | 0.0323 LU | 0.0370 LU |
| `LUFS-02` | 10s@-23 + 20s@-36 | 297 | 297 | -27.3753 | -37.3753 | **-27.3753** | 0.0041 LU | 0.0088 LU | 0.0326 LU |
| `LUFS-03` | 10s@-40 + 20s@-23 | 297 | 200 | -24.7072 | -34.7072 | **-23.0320** | 0.0023 LU | 0.0162 LU | 0.0030 LU |
| `LUFS-04` | 2s@-40 + 3s@-23 | 47 | 30 | -25.1166 | -35.1166 | **-23.2182** | 0.0159 LU | **0.1049 LU** | 0.0140 LU |
| `LUFS-05` | 1s@-23 + 1s@-40 | 17 | 10 | -25.9245 | -35.9245 | **-23.6905** | 0.0536 LU | **0.2897 LU** | **0.4481 LU** |
| `LUFS-06` | 5.0s@-23 + 5.0s@-40 (0ms) | 97 | 50 | -25.9245 | -35.9245 | **-23.1296** | 0.0094 LU | 0.0639 LU | 0.0755 LU |
| `LUFS-07` | 5.05s@-23 + 4.95s@-40 | 97 | 51 | -25.8817 | -35.8817 | **-23.1702** | 0.0093 LU | 0.0202 LU | 0.0095 LU |
| `LUFS-08` | 5.025s@-23 + 4.975s@-40 | 97 | 51 | -25.9030 | -35.9030 | **-23.1920** | 0.0093 LU | 0.0635 LU | 0.0716 LU |
| `LUFS-09` | 5s@-40 + 0.1s@-10 + 4.9s@-40 | 97 | 4 | -29.4696 | -39.4696 | **-16.0076** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** |
| `LUFS-10` | 5s@-23 + 0.1s@-60 + 4.9s@-23 | 97 | 97 | -23.0450 | -33.0450 | **-23.0450** | 0.0000 LU | 0.0000 LU | 0.0000 LU |

**Normative Sensitivity Finding:** Previous REV 3.6 claims of a universal `<= 0.033 LU` Logic Pro error bound are **FALSE**. While steady/long programmes cluster near `<= 0.03–0.06 LU` (`LUFS-01, -02, -03, -06, -07, -10`), isolated boundary transients (`LUFS-09`) exhibit **`0.9648 LU`** shift whenever a callback boundary splits a 100 ms burst across two 400 ms windows (`4` mixed windows $\to 5$ mixed windows), and short 2–5 s clips reach `0.10–0.45 LU`.

---

## 4. Metric D — EBU Tech 3342 v3.0 LRA & 16-Scenario Deterministic Model

### 4.1 Algorithm `[MATHEMATICALLY DERIVED]`
3.0 s short-term block $S_j$ (mean over 30 contiguous 100 ms sub-blocks, 100 ms hop); absolute gate $S_j > -70.0\text{ LUFS}$; relative gate $\Gamma_{\text{LRA}} = S_{\text{ungated}} - 20.0\text{ LU}$. Over sorted retained set $S_{\text{rel}}$ ($N$ elements):
$$k_{10} = \lceil 0.10 N \rceil - 1, \quad k_{95} = \lceil 0.95 N \rceil - 1, \quad \text{LRA} = s_{k_{95}} - s_{k_{10}}$$
Runtime approximation uses a `1,800`-bin histogram over $[-70.0, +20.0]\text{ LUFS}$ ($0.05\text{ LU}$ bin width), gating bins with center $c_i > \Gamma_{\text{LRA,hist}}$.

### 4.2 Exact 16-Scenario Deterministic Definitions & Reconciled Results `[MATHEMATICALLY DERIVED]`
Defined directly on deterministic 100 ms sub-block level sequences $L_k\text{ (LUFS)}$ ($F_s=48\text{ kHz}$, `LRA-16` PRNG via SplitMix64 seed `0x4D443034315F3136`):

| ID | Exact 100 ms Sub-Block Formula | $T$ | $N_{\text{ref}}$ | $P_{10}$ | $P_{95}$ | Ref LRA | Hist LRA | $|\Delta|$ (LU) |
|:---|:---|---:|---:|---:|---:|---:|---:|---:|
| `LRA-01` | $L_k = -20.0$ ($200$) | 20.0s | 171 | -20.0000 | -20.0000 | **0.0000** | **0.0000** | **0.0000** |
| `LRA-02` | $200 @ -30.0 + 200 @ -15.0$ | 40.0s | 371 | -30.0000 | -15.0000 | **15.0000** | **15.0000** | **0.0000** |
| `LRA-03` | $-40.0 + 30.0(k/599)$ ($k=0..599$) | 60.0s | 563 | -36.0468 | -12.1069 | **23.9399** | **23.9000** | **0.0399** |
| `LRA-04` | $300@-30 + 300@-18 + 300@-12$ | 90.0s | 871 | -30.0000 | -12.0000 | **18.0000** | **18.0000** | **0.0000** |
| `LRA-05` | $(30@-18 + 15@-50) \times 10$ | 45.0s | 421 | -21.0076 | -18.1471 | **2.8604** | **2.9000** | **0.0396** |
| `LRA-06` | $-12 + 2\sin(2\pi k/40)$ ($1800$) | 180.0s | 1771 | -12.3896 | -11.2741 | **1.1155** | **1.1000** | **0.0155** |
| `LRA-07` | $1000@-35 + 1000@-22 + 1000@-10$ | 300.0s | 2000 | -22.0000 | -10.0000 | **12.0000** | **12.0000** | **0.0000** |
| `LRA-08` | $400@-28 + 400@-14 + 400@-42$ | 120.0s | 800 | -28.0000 | -14.0000 | **14.0000** | **14.0000** | **0.0000** |
| `LRA-09` | $(2@-6 + 8@-40) \times 60$ | 60.0s | 571 | -12.9828 | -12.9828 | **0.0000** | **0.0000** | **0.0000** |
| `LRA-10` | $-14 - 16((k\bmod 50)/49)$ ($750$) | 75.0s | 721 | -23.2994 | -17.9159 | **5.3835** | **5.3500** | **0.0335** |
| `LRA-11` | $-45 + 10\sin(2\pi k/150)$ ($900$) | 90.0s | 871 | -53.7920 | -35.7053 | **18.0867** | **18.0500** | **0.0367** |
| `LRA-12` | $-24 + 8(k/49)$ ($50$) | 5.0s | 21 | -21.0786 | -18.3031 | **2.7755** | **2.7500** | **0.0255** |
| `LRA-13` | $-24 + 6(k/34)$ ($35$) | 3.5s | 6 | -21.1758 | -20.2935 | **0.8824** | **0.9000** | **0.0176** |
| `LRA-14` | $100@-90 + (-20-15k/99) + 100@-90$ | 30.0s | 127 | -36.9005 | -22.3678 | **14.5327** | **14.5500** | **0.0173** |
| `LRA-15` | $5\times 10\text{s}$ steps ($-28,-24,-20,-16,-12$) | 50.0s | 471 | -28.0000 | -12.0000 | **16.0000** | **16.0000** | **0.0000** |
| `LRA-16` | $-24 + 8\sin(2\pi k/120) + 1.5(2u_k-1)$ | 100.0s | 971 | -30.4698 | -16.8436 | **13.6262** | **13.6500** | **0.0238** |

**Summary:** `MaxError = 0.0399 LU` (`LRA-03`), `RMSError = 0.0219 LU` (strictly `<= 0.10 LU`). Status: **`[MATHEMATICALLY DERIVED]`** (C++ engine execution `[NOT TESTED]`).

---

## 5. Metric C — True Peak (`OD-5`) & Metric H — S3 LF Bank (`OD-3`)

### 5.1 True Peak 45-Degree Proof & Polyphase Complexity `[MATHEMATICALLY DERIVED]` / `[UNRESOLVED — IMPLEMENTATION BLOCKED]`
- Continuous $x(t) = \sin(2\pi (F_s/4) t + \pi/4)$: $\max_t|x(t)| = 1.0 \implies \mathbf{0.0000\text{ dBTP}}$; discrete samples $\pm 1/\sqrt{2} \implies \mathbf{-3.0103\text{ dBFS}}$; overshoot = **$+3.0103\text{ dB}$**. Conversely, a sample-normalized wave $x[n] \in \{+1,+1,-1,-1\}$ ($0.0000\text{ dBFS}$) reconstructs to $\sqrt{2} \implies \mathbf{+3.0103\text{ dBTP}}$.
- Polyphase 48-tap FIR ($M=4$): 4 branches $\times$ 12 taps = $48\text{ MAC/ch} = \mathbf{96\text{ MAC/stereo frame}}$.
  * **Interpretation A (Normative Polyphase):** $96 \times F_s = \mathbf{18.432\text{ M MAC/s}}$ (`36.864 MFLOP/s`) @ 192 kHz.
  * **Interpretation B (Legacy Overcount):** $384 \times F_s = \mathbf{73.728\text{ M MAC/s}}$ @ 192 kHz ($4\times$ overcount).
- **Status:** **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** until official ITU-R BS.1770-4 Annex 2 Table 4 literals are transcribed and checksum-verified.

### 5.2 S3 Hybrid Spectral Bank (`OD-3`) `[PROPOSED — NOT IMPLEMENTED]`
> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

- Anti-aliasing LPF: 8th-order Butterworth (`4` biquads/ch, $f_c=300.0\text{ Hz}$) at $F_s$; decimation $D \in \{16, 32, 64\} \implies F_{s,\text{lf}} \in \{2756.25, 3000.0\}\text{ Hz}$. Worst upper band edge of highest filter (`158.49 Hz` 1/3-oct) is `177.83 Hz`, folding from `[2578.35, 2934.15] Hz` (`>= 149.52 dB` theoretical bilinear attenuation at `176.4 kHz`) and `[2822.10, 3177.90] Hz` (`>= 155.80 dB` at `192 kHz`).
- Reduction Ratio @ 192 kHz: Undecimated 9-band BPF bank alone (`27 biquads * 5 * 2 * 192k = 51.840 M MAC/s`) divided by Decimated (`7.680 M LPF + 0.810 M BPF = 8.490 M MAC/s`) = **`6.106x` (`6.11x`)**.

---
**END OF DSP SPECIFICATION REV 3.7**
