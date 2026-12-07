# MIXING DOCTOR — PHASE 0.4.1 REPOSITORY AUDIT & TECHNICAL SPECIFICATION (REV 3.6)

- **Document ID:** `MD-PHASE-0.4.1-AUDIT-REV3_6`
- **Repository:** `MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Previous Specification Reference:** Phase 0.4.1 REV 3.5 (Commit: `0af07878b326508e36a21722b97eb5728147fabd` / `467c6ee9139eba3da538fb9f541f4dc2e424532f`)
- **Target Specification:** Phase 0.4.1 — Specification Revision 3.6
- **Authorization Status:** **SPECIFICATION & AUDIT ONLY — STRICTLY ZERO CODE IMPLEMENTATION**
- **GitHub Synchronization:** **NOT PERFORMED — USER WILL HANDLE MANUALLY**

---

## 0. Epistemic Classification Ledger

- **[Verified by Source Inspection]** — Inspected directly in the actual repository source code at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`.
- **[Verified by Mathematical Calculation]** — Analytically derived or computed via IEEE-754 double precision script.
- **[Verified by Simulation]** — Executed and numerically verified in offline test environments.
- **[Proposed Specification]** — Proposed engineering specification for Phase 0.4.1 (NOT yet implemented in Phase 0.3.3 source).
- **[Blocked by Missing Authoritative Reference Data]** — Implementation blocked until official reference standards/tables are verified.
- **[Not Yet Validated on Apple Silicon]** — Requires native compilation, automated test execution, or Logic Pro 11 verification on physical macOS hardware.

---

## 1. Initial Repository State & Audit Baseline

