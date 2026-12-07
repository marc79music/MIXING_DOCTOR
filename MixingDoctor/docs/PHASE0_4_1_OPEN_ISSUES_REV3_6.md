# MIXING DOCTOR — PHASE 0.4.1 OPEN ISSUES & DECISION LOG (REV 3.6)

- **Document ID:** `MD-PHASE-0.4.1-ISSUES-REV3_6`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

- **[Verified by Source Inspection]** — Inspected directly in the actual repository source code at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`.
- **[Verified by Mathematical Calculation]** — Analytically derived or computed via IEEE-754 double precision script.
- **[Proposed Specification]** — Proposed engineering design for Phase 0.4.1 (NOT yet implemented in Phase 0.3.3).
- **[Blocked by Missing Authoritative Reference Data]** — Implementation blocked until official specification tables/vectors are provided.
- **[Not Yet Validated on Apple Silicon]** — Requires native compilation, automated test execution, or Logic Pro 11 verification on physical macOS hardware.

---

## 1. Status of Architectural Decisions (`OD-1` .. `OD-6`)

| Decision ID | Subject / Scope | Architectural Decision & Resolution in REV 3.6 | Epistemic Status |
|:---|:---|:---|:---|
| **`OD-1`** | **Real-Time Audio Thread Safety & SPSC Queues** | Retain planar lock-free audio ring (`SpscAudioRingBuffer`, $131,072$ to $524,288$ frames). Parallel lock-free SPSC metadata ring (`BlockDescriptor`, $32,768$ slots, $1.25\text{ MiB} = 1.31\text{ MB}$). Adopt Option A (Atomic Whole-Callback Admission) with drop-both policy. Guaranteed zero desynchronization, zero locks, and zero heap allocations on the audio thread. | **RESOLVED & SPECIFIED** |
| **`OD-2`** | **Transport-Accurate Gating & Discontinuity Decoupling** | Formally decoupled into Tripartite Model: (A) Historical block eligibility (`isPlaying && !isBypassed && audioValid && descValid`), (B) Preceding discontinuity handling via Strategy A Full Reset (flush partial $100\text{ ms}$, reset sliding windows, zero IIR/FIR delay lines, preserve cumulative $I$ and LRA), (C) Live transport freshness ($150\text{ ms}$ timeout). Adopt Policy 1 (Callback-Boundary Semantics) with bounded uncertainty $\le 23.22\text{ ms}$ in Logic Pro. | **RESOLVED & SPECIFIED** |
| **`OD-3`** | **S3 Low-Frequency Hybrid Spectral Bank** | Multi-rate decimation ($D=16, 32, 64$) with 8th-order Butterworth anti-aliasing LPF ($f_c=300.0\text{ Hz}$) and 9 6th-order Butterworth BPFs ($25\text{–}160\text{ Hz}$). Verified $> 149.4\text{ dB}$ alias rejection across all 6 sample rates. Exact $6.11\times$ LF CPU reduction ($51.84\text{ M} \to 8.49\text{ M MAC/s}$) @ $192\text{ kHz}$. Verbatim non-IEC 61260 disclaimer preserved. | **RESOLVED & SPECIFIED** |
| **`OD-4`** | **Protocol V1 Strict Preservation & V2 Deferral** | Protocol V1 byte layout and message types preserved 100% byte-for-byte. Phase 0.4.1 DSP features are transmitted within existing `AnalysisResult` and telemetry structures without breaking Phase 0.3.3 IPC. Protocol V2 deferred. | **RESOLVED & PRESERVED** |
| **`OD-5`** | **True Peak Oversampling Architecture** | Target architecture: 4x polyphase FIR oversampling. 45-degree unit sine math corrected: continuous True Peak is **$0.0000\text{ dBTP}$**, Sample Peak is **$-3.0103\text{ dBFS}$**, relative overshoot is **$+3.0103\text{ dB}$**. Polyphase derivation establishes $48 / 4 = 12$ taps/phase, $48$ MACs/sample/ch, $96$ MACs/sample/stereo. Interpretation A ($18.432\text{ M MAC/s}$ @ $192\text{ kHz}$) reconciled against Interpretation B overcount ($73.728\text{ M MAC/s}$). Implementation BLOCKED pending Table 4 literals. | **TARGET PRESERVED; IMPLEMENTATION BLOCKED** |
| **`OD-6`** | **LRA Percentile Methodology & Binning** | Evaluated 16 scenarios. Locked nearest-rank index $\lceil p \cdot N_{\text{rel}} \rceil - 1$ as normative reference. $1800$-bin histogram ($0.05\text{ LU}$ resolution) exhibits Max Error of **$0.0336\text{ LU}$** (`LRA-13`) and RMS Error of **$0.0163\text{ LU}$** (well within $\le 0.10\text{ LU}$ tolerance). | **RESOLVED & SPECIFIED** |

---

## 2. Five Open Technical Reservations (Implementation Blockers)

Implementation of Phase 0.4.1 remains strictly blocked until the following five items are resolved:

### Blocker 1 — ITU-R BS.1770-4 Annex 2 Table 4 Coefficients Verification
- **Issue:** The official 48-coefficient FIR filter table specified in Recommendation ITU-R BS.1770-4 (10/2015), Annex 2, Section 2, Table 4 has not been transcribed and checksum-verified from the official ITU document.
- **Resolution Path:** Obtain official ITU-R BS.1770-4 publication, extract the 48 double-precision floating-point coefficients, verify polyphase phase ordering ($p=0,1,2,3$), symmetric delay properties, and unity gain calibration.
- **Current Status:** **BLOCKING TRUE PEAK C++ IMPLEMENTATION.**

### Blocker 2 — EBU Tech 3341 Official Bitstream Compliance Suite
- **Issue:** Formal EBU R128 and ITU-R BS.1770 compliance requires running official bitstream test suites (`seq-3341-*.wav` and `seq-3342-*.wav` 24-bit/48 kHz test vectors) through the C++ DSP engine.
- **Resolution Path:** Download official EBU Tech 3341/3342 test WAV files, create automated harness (`tests/test_ebu_compliance.cpp`), and verify that output matches expected LUFS and LRA values within $\pm 0.1\text{ LU}$.
- **Current Status:** **PENDING IMPLEMENTATION PHASE AUTHORIZATION.**

### Blocker 3 — High-Frequency K-Weighting Shelf ($88.2\text{–}192\text{ kHz}$) Bilinear Transform Mapping
- **Issue:** Standard ITU-R BS.1770-4 provides biquad coefficients for $48\text{ kHz}$. At elevated rates ($88.2\text{ kHz} \dots 192\text{ kHz}$), naive bilinear transform mapping can introduce high-frequency warping near Nyquist without frequency pre-warping.
- **Resolution Path:** Implement continuous-time analog prototype filter with bilinear transform mapping pre-warped at $f_{\text{shelf}} = 1681.97\text{ Hz}$, and verify magnitude response against the ideal analog curve up to $40\text{ kHz}$.
- **Current Status:** **ANALYTICALLY MODELED; REQUIRES BENCHMARKING.**

### Blocker 4 — Transient Density Smoothing Tuning on Real-World Multitrack Stems
- **Issue:** Transient density EMA smoothing constants require empirical evaluation on diverse musical material (drums, acoustic guitar, vocals, synth pads) inside Logic Pro 11 to avoid over-triggering or sluggish visual decay.
- **Resolution Path:** Conduct listening and visual metering sessions with real-world Logic Pro 11 multitrack stems once Phase 0.4.1 is authorized.
- **Current Status:** **DEFERRED TO EMPIRICAL TUNING PHASE.**

### Blocker 5 — Apple Silicon Hardware Micro-Benchmarks (M1 Pro CoreAudio Priority)
- **Issue:** Theoretical MAC operation counts ($8.49\text{ M MAC/s}$ LF bank, $18.49\text{ M MAC/s}$ active total) demonstrate algorithmic efficiency, but physical core utilization, NEON auto-vectorization, and cache line pressure have not been profiled under real-world macOS CoreAudio priority.
- **Resolution Path:** Build Phase 0.4.1 AUv2 components on macOS Apple Silicon, attach Instruments (`CPU Profiler`, `Time Profiler`), and record nanosecond execution times across 32 concurrent tracks in Logic Pro 11.
- **Current Status:** **PENDING IMPLEMENTATION AUTHORIZATION.**

---

## 3. Implementation Authorization Status

- **Status:** **STRICTLY NOT AUTHORIZED.**
- Implementation of Phase 0.4.1 is **PROHIBITED** until the user explicitly issues an implementation authorization prompt.
- The repository baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`) remains 100% untouched.

---
**END OF OPEN ISSUES REV 3.6**
