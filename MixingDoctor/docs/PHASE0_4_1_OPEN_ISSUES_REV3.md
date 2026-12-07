# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES & ARCHITECTURAL DECISIONS (REV 3)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Status:** **SPECIFICATION ONLY — NO IMPLEMENTATION AUTHORIZED**

---

## 1. Architectural Decisions Integrated (`OD-1` .. `OD-6`)

The following 6 project decisions from Rev 2 are formally adopted in Rev 3, together with their mandatory technical prerequisites and validation conditions:

| ID | Decision Summary | Technical Integration & Prerequisites |
|---|---|---|
| **`OD-1`** | Run `M, S, I, LRA` loudness engine on **both `TrackRuntime` and `MasterRuntime`**. | Both runtimes share the same `DspAnalysisEngine` (worker-owned under `dspMutex_`). Note: `MasterRuntime` processes the master bus output under the same host transport playhead gating. |
| **`OD-2`** | Accumulate **`I` and `LRA` only when `playhead.isPlaying && !isBypassed`**; keep **`M` and `S` live** while audio flows. | **Mandatory Code Prerequisite:** Fix `TrackRuntime.cpp:742` (`(void)ring_.tryReadLatestPlayhead(ph);`) to use bounded retry + `lastValidPlayhead_` fallback so concurrent read contention never emits a spurious `isPlaying = false` pause. Also reset partial $100\text{ ms}$ step and sliding windows on transport stop/restart or SPSC drop discontinuities. |
| **`OD-3`** | Adopt **S3 Hybrid spectral architecture** (rate-scaled STFT `2048/4096/8192` + decimated 6th-order Butterworth IIR LF bank for `25..160 Hz`). | Decimation ($D \in \{16, 32, 64\}$ via 8th-order Butterworth LPF @ `300 Hz`) preserves exact pole precision and cuts 192 kHz LF CPU by 11x. Document $+0.20\text{ dB}$ ENBW difference vs STFT on broadband signals and explicit **non-IEC 61260 Class 1** designation. |
| **`OD-4`** | Keep **`Protocol.hpp` V1 (`112 B`) strictly untouched** in Phase 0.4.1; defer **Protocol V2 (`336 B`)** to Phase 0.4.2. | All Phase 0.4.1 metrics are populated in `AnalysisResult` and local snapshots/tests during 0.4.1; zero risk to validated Phase 0.3.3 `TRACK <-> MASTER` UDS wire compatibility. |
| **`OD-5`** | Use **uniform 4x True Peak oversampling across all 6 sample rates (`44.1..192 kHz`)** initially. | Preserves uniform accuracy for near-Nyquist and $F_s/4$ inter-sample peaks at `176.4/192 kHz` (`55.72M MAC/s` total per stereo 192k track). Rate-adaptive optimization may only be considered later if M1 Pro benchmarks demand it. |
| **`OD-6`** | Use exact ITU-R BS.1770-4 Tables 1–2 at `48 kHz` and **analytical bilinear K-weighting** (unnormalized Stage 2 `[1,-2,1]`) at `44.1, 88.2, 96, 176.4, 192 kHz`. | Analytical deviation $\le 0.036\text{ dB}$ over `50 Hz..15 kHz` (`[1. Mathematically established]`); requires experimental verification at high frequencies/high sample rates (`[4. Not yet experimentally validated]`). |

---

## 2. Unresolved Technical Risks, Prerequisites & Experimental Unknowns

1. **BS.1770-4 Annex 2 Table 4 Coefficients (`[4. Not yet experimentally validated]`):**
   - The 48 exact polyphase FIR coefficients from ITU-R BS.1770-4 Annex 2 Table 4 are NOT yet transcribed into code. They MUST be transcribed verbatim from the official standard text (preserving Phase 0 exact indexing and `max(SamplePeak, max_p |y_p|)` invariant) and verified against reference True Peak test signals before any compliance claim is made.
2. **Official EBU Tech 3341 / Tech 3342 Compliance Vectors (`[4. Not yet experimentally validated]`):**
   - While the math of `M`, `S`, `I`, and `LRA` is established, the `0.05 LU` fixed-memory histogram quantization is an $O(1)$-RAM engineering approximation (up to `0.05 LU` on steady signals, up to `~0.20 LU` on edge `4.0 s` programs). Official EBU test vectors (including `seq-3341-*` and `seq-3342-*`) must be executed in Phase 0.4.1 verification to confirm `<= ±0.1 LU` compliance or adjust bin width (e.g., `0.025 LU` if needed, `115 KiB`).
3. **K-Weighting High-Frequency Deviation at Non-48 kHz (`[4. Not yet experimentally validated]`):**
   - Bilinear frequency warping above `15 kHz` at `44.1 kHz` vs `192 kHz` is analytically small in the speech/presence band (`<= 0.036 dB` up to `15 kHz`) but must be verified with reference loudness sweeps across all 6 sample rates.
4. **Transient Density Parameter Calibration (`[4. Not yet experimentally validated]`):**
   - Initial operational constants ($C=100.0$, $\delta_{\text{abs}}=0.025$, $\delta_{\text{floor}}=0.015$, $\lambda=2.4$, $T_{\text{refract}}=50\text{ ms}$) are mathematically coherent for synthetic pulses and ramps, but have NOT been calibrated against real multi-track music (drums, vocals, acoustic guitar, dense EDM/orchestral mixes). Post-implementation corpus tuning is explicitly expected.
5. **Playhead Caller Defect in `TrackRuntime.cpp:742` (`[1. Mathematically established]`):**
   - `SpscAudioRingBuffer`'s `seq_cst` atomic seqlock has zero C++20 data races, **but** `TrackRuntime.cpp:742` currently ignores a `false` return from `tryReadLatestPlayhead(ph)`. Must be fixed with bounded retry + `lastValidPlayhead_` cache before Phase 0.4.1 `OD-2` testing.
6. **Empirical Apple Silicon M1 Pro CPU/Memory Profiling (`[4. Not yet experimentally validated]`):**
   - `13.58M MAC/s` (`48 kHz`) and `55.72M MAC/s` (`192 kHz`) per stereo track (`3.57 GMAC/s` for 64 tracks @ 192 kHz) are exact arithmetic counts, NOT measured wall-clock runtime. Multi-core scheduling, NEON auto-vectorization, transcendentals (`log10`/`ln`), and worker wake-up overhead on macOS `arm64` remain unmeasured until Phase 0.4.1 implementation runs in Logic Pro 11.
7. **Master Cross-Track Telemetry & UI (`OD-4` Scope Boundary):**
   - Remote track-to-master transport of the new Phase 0.4.1 metrics is intentionally deferred to Phase 0.4.2 (`TrackFeaturePayloadV2`, `336 B` payload / `352 B` wire).

---

## 3. Explicit Readiness Gate Prior to Phase 0.4.1 Implementation

Before authorizing Phase 0.4.1 C++ implementation, the following rules are frozen:
1. Preserve 100% of Phase 0.3.3 (`c0a9423a8ff6865d288861754572b57a58e9fdea`) AUv2 IDs, UDS V1 wire protocol, real-time 0-alloc / 0-lock audio callback, and 0-sample latency.
2. Fix `TrackRuntime.cpp:742` playhead `tryReadLatestPlayhead` caller handling in the same implementation batch.
3. Transcribe verbatim BS.1770-4 Annex 2 Table 4 coefficients directly from the published ITU standard before writing True Peak tests.
4. Do NOT claim ITU-R BS.1770-4, EBU R128 / Tech 3341 / Tech 3342, or IEC 61260 compliance in docs or UI before passing their respective reference test vectors.