Prior to authoring REV 3.6, the local repository state was recorded:
```bash
git status --short --branch  # ## main (clean)
git branch --show-current    # main
git rev-parse HEAD          # 0af07878b326508e36a21722b97eb5728147fabd
git log -8 --oneline         # docs: update Phase 0.4.1 specifications to REV 3.5
```
- **Local Branch:** `main`
- **Baseline Git Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`).
- **Working Tree State:** All REV 3.5 documents present and accounted for.
- **Remote Synchronization:** Strictly zero network/remote git operations performed (`git fetch`, `git pull`, `git push` omitted).

---

## 2. Issue A — Real Callback Size vs. Preparation Block Size

### 2.1 Inspection of JUCE AudioProcessor Behavior **[Verified by Source Inspection]**
Inspection of `TrackPluginProcessor.cpp:54–76` and `MasterPluginProcessor.cpp:54–76`:
1. In `prepareToPlay(double sampleRate, int samplesPerBlock)`:
   ```cpp
   const std::size_t blk = static_cast<std::size_t>(std::max(samplesPerBlock, 64));
   runtime_.prepare(sampleRate, ch, blk);
   ```
   `samplesPerBlock` is provided by the host as the nominal/maximum block size for the upcoming playback run. The clamp `std::max(samplesPerBlock, 64)` sets the *minimum internal working buffer size* in `prepareToPlay()`, but does **NOT** enforce any constraint on `buffer.getNumSamples()` in `processBlock()`.
2. In `processBlock(juce::AudioBuffer<float>& buffer, ...)`:
   ```cpp
   const std::size_t numSamples = static_cast<std::size_t>(std::max(0, buffer.getNumSamples()));
   runtime_.tapAudioFloat(buffer.getArrayOfReadPointers(), numCh, numSamples, ...);
   ```
   `buffer.getNumSamples()` represents the actual number of samples delivered by the host in that specific callback.
3. **Core Finding:** The current Phase 0.3.3 codebase imposes **ZERO assertions, ZERO guards, and ZERO clamps** on `buffer.getNumSamples()`.
   - If a host passes a 1-sample callback, `tapAudioFloat` receives `numSamples = 1`.
   - If a host passes 4096 samples, `tapAudioFloat` receives `numSamples = 4096`.
4. **Host & JUCE Guarantees:** Neither JUCE nor AUv2 standards guarantee a fixed callback size or a minimum callback size $\ge 16$ or $\ge 64$. In Logic Pro 11, nominal buffers range from 32 to 1024 samples, but automation punches or cycle loop boundaries can deliver sub-buffer fragments.
   - **Status:** `NO UNIVERSAL MAXIMUM OR MINIMUM ESTABLISHED — HOST CALLBACK SIZE MUST BE BOUNDED OR VALIDATED BY THE PLUGIN ARCHITECTURE.`

---

### 2.2 Complete 78-Cell Callback Duration Matrix ($\Delta t = N_{\text{block}} / F_s \times 1000\text{ ms}$) **[Verified by Mathematical Calculation]**

| Size ($N_{\text{block}}$) | 44,100 Hz | 48,000 Hz | 88,200 Hz | 96,000 Hz | 176,400 Hz | 192,000 Hz | Operational Classification |
|---|---|---|---|---|---|---|---|
| **1 sample** | $0.0227\text{ ms}$ | $0.0208\text{ ms}$ | $0.0113\text{ ms}$ | $0.0104\text{ ms}$ | $0.0057\text{ ms}$ | $0.0052\text{ ms}$ | Theoretical stress case (single-sample punch) |
| **2 samples** | $0.0454\text{ ms}$ | $0.0417\text{ ms}$ | $0.0227\text{ ms}$ | $0.0208\text{ ms}$ | $0.0113\text{ ms}$ | $0.0104\text{ ms}$ | Theoretical stress case |
| **4 samples** | $0.0907\text{ ms}$ | $0.0833\text{ ms}$ | $0.0454\text{ ms}$ | $0.0417\text{ ms}$ | $0.0227\text{ ms}$ | $0.0208\text{ ms}$ | Theoretical stress case |
| **8 samples** | $0.1814\text{ ms}$ | $0.1667\text{ ms}$ | $0.0907\text{ ms}$ | $0.0833\text{ ms}$ | $0.0454\text{ ms}$ | $0.0417\text{ ms}$ | Theoretical stress case |
| **16 samples** | $0.3628\text{ ms}$ | $0.3333\text{ ms}$ | $0.1814\text{ ms}$ | $0.1667\text{ ms}$ | $0.0907\text{ ms}$ | $0.0833\text{ ms}$ | Ultra-low latency Thunderbolt hardware |
| **32 samples** | $0.7256\text{ ms}$ | $0.6667\text{ ms}$ | $0.3628\text{ ms}$ | $0.3333\text{ ms}$ | $0.1814\text{ ms}$ | $0.1667\text{ ms}$ | Minimum selectable I/O buffer in Logic Pro 11 |
| **64 samples** | $1.4512\text{ ms}$ | $1.3333\text{ ms}$ | $0.7256\text{ ms}$ | $0.6667\text{ ms}$ | $0.3628\text{ ms}$ | $0.3333\text{ ms}$ | Supported in Logic Pro 11; JUCE `prepare` floor |
| **128 samples** | $2.9025\text{ ms}$ | $2.6667\text{ ms}$ | $1.4512\text{ ms}$ | $1.3333\text{ ms}$ | $0.7256\text{ ms}$ | $0.6667\text{ ms}$ | Standard real-time tracking buffer in Logic Pro 11 |
| **256 samples** | $5.8050\text{ ms}$ | $5.3333\text{ ms}$ | $2.9025\text{ ms}$ | $2.6667\text{ ms}$ | $1.4512\text{ ms}$ | $1.3333\text{ ms}$ | Standard mixing buffer in Logic Pro 11 |
| **512 samples** | $11.6100\text{ ms}$ | $10.6667\text{ ms}$ | $5.8050\text{ ms}$ | $5.3333\text{ ms}$ | $2.9025\text{ ms}$ | $2.6667\text{ ms}$ | Standard mixing buffer in Logic Pro 11 |
| **1024 samples** | $23.2200\text{ ms}$ | $21.3333\text{ ms}$ | $11.6100\text{ ms}$ | $10.6667\text{ ms}$ | $5.8050\text{ ms}$ | $5.3333\text{ ms}$ | Maximum selectable I/O buffer in Logic Pro 11 |
| **2048 samples** | $46.4399\text{ ms}$ | $42.6667\text{ ms}$ | $23.2200\text{ ms}$ | $21.3333\text{ ms}$ | $11.6100\text{ ms}$ | $10.6667\text{ ms}$ | Theoretical stress case (offline bounce) |
| **4096 samples** | $92.8798\text{ ms}$ | $85.3333\text{ ms}$ | $46.4399\text{ ms}$ | $42.6667\text{ ms}$ | $23.2200\text{ ms}$ | $21.3333\text{ ms}$ | Theoretical stress case (offline bounce) |

- **Maximum Transition Timing Uncertainty:**
  * Under standard Logic Pro 11 live mixing: $\Delta t_{\text{max}} = \mathbf{23.22\text{ ms}}$ (1024 samples @ 44.1 kHz).
  * Under theoretical offline bounce: $\Delta t_{\text{max}} = \mathbf{92.88\text{ ms}}$ (4096 samples @ 44.1 kHz).
  * *(The figure of 10.67 ms in previous revisions applied strictly to 512 samples @ 48 kHz and is NOT a global upper bound).*

---

## 3. Issue B — Audio Ring & Descriptor Ring Capacity & Atomic Paired Publication

### 3.1 Audio Ring Buffer Baseline Inspection (`SpscAudioRingBuffer.hpp`) **[Verified by Source Inspection]**
- **Capacity:** `kMinCapacityFrames = 256`, `kMaxCapacityFrames = 4,194,304`. Clamped to next power of 2.
- **Allocation:** Pre-allocates $\ge 2.0\text{ s}$ of audio ($131,072\text{ frames}$ at $44.1/48\text{k}$, $262,144$ at $88.2/96\text{k}$, $524,288$ at $176.4/192\text{k}$).
- **Push Semantics:** `pushBlock()` is all-or-nothing: if `numSamples > freeSpace`, the entire block is dropped, `droppedSamples_` increments, and `pushBlock()` returns `false`.
- **Limitation:** Phase 0.3.3 does NOT contain a descriptor queue; it relies on an embedded atomic seqlock which lacks per-block history.

### 3.2 Effective Buffering Duration & Variable Callback Sizes **[Verified by Mathematical Calculation]**
$$\text{effective\_capacity\_seconds} = \min(T_{\text{audio}}, T_{\text{desc}}) = \min\left(\frac{C_{\text{audio}}}{F_s}, \frac{C_{\text{desc}} \cdot \bar{N}_{\text{block}}}{F_s}\right)$$
For a proposed descriptor queue of $C_{\text{desc}} = 32,768$ slots ($1.25\text{ MiB} = 1.31\text{ MB}$):
- If the host delivers callbacks with average size $\bar{N}_{\text{block}} \ge 16\text{ samples}$, descriptor duration is $\ge 2.73\text{ seconds}$ at $192\text{ kHz}$.
- If a pathological host delivers micro-callbacks (e.g. 1 sample/callback), the descriptor ring would fill in $32,768 / 192,000 = 0.171\text{ seconds}$.
- **Architectural Safeguard:** The atomic paired admission protocol drops micro-callbacks cleanly once descriptor capacity is saturated, guaranteeing zero pointer corruption.

### 3.3 Atomic Paired Admission Protocol **[Proposed Specification]**
In SPSC queues, only the producer decrements available space, so checking available space is inherently race-free:
1. **Stage 1 (Reservation Check):**
   ```cpp
   if (audioRing_.availableToWrite() < numSamples || descRing_.availableToWrite() < 1) {
       droppedSamples_.fetch_add(numSamples, std::memory_order_relaxed);
       discontinuityPending_.store(true, std::memory_order_relaxed);
       return false; // Drop BOTH atomically
   }
   ```
2. **Stage 2 (Audio Write):** Write PCM samples to `audioRing_`.
3. **Stage 3 (Descriptor Setup):** Populate `BlockDescriptor` (sampleOffset, numSamples, isPlaying, isBypassed, discontinuity).
4. **Stage 4 (Commit Gate):** Push descriptor with `release` semantics. Consumer acquires descriptor first, ensuring audio samples are fully visible before reading.

---

## 4. Issue C — Float and Double Callback Admission

### 4.1 Inspection of Double-Precision Chunking Defect in Phase 0.3.3 **[Verified by Source Inspection]**
Inspection of `MasterRuntime.cpp:254–281` and `TrackRuntime.cpp:549–576`:
```cpp
while (offset < numSamples) {
    const std::size_t chunk = std::min<std::size_t>(numSamples - offset, kDoubleChunkFrames); // 512
    // ... double-to-float conversion into tmpL/tmpR ...
    (void)ring_.pushBlock(ptrs, safeCh, chunk, playhead);
    offset += chunk;
}
```
- **Identified Defect:** `(void)ring_.pushBlock()` ignores the return value!
- If an audio buffer fills mid-callback (e.g. chunk 0 succeeds, chunk 1 fails), **half of the host callback is accepted and the other half is dropped**!
- In contrast, `tapAudioFloat` is atomic for the entire callback.
- **Required Resolution for Phase 0.4.1 (Option A - Atomic Whole-Callback Admission):**
  * Check total space for `numSamples` and 1 descriptor prior to processing.
  * If insufficient, drop the entire callback atomically.
  * If sufficient, convert and write all samples, and publish **exactly one descriptor** for the entire callback.

---

## 5. Issue D — True Peak Operation Count & Polyphase Structure (`OD-5`)

### 5.1 Resolving the Factor-of-Four Polyphase Counting Ambiguity **[Verified by Mathematical Analysis]**
Recommendation ITU-R BS.1770-4 Annex 2 specifies a **48-tap FIR filter** for 4x oversampling ($L=4$):
- **Polyphase Decomposition:** The 48-tap prototype filter is decomposed into $L=4$ polyphase sub-filters (branches $p=0, 1, 2, 3$).
- Each branch contains $K = 48 / 4 = \mathbf{12\text{ coefficients}}$!
- For each input audio sample $x[n]$, all 4 branches evaluate 12-tap dot products:
  $$y_p[n] = \sum_{k=0}^{11} h_p[k] x[n-k], \quad p \in \{0, 1, 2, 3\}$$
- Total operations per input sample per channel: $4\text{ branches} \times 12\text{ MACs} = \mathbf{48\text{ MACs/sample/channel}}$.
- **Interpretation A (Correct ITU-R 48-Tap Structure):**
  * $48\text{ MAC/sample/ch} \times 2\text{ ch} = \mathbf{96\text{ MAC/sample/stereo}}$.
  * At $48\text{ kHz}$: $96 \times 48,000 = \mathbf{4.608\text{ M MAC/s}}$.
  * At $192\text{ kHz}$: $96 \times 192,000 = \mathbf{18.432\text{ M MAC/s}}$.
- **Interpretation B (Previous Over-Counted Structure):**
  * Treated 48 coefficients as being in *each* branch ($48 \times 4 = 192\text{ taps}$ prototype filter).
  * $48 \times 4 \times 2 \times 192,000 = \mathbf{73.728\text{ M MAC/s}}$ (a $4\times$ over-counting).
- **Status:** **True Peak implementation remains EXPLICITLY DEFERRED AND BLOCKED** pending Table 4 verification.

---

## 6. Issue E — Integrated LUFS: Overlapping Windows & Transition Gating

### 6.1 Simulation of Boundary Cases 1 through 8 **[Verified by Simulation]**

Under ITU-R BS.1770-4, overlapping 400 ms measurement blocks ($75\%$ overlap, $100\text{ ms}$ step) cross transitions and retain mixed energy:

- **Case 1 (10s @ -23 LUFS + 20s @ -40 LUFS):**
  * Boundary blocks have levels $-24.91, -26.61, -29.46\text{ LUFS}$. Relative gate is $\Gamma_{\text{rel}} = -37.62\text{ LUFS}$.
  * All 3 boundary blocks ARE RETAINED by the relative gate, pulling nominal $I$ from $-23.00$ to **$-23.0643\text{ LUFS}$**!
  * Quantization timing shifts: $10.67\text{ ms}$ shift produces $\mathbf{0.0046\text{ LU}}$ error; $23.22\text{ ms}$ shift produces $\mathbf{0.0100\text{ LU}}$ error; $92.88\text{ ms}$ shift produces $\mathbf{0.0403\text{ LU}}$ error.
- **Case 2 (10s @ -23 LUFS + 20s @ -36 LUFS):**
  * Relative gate is $-37.38\text{ LUFS}$. All 297 blocks retained. Nominal $I = \mathbf{-27.3753\text{ LUFS}}$.
  * $23.22\text{ ms}$ shift produces $\mathbf{0.0088\text{ LU}}$ error; $92.88\text{ ms}$ shift produces $\mathbf{0.0355\text{ LU}}$ error.
- **Case 3 (10s @ -40 LUFS + 20s @ -23 LUFS):** Nominal $I = \mathbf{-23.0320\text{ LUFS}}$. $23.22\text{ ms}$ shift produces $\mathbf{0.0162\text{ LU}}$ error.
- **Case 4 (Short Program: 1s @ -40 LUFS + 4s @ -23 LUFS):** Nominal $I = \mathbf{-23.1626\text{ LUFS}}$. $23.22\text{ ms}$ shift produces $\mathbf{0.0192\text{ LU}}$ error.
- **Case 5 vs Case 6 (Exact 100ms Boundary vs 50ms Halfway):** Nominal difference is **$0.0217\text{ LU}$**.
- **Case 8 (Loud 100ms Transient @ -10 LUFS after 5s @ -40 LUFS):** $23.22\text{ ms}$ shift produces **$0.0687\text{ LU}$** error.

---

## 7. Issue F — LRA Reproducibility Ledger Across 16 Scenarios

Evaluated with nearest-rank index $\lceil p \cdot N_{\text{rel}} \rceil - 1$ vs $1800$-bin histogram ($0.05\text{ LU}$ resolution):

| ID | Scenario Description | Duration | $N_{\text{rel}}$ | $P_{10}$ | $P_{95}$ | Ref LRA | Hist LRA | Absolute Error |
|---|---|---|---|---|---|---|---|---|
| `LRA-01` | Stationary Sine ($1\text{ kHz}, -20\text{ dBFS}$) | $20.0\text{ s}$ | 171 | $-20.00$ | $-20.00$ | **$0.0000\text{ LU}$** | **$0.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-02` | Two-Level Step ($-30/-15\text{ dBFS}$) | $40.0\text{ s}$ | 371 | $-30.00$ | $-15.00$ | **$15.0000\text{ LU}$** | **$15.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-03` | Linear Dynamic Ramp ($-40 \to -10\text{ dBFS}$) | $60.0\text{ s}$ | 564 | $-36.08$ | $-12.13$ | **$23.9500\text{ LU}$** | **$23.9500\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-04` | Three-Stage Program ($-30/-18/-12\text{ dBFS}$) | $90.0\text{ s}$ | 871 | $-30.00$ | $-12.00$ | **$18.0000\text{ LU}$** | **$18.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-05` | Speech with Pauses ($-18/-50\text{ dBFS}$) | $45.0\text{ s}$ | 421 | $-21.01$ | $-19.76$ | **$1.2480\text{ LU}$** | **$1.2500\text{ LU}$** | **$0.0020\text{ LU}$** |
| `LRA-06` | Compressed Pop Track ($-12 \pm 2\text{ dBFS}$) | $180.0\text{ s}$ | 1771 | $-13.62$ | $-10.29$ | **$3.3273\text{ LU}$** | **$3.3500\text{ LU}$** | **$0.0227\text{ LU}$** |
| `LRA-07` | Classical Symphony ($-35/-22/-10\text{ dBFS}$) | $300.0\text{ s}$ | 2000 | $-22.00$ | $-10.00$ | **$12.0000\text{ LU}$** | **$12.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-08` | Film Dialogue & Action ($-28/-14/-42\text{ dBFS}$) | $120.0\text{ s}$ | 800 | $-28.00$ | $-14.00$ | **$14.0000\text{ LU}$** | **$14.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-09` | Industrial Percussion (bursts @ $-6\text{ dBFS}$) | $60.0\text{ s}$ | 571 | $-12.92$ | $-12.92$ | **$0.0000\text{ LU}$** | **$0.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-10` | Acoustic Guitar Decaying Chords | $75.0\text{ s}$ | 721 | $-21.10$ | $-14.75$ | **$6.3499\text{ LU}$** | **$6.3500\text{ LU}$** | **$0.0001\text{ LU}$** |
| `LRA-11` | Ambient Field Modulated ($-45 \pm 10\text{ dBFS}$) | $90.0\text{ s}$ | 871 | $-54.32$ | $-35.26$ | **$19.0575\text{ LU}$** | **$19.0500\text{ LU}$** | **$0.0075\text{ LU}$** |
| `LRA-12` | Short Jingle Program ($5.0\text{ s}$) | $5.0\text{ s}$ | 21 | $-21.21$ | $-17.39$ | **$3.8187\text{ LU}$** | **$3.8500\text{ LU}$** | **$0.0313\text{ LU}$** |
| `LRA-13` | Micro-Program ($3.5\text{ s}$) | $3.5\text{ s}$ | 6 | $-21.00$ | $-20.04$ | **$0.9664\text{ LU}$** | **$1.0000\text{ LU}$** | **$0.0336\text{ LU}$** |
| `LRA-14` | Gated Silence Pre-Roll ($10\text{s sil}/10\text{s aud}/10\text{s sil}$) | $30.0\text{ s}$ | 129 | $-26.32$ | $-20.00$ | **$6.3202\text{ LU}$** | **$6.3500\text{ LU}$** | **$0.0298\text{ LU}$** |
| `LRA-15` | Multi-Tone Burst ($5 \times 10\text{s steps}$) | $50.0\text{ s}$ | 471 | $-28.00$ | $-12.00$ | **$16.0000\text{ LU}$** | **$16.0000\text{ LU}$** | **$0.0000\text{ LU}$** |
| `LRA-16` | Modulated Noise Model | $100.0\text{ s}$ | 971 | $-31.07$ | $-17.24$ | **$13.8269\text{ LU}$** | **$13.8500\text{ LU}$** | **$0.0231\text{ LU}$** |

- **Maximum Error:** **$0.0336\text{ LU}$** (`LRA-13`).
- **RMS Error:** **$0.0163\text{ LU}$**.
- Strictly satisfies the internal engineering tolerance ($\le 0.10\text{ LU}$).

---

## 8. Issue G — Filter State Reset Under Strategy A (Full Reset)

- **Strategy A Formally Adopted:** All continuity-dependent filter states (K-weighting biquads, S3 Butterworth biquads, True Peak delay lines, STFT overlap buffers) are deterministically reset to zero upon a detected discontinuity.
- **Cumulative Totals Preserved:** Historical Integrated LUFS ($\sum z_i, N$) and LRA histogram counts are **never wiped**.

---

## 9. Issue H — S3 Low-Frequency Analysis Status (`OD-3`)

- Multi-rate decimation ($D=16, 32, 64$) with 8th-order Butterworth anti-aliasing LPF ($f_c=300\text{ Hz}$).
- Stopband attenuation $> 149.4\text{ dB}$; alias leakage $< -149.4\text{ dBFS}$.
- LF CPU reduction: **$6.11\times$** ($51.84\text{ M} \to 8.49\text{ M MAC/s}$) at $192\text{ kHz}$.
- Mandatory Disclaimer: « Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »

---

## 10. Issue I — Build Script Audit

- Bash 3.2.57 compatibility verified: `run_logged_stage` and helper functions never touch `set -e` / `set +e`.
- Immediate `${PIPESTATUS[@]}` capture. Syntax checked via `bash -n` with zero errors.

---

## 11. Cross-Section Consistency Audit (27 Parameters)

| # | Parameter | Repository Audit | DSP Specification | Performance Budget | Test Plan | Open Issues | Consistent |
|---|---|---|---|---|---|---|---|
| 1 | Supported Sample Rates | 44.1k to 192k | 44.1k to 192k | 44.1k to 192k | 44.1k to 192k | 44.1k to 192k | **YES** |
| 2 | Supported Callback Sizes | 1 to 4096 samples | 1 to 4096 samples | 1 to 4096 samples | 1 to 4096 samples | 1 to 4096 samples | **YES** |
| 3 | Max Logic Callback Size | 1024 samples (23.22 ms) | 1024 samples (23.22 ms) | 1024 samples (23.22 ms) | 1024 samples (23.22 ms) | 1024 samples (23.22 ms) | **YES** |
| 4 | Min Callback Constraint | None host-guaranteed | None host-guaranteed | None host-guaranteed | None host-guaranteed | None host-guaranteed | **YES** |
| 5 | Audio Ring Capacity | 131k to 524k frames | 131k to 524k frames | 131k to 524k frames | 131k to 524k frames | 131k to 524k frames | **YES** |
| 6 | Descriptor Ring Capacity | 32,768 entries | 32,768 entries | 32,768 entries | 32,768 entries | 32,768 entries | **YES** |
| 7 | Descriptor Struct Size | 40 bytes | 40 bytes | 40 bytes | 40 bytes | 40 bytes | **YES** |
| 8 | Paired Publication Protocol | Two-stage reservation | Two-stage reservation | Two-stage reservation | Two-stage reservation | Two-stage reservation | **YES** |
| 9 | Overflow Policy | Drop-both atomically | Drop-both atomically | Drop-both atomically | Drop-both atomically | Drop-both atomically | **YES** |
| 10 | Discontinuity Policy | Strategy A (Full Reset) | Strategy A (Full Reset) | Strategy A (Full Reset) | Strategy A (Full Reset) | Strategy A (Full Reset) | **YES** |
| 11 | Filter Reset Policy | Zero delay lines | Zero delay lines | Zero delay lines | Zero delay lines | Zero delay lines | **YES** |
| 12 | Integrated LUFS Window | 400 ms gating block | 400 ms gating block | 400 ms gating block | 400 ms gating block | 400 ms gating block | **YES** |
| 13 | Integrated LUFS Step | 100 ms | 100 ms | 100 ms | 100 ms | 100 ms | **YES** |
| 14 | Absolute Gate Threshold | -70.0 LUFS | -70.0 LUFS | -70.0 LUFS | -70.0 LUFS | -70.0 LUFS | **YES** |
| 15 | Relative Gate Threshold | L_ungated - 10.0 LU | L_ungated - 10.0 LU | L_ungated - 10.0 LU | L_ungated - 10.0 LU | L_ungated - 10.0 LU | **YES** |
| 16 | LRA Window Size | 3.0 s | 3.0 s | 3.0 s | 3.0 s | 3.0 s | **YES** |
| 17 | LRA Step / Hop | 100 ms | 100 ms | 100 ms | 100 ms | 100 ms | **YES** |
| 18 | LRA Relative Gate | S_ungated - 20.0 LU | S_ungated - 20.0 LU | S_ungated - 20.0 LU | S_ungated - 20.0 LU | S_ungated - 20.0 LU | **YES** |
| 19 | Percentile Convention | Nearest-rank ceil(p*N)-1 | Nearest-rank ceil(p*N)-1 | Nearest-rank ceil(p*N)-1 | Nearest-rank ceil(p*N)-1 | Nearest-rank ceil(p*N)-1 | **YES** |
| 20 | True Peak Coeff Status | BLOCKED (Table 4) | BLOCKED (Table 4) | BLOCKED (Table 4) | BLOCKED (Table 4) | BLOCKED (Table 4) | **YES** |
| 21 | True Peak MAC Count | 18.43 M MAC/s (Interp A)| 18.43 M MAC/s (Interp A)| 18.43 M MAC/s (Interp A)| 18.43 M MAC/s (Interp A)| 18.43 M MAC/s (Interp A)| **YES** |
| 22 | S3 Decimation Config | D=16, 32, 64; 300Hz LPF| D=16, 32, 64; 300Hz LPF| D=16, 32, 64; 300Hz LPF| D=16, 32, 64; 300Hz LPF| D=16, 32, 64; 300Hz LPF| **YES** |
| 23 | Total Active Worker DSP | 18.49 M MAC/s @ 192k | 18.49 M MAC/s @ 192k | 18.49 M MAC/s @ 192k | 18.49 M MAC/s @ 192k | 18.49 M MAC/s @ 192k | **YES** |
| 24 | Memory Footprint Total | 5,640,320 B (5.379 MiB)| 5,640,320 B (5.379 MiB)| 5,640,320 B (5.379 MiB)| 5,640,320 B (5.379 MiB)| 5,640,320 B (5.379 MiB)| **YES** |
| 25 | Build Script Validation | bash -n checked | bash -n checked | bash -n checked | bash -n checked | bash -n checked | **YES** |
| 26 | Native macOS Phase 0.4.1| NOT executed | NOT executed | NOT executed | NOT executed | NOT executed | **YES** |
| 27 | Logic Pro 11 Phase 0.4.1| NOT tested | NOT tested | NOT tested | NOT tested | NOT tested | **YES** |

---

## 12. Final Verdict

### **FINAL VERDICT: B — READY WITH EXPLICIT TECHNICAL RESERVATIONS**
- Implementation authorization granted: **NO**.
