# MIXING DOCTOR — PHASE 0.4.1 DSP ANALYSIS ENGINE SPECIFICATION (REV 3.10)

- **Document ID:** `MD-PHASE-0.4.1-DSP-REV3_10`
- **Revision / Date:** `REV 3.10` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit reference `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz` `[EXISTING — SOURCE VERIFIED]`
- **Supported Channels:** Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo `[EXISTING — SOURCE VERIFIED]`
- **Authorization Status:** **SPECIFICATION & TECHNICAL AUDIT ONLY — ZERO IMPLEMENTATION AUTHORIZED**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across all seven REV 3.10 deliverables: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`. Where evidence is absent: **`NOT VERIFIED — INSUFFICIENT EVIDENCE`**.

---

## 1. Real-Time Audio Boundary, Timestamping & C++20 Ring Publication (`OD-1`, `OD-2`)

### 1.1 Audio-Thread Invariants & `steadyTimestampNs` Mitigation (`MixingDoctorPluginUtils.hpp:16–44`)
- **Preserved Phase 0.3.3 Guarantees (`[EXISTING — SOURCE VERIFIED]`):** Bit-transparent zero-latency pass-through (`setLatencySamples(0)`), zero heap allocations/mutexes in `processBlock`/`processBlockBypassed`, lock-free `audioGate_` (`kAudioEnabledBit = 1ULL << 63`, `TrackRuntime.hpp:125–126`), planar `SpscAudioRingBuffer` (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k).
- **`prepareToPlay` Host Callback Finding (`TrackPluginProcessor.cpp:54–59`, `MasterPluginProcessor.cpp:54–59`, `[EXISTING — SOURCE VERIFIED]`):** `prepareToPlay(sampleRate, samplesPerBlock)` computes `minFrames` using `std::max(samplesPerBlock, 64)` solely to size `SpscAudioRingBuffer`; it does **NOT** clamp, split, or enforce any host minimum or maximum block size (`NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED`).
- **RT Clock Risk & REV 3.10 Architectural Recommendation (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`):**
  In `MixingDoctor/plugins/common/MixingDoctorPluginUtils.hpp:16–44`, `capturePlayhead(...)` calls `steadyNowNs()` $\to$ `std::chrono::steady_clock::now()` directly on the real-time audio callback thread.
  - **Standard/Platform Reality:** C++20 provides **zero** lock-free, zero-syscall, or bounded-latency guarantee for `std::chrono::steady_clock::now()`. On macOS/Darwin, `libc++` lowering depends on OS/SDK (`mach_continuous_time()` / `clock_gettime_nsec_np(CLOCK_UPTIME_RAW)` / `commpage` vs fallback syscalls or one-time initialization), and Apple CoreAudio does NOT document `std::chrono::steady_clock::now()` as guaranteed real-time audio-safe. Empirical fast path $\neq$ formal RT guarantee (`NOT VERIFIED — INSUFFICIENT EVIDENCE`).
  - **REV 3.10 Recommendation (`[PROPOSED — NOT IMPLEMENTED]`):** Remove `steady_clock::now()` from the audio callback unless formally certified on Darwin; record monotonic `sampleOffset` + host-provided timestamps (`dawTimeSec`, `bpm`) on the audio thread and assign worker wall-clock timestamps upon descriptor consumption, **strictly separating four distinct timing quantities**:
    1. **Audio callback timeline:** `BlockDescriptor::sampleOffset` & `dawTimeSec` (RT-safe deterministic frame progression).
    2. **Worker consumption timestamp:** `workerConsumedSteadyNs` assigned when dequeuing on the worker thread.
    3. **Last valid audio observation age:** time since the most recent admitted non-idle callback (`numSamples > 0`) — reading an old queued descriptor MUST NEVER refresh stale audio age.
    4. **UI playhead freshness (`150 ms` TTL):** orthogonal live transport indicator timeout.

### 1.2 Proposed `BlockDescriptor` (40 B) & Dual-Ring SPSC Ordering (`[PROPOSED — NOT IMPLEMENTED]`)

| Field | Type | Offset | Size | Purpose |
|:---|:---|---:|---:|:---|
| `sampleOffset` | `uint64_t` | 0 | 8 B | Monotonic frame index (`0, N_0, N_0+N_1, ...`) |
| `numSamples` | `uint32_t` | 8 | 4 B | Callback frame count (`buffer.getNumSamples()`) |
| `channelCount` | `uint16_t` | 12 | 2 B | Active channel count (`1` = Mono, `2` = Stereo) |
| `flags` | `uint16_t` | 14 | 2 B | Bits: `isPlaying`, `isBypassed`, `dawTimeValid`, `discontinuityBefore` |
| `dawTimeSec` | `double` | 16 | 8 B | Host timeline position (`seconds`) |
| `bpm` | `double` | 24 | 8 B | Host tempo (`BPM`) |
| `steadyTimestampNs` | `uint64_t` | 32 | 8 B | Worker/certified monotonic timestamp (`steadyNowNs()` RT removal recommended) |

- **`descRing_` (`[PROPOSED — NOT IMPLEMENTED]`):** `32,768` (`2^15`) slots = `1,310,720 B` (`1.250 MiB`), power-of-2 bitmask SPSC ring.
- **Formal C++20 `release` / `acquire` Synchronization Chain (Option A):**
  1. Producer executes capacity guard: `hasAudio = (audioRing_.availableToWrite() >= numSamples)` and `hasDesc = (descRing_.availableToWrite() >= 1)` (eliminating baseline `kDoubleChunkFrames = 512` slicing in `TrackRuntime.cpp:549–576` & `MasterRuntime.cpp:254–281`).
  2. Inside the admit branch: write PCM into `audioRing_` (`pushBlock` / inline `pushBlockDouble`) $\to$ `audioWritePos_.store(w + numSamples, memory_order_release)` (*sequenced-before*) $\to$ write `BlockDescriptor` $\to$ `descWritePos_.store(dw + 1, memory_order_release)` (single linearizable commit point).
  3. Consumer loads `descWritePos_.load(memory_order_acquire)` **first**, establishing *synchronizes-with* $\implies$ *happens-before* visibility of both the descriptor and all `numSamples` PCM frames committed prior to `audioWritePos_.store(release)`.
- **7 Mandatory Architectural Assumptions & 4 Dual-Ring Failure Modes:**
  - *Assumptions:* (1) Strictly 1 audio producer + 1 worker consumer at runtime; (2) No concurrent `reset()`/`allocate()` without `disableAudioGateAndWaitForProducers()` + worker pause; (3) `audioWritePos_(release)` precedes `descWritePos_(release)`; (4) Consumer loads `descWritePos_(acquire)` before popping audio; (5) Producer admits whole callback atomically into both rings or drops both; (6) `readPos_` advances monotonically on worker only; (7) `audioRing_.capacity() >= max admitted numSamples`.
  - *Failure Modes Mitigated:*
    - `Mode 1 (Relaxed/reordered publication)`: If `descWritePos_` became visible before PCM/`audioWritePos_`, consumer reads stale/torn PCM. Fixed by strict *sequenced-before* `audioWritePos_(release) < descWritePos_(release)`.
    - `Mode 2 (Overrun under violated SPSC/capacity guard)`: Consumer reads overwritten slots if producer wraps. Prevented by `hasAudio && hasDesc` pre-check + monotonic consumer `readPos_`.
    - `Mode 3 (Non-atomic torn descriptor)`: Prevented by trivially copyable 40 B struct written strictly prior to `descWritePos_(release)`.
    - `Mode 4 (Unsynchronized reset() during audio callback)`: Prevented by `disableAudioGateAndWaitForProducers()` + `dspMutex_` lifecycle quiesce AND defensive consumer guard (`audioAvail < desc.numSamples` increments `descriptorAudioMismatchCount_`, clears both rings, triggers Strategy A reset).

### 1.3 Complete Callback Edge-Case Table `[PROPOSED — NOT IMPLEMENTED]`

| # | Case / Boundary Size | Exact Option A & Worker Handling |
|:---|:---|:---|
| 1 | `N == 0` (`numSamples == 0`) | Updates live `PlayheadSnapshot` seqlock & `isBypassed_`; latches any Play/Bypass edge into `discontinuityPending_`; writes `0` audio & `0` descriptors. |
| 2 | `N == 1` | Admitted atomically (`hasAudio >= 1 && hasDesc >= 1`); drains `1`-sample descriptor cleanly (`descRing_` holds `32,768` descriptors = `0.171 s` @ 192k). |
| 3 | `N == 4096` / `N == 4097` | Admitted atomically (`<= audioRing_.capacity()`); drained in worker sub-loops of `<= 2048` frames (`4096` = `2` chunks; `4097` = `2048+2048+1`, `discontinuityBefore` on chunk `0` only). |
| 4 | `N == 131,072` / `262,144` / `524,288` | Admitted atomically iff `N <= audioRing_.capacity()` at the prepared rate (`131,072` @ 44.1/48k; `262,144` @ 88.2/96k; `524,288` @ 176.4/192k) and ring is empty. |
| 5 | `N > audioRing_.capacity()` | Cleanly rejected by Option A (`audioFree < N` always true); `droppedSamples += N`, `++droppedAudioCallbacks`, `discontinuityPending = true`, `0` partial writes. |
| 6 | Mono / Stereo / Dynamic `1 <-> 2` | `desc.channelCount` tracked per block; `1`: ch1 zero-filled in ring, $C=1$, stereo metrics `valid=0`; on `1 -> 2`, ch1 IIR/FIR/STFT delay states zeroed before processing. |
| 7 | Non-finite (`NaN`, `+-Inf`) | Clamped to `0.0f` before IIR/FIR/STFT on worker thread; increments `nonFiniteSampleCount_`. |
| 8 | Concurrent `prepare()` / `release()` | `lifecycleMutex_` -> `disableAudioGateAndWaitForProducers()` drains active audio producers before resetting rings & `discontinuityPending_` under `dspMutex_`. |

---

## 2. Tripartite Historical Eligibility & Strategy A Discontinuity Policy (`OD-2`) `[PROPOSED — NOT IMPLEMENTED]`

- **Historical Block Eligibility:** $\text{eligible} = \text{desc.isPlaying} \land \neg\text{desc.isBypassed} \land \neg\text{bufferCorrupt}$ (unified across `TRACK` & `MASTER`, fixing `MasterRuntime.cpp:216, 232, 376–385`). Missing `dawTimeValid` never blocks accumulation (`TIME-02`).
- **Strategy A (`9` Components on Discontinuity):**
  - **Preserved (`2`):** (1) Integrated Loudness ($I$ accumulators); (2) LRA Histogram (`1,800` bins & count).
  - **Cleared / Zeroed (`7`):** (3) Active partial `100 ms` sub-block; (4) Momentary (`4`-slot) & Short-Term (`30`-slot) windows; (5) K-Weighting IIR (`2` stages/ch); (6) True Peak `4x` FIR delay line (`OD-5`); (7) S3 LPF (`4` biquads) + `9` BPFs (`27` biquads) + decimation phase `D`; (8) STFT frame & `50%` overlap buffer (`fillPos = 0`); (9) Live RMS / Peak / Phase correlation / Transient EMA.

---

## 3. Normative Loudness Specification (ITU-R BS.1770-4) & Reconciled 10-Scenario Audit

- **Block Indexing (`[MATHEMATICALLY DERIVED]`):** $L_h = \text{round}(0.1 F_s)$ (`100 ms`), $L_w = 4 L_h$ (`400 ms`), left-aligned $[j L_h, j L_h + L_w)$ for $j = 0 \dots \lfloor(N_{\text{total}}-L_w)/L_h\rfloor$; trailing $< 400\text{ ms}$ dropped; $|J_{\text{abs}}|=0 \implies -\infty$.
- **K-Weighting (`48 kHz` Tables 1–2 vs High Rates `[OFFLINE CALCULATION EXECUTED]`):** Prewarped bilinear transform across `44.1–192 kHz` matches `48 kHz` within `<= 0.0361 dB` over `50 Hz..20 kHz`; `20..40 kHz` high-frequency calibration remains `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.
- **`LUFS-01` & `LUFS-09` Analytical Proofs:** `LUFS-01` (`48 kHz`) transitions `-23.0000`, **`-24.2206`**, **`-25.9245`**, **`-28.7681`**, `-40.0000 LUFS`, $\Gamma_{\text{rel}} = \mathbf{-37.6220}$, $|J_{\text{rel}}| = 100$, $I_0 = \mathbf{-23.0643\text{ LUFS}}$. `LUFS-09` shifts `4 -> 5` retained windows identically across $3 \le \delta \le 4797$ samples @ `48 kHz`, giving **`0.964772 LU` (`0.9648 LU`)**.

| ID | Profile | $I_0$ (`48k`) | `512@48k` | `1024@48k` | `1024@44.1k` | `4096@48k` | Sweep Max `|δ|<=N` | Exact Cause of Deviation |
|:---|:---|---:|---:|---:|---:|---:|---:|:---|
| `LUFS-01` | 10s@-23 + 20s@-40 | **-23.0643** | **0.0377 LU** | 0.0331 LU | 0.0323 LU | 0.0370 LU | 0.0403 LU (`44.1k`) | $W_{100}$ crosses $\Gamma_{\text{rel}}$ when `+δ >= 288` |
| `LUFS-02` | 10s@-23 + 20s@-36 | **-27.3753** | 0.0041 LU | 0.0081 LU | 0.0088 LU | 0.0326 LU | 0.0355 LU (`44.1k`) | Linear energy ratio change (`J_rel=297`) |
| `LUFS-03` | 10s@-40 + 20s@-23 | **-23.0320** | 0.0023 LU | 0.0167 LU | 0.0162 LU | 0.0030 LU | 0.0173 LU | Boundary block crosses $\Gamma_{\text{rel}}$ |
| `LUFS-04` | 2s@-40 + 3s@-23 | **-23.2182** | 0.0159 LU | **0.1077 LU** | **0.1049 LU** | 0.0140 LU | 0.1263 LU (`44.1k`) | Short clip (`J_rel=30`); `-N` drops boundary blk |
| `LUFS-05` | 1s@-23 + 1s@-40 | **-23.6905** | 0.0536 LU | **0.2989 LU** | **0.2897 LU** | **0.4481 LU** | 0.4699 LU (`44.1k`) | Very short (`J_rel=10`); relative gate weight shift |
| `LUFS-06` | 5.0s@-23 + 5.0s@-40 | **-23.1296** | 0.0094 LU | 0.0656 LU | 0.0639 LU | 0.0755 LU | 0.0770 LU (`44.1k`) | Mixed block inclusion (`50 <-> 51`) |
| `LUFS-07` | 5.05s@-23 + 4.95s@-40 | **-23.1702** | 0.0093 LU | 0.0186 LU | 0.0202 LU | 0.0095 LU | 0.0516 LU (`44.1k`) | Sub-hop offset moves across 100 ms cell |
| `LUFS-08` | 5.025s@-23 + 4.975s@-40 | **-23.1920** | 0.0093 LU | 0.0648 LU | 0.0635 LU | 0.0716 LU | 0.0732 LU (`44.1k`) | Quarter-hop offset triggers 1-block gate flip |
| `LUFS-09` | 5s@-40 + 0.1s@-10 + 4.9s@-40 | **-16.0076** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | Single 100ms burst split (`4 -> 5` retained windows) |
| `LUFS-10` | 5s@-23 + 0.1s@-60 + 4.9s@-23 | **-23.0450** | 0.0000 LU | 0.0000 LU | 0.0000 LU | 0.0000 LU | 0.0000 LU | Total energy invariant inside `-23` bed |

---

## 4. Metric D — EBU Tech 3342 v3.0 LRA Normative vs. Proposed Audit (`OD-6`)

### 4.1 Normative Standard Requirements vs. Proposed Engineering Choices (REV 3.10 Indexing Resolution)
- **Normative Core (`[MATHEMATICALLY DERIVED]`):** ITU-R BS.1770-4 K-weighting + `-0.691` channel sum; EBU Tech 3341 / Tech 3342 v3.0 (`2016`) `3.0 s` sliding blocks (`<= 0.1 s` hop), `-70.0 LUFS` absolute gate, relative gate $\Gamma_{\text{LRA}} = S_{\text{ungated}} - 20.0\text{ LU}$, and $P_{95} - P_{10}$. EBU Tech 3342's informative MATLAB reference (`LoudnessRange.m`) uses 1-based index `round((N - 1) * PRC / 100 + 1)` ($\equiv$ 0-based `round((N - 1) * p)`).
- **MIXING DOCTOR Proposed Engineering Choices (`[PROPOSED — NOT IMPLEMENTED]`):**
  1. Proposed Nearest-Rank 0-based index $k_p = \lceil p \cdot N \rceil - 1$. **REV 3.10 Audit Discovery (`[OFFLINE CALCULATION EXECUTED]`):** Across `LRA-01..16`, Nearest-Rank matches EBU MATLAB `round((N-1)*p)` identically (`0.0000 LU`) on **14/16** scenarios (`LRA-01..12, 15, 16`), **but diverges measurably on steep small/truncated distributions**: **`LRA-13`** ($N_{\text{rel}}=6$: `0.8824 LU` NR vs **`0.7059 LU`** EBU MATLAB, `-0.1765 LU`) and **`LRA-14`** ($N_{\text{rel}}=127$: `14.5327 LU` NR vs **`14.1699 LU`** EBU MATLAB, **`-0.3628 LU`**). Alignment to `round((N-1)*p)` should be evaluated prior to C++ freeze against official `seq-3342-*.wav` vectors (`[NOT TESTED]`).
  2. Fixed-memory `1,800`-bin `0.05 LU` histogram (`[-70.0, +20.0]`, `28,800 B`): index `i = clamp(floor((S - (-70.0)) / 0.05), 0, 1799)` after pre-gating $S_j > -70.0\text{ LUFS}$. Any signal $\ge +20.0\text{ LUFS}$ saturates safely into bin `1799` (`[+19.95, +20.00]`).
  3. Self-consistent `HistGam` (`Gamma_LRA,hist` computed from bin centers $c_i$) yields `MaxError = 0.0399 LU`, `RMSE = 0.0219 LU` vs NR reference (`0.0899 LU` Hybrid straddling risk on `LRA-03` bin `622`). Normative EBU compliance cannot be claimed until official WAV vectors run (`[NOT TESTED]`).

### 4.2 Reconciled 16-Scenario LRA Table (`[OFFLINE CALCULATION EXECUTED]`)

| ID | Dur | $N_{\text{tot}}$ | $N_{\text{abs}}$ | $N_{\text{rel}}$ | `NR` Ref | `EBU MATLAB` | `Floor` | `HistGam` ($N_h$/LRA/$|\Delta_{\text{NR}}|$) | Hybrid ($N_h$/$|\Delta_{\text{NR}}|$) |
|:---|---:|---:|---:|---:|---:|---:|---:|:---|:---|
| `LRA-01` | 20.0s | 171 | 171 | 171 | **0.0000** | 0.0000 | 0.0000 | 171 / **0.0000** / 0.0000 | 171 / 0.0000 |
| `LRA-02` | 40.0s | 371 | 371 | 371 | **15.0000** | 15.0000 | 15.0000 | 371 / **15.0000** / 0.0000 | 371 / 0.0000 |
| `LRA-03` | 60.0s | 571 | 571 | 563 | **23.9399** | 23.9399 | 23.8898 | 563 / **23.9000** / **0.0399** | **562 / 0.0899** |
| `LRA-04` | 90.0s | 871 | 871 | 871 | **18.0000** | 18.0000 | 18.0000 | 871 / **18.0000** / 0.0000 | 871 / 0.0000 |
| `LRA-05` | 45.0s | 421 | 421 | 421 | **2.8604** | 2.8604 | 2.8604 | 421 / **2.9000** / 0.0396 | 421 / 0.0396 |
| `LRA-06` | 180.0s | 1771 | 1771 | 1771 | **1.1155** | 1.1155 | 1.1155 | 1771 / **1.1000** / 0.0155 | 1771 / 0.0155 |
| `LRA-07` | 300.0s | **2971** | **2971** | **2000** | **12.0000** | 12.0000 | 12.0000 | 2000 / **12.0000** / 0.0000 | 2000 / 0.0000 |
| `LRA-08` | 120.0s | **1171** | **1171** | **800** | **14.0000** | 14.0000 | 14.0000 | 800 / **14.0000** / 0.0000 | 800 / 0.0000 |
| `LRA-09` | 60.0s | 571 | 571 | 571 | **0.0000** | 0.0000 | 0.0000 | 571 / **0.0000** / 0.0000 | 571 / 0.0000 |
| `LRA-10` | 75.0s | 721 | 721 | 721 | **5.3835** | 5.3835 | 5.3835 | 721 / **5.3500** / 0.0335 | 721 / 0.0335 |
| `LRA-11` | 90.0s | 871 | 871 | 871 | **18.0867** | 18.0867 | 18.0867 | 871 / **18.0500** / 0.0367 | 871 / 0.0367 |
| `LRA-12` | 5.0s | 21 | 21 | 21 | **2.7755** | 2.7755 | 2.7755 | 21 / **2.7500** / 0.0255 | 21 / 0.0255 |
| `LRA-13` | 3.5s | 6 | 6 | 6 | **0.8824** | **0.7059** | 0.7059 | 6 / **0.9000** / 0.0176 | 6 / 0.0176 |
| `LRA-14` | 30.0s | **271** | **129** | **127** | **14.5327** | **14.1699** | 14.4452 | 127 / **14.5500** / 0.0173 | 127 / 0.0173 |
| `LRA-15` | 50.0s | 471 | 471 | 471 | **16.0000** | 16.0000 | 16.0000 | 471 / **16.0000** / 0.0000 | 471 / 0.0000 |
| `LRA-16` | 100.0s | 971 | 971 | 971 | **13.6262** | 13.6262 | 13.6222 | 971 / **13.6500** / 0.0238 | 971 / 0.0238 |

---

## 5. True Peak (`OD-5`) & S3 Hybrid LF Spectral Bank (`OD-3`)

### 5.1 True Peak Polyphase Proof (`[UNRESOLVED — IMPLEMENTATION BLOCKED]`)
- `x(t) = sin(2*pi*(Fs/4)*t + pi/4)` yields True Peak **`0.0000 dBTP`** vs Sample Peak **`-3.0103 dBFS`** (`+3.0103 dB` overshoot); normalized `{+1,+1,-1,-1}` (`0.0000 dBFS`) yields **`+3.0103 dBTP`**.
- **Polyphase Exact Structure:** `48`-tap prototype filter split into `4` polyphase branches of **`12` taps per phase**. Each input sample produces `4` oversampled outputs (`4 * 12 = 48 MAC/input sample/ch` = `96 MAC/stereo frame` = **`18.432 M MAC/s`** = `36.864 MFLOP/s` @ 192 kHz, Interp A — NOT `4 * 48 = 192` MAC/sample/ch!). **C++ coding STRICTLY BLOCKED pending official ITU-R BS.1770-4 Table 4 literal transcription.**

### 5.2 S3 Hybrid Spectral Bank (`[MATHEMATICALLY DERIVED]` / `[OFFLINE CALCULATION EXECUTED]` / `[NOT TESTED]`)
> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

- **Transfer Equations:** Decimation $D \in \{16, 32, 64\}$ to $F_{s,\text{lf}} \in \{2756.25, 3000.0\}\text{ Hz}$; 8th-order Butterworth LPF ($4$ bilinear DF2T `double` biquads, $f_c = 300.0\text{ Hz}$); 9 6th-order Butterworth BPFs (`3` DF2T `double` biquads/band, $m = -16 \dots -8$, exact centers `25.12–158.49 Hz`, `-3 dB` span `[22.39, 177.83] Hz`).
- **Dual Pole Margins & IEEE-754 `double` Necessity:**
  - **LPF (`300 Hz`):** `min(1 - |p|) = 0.001913` @ `192 kHz` (`0.008302` @ 44.1k, `0.007630` @ 48k, `0.004160` @ 88.2k, `0.003823` @ 96k, `0.002082` @ 176.4k).
  - **BPF (`25.12 Hz`):** `min(1 - |p|) = 0.002729` (`0.00273` @ `3000 Hz`; `0.002970` @ `2756.25 Hz`).
  - **`float32` vs `double` Risk (`[OFFLINE CALCULATION EXECUTED]`):** At `192 kHz`, quantizing LPF coefficients to IEEE-754 `float32` shifts cascaded DC gain by `+0.0050 + 0.0014 + 0.0050 - 0.0022 dB` and risks DF2T limit cycles/stopband degradation near `r = 0.998087`; IEEE-754 `double` coefficients and DF2T state (`53`-bit mantissa) are strictly mandatory.
- **`k=1` Attenuation & Reduction Ratio:** Passband droop `0.000160 dB` @ `158.49 Hz` (`0.001009 dB` @ `177.83 Hz`); `k=1` `[2578.42, 2934.08] Hz >= 149.53 dB` (`176.4k`), `[2822.17, 3177.83] Hz >= 155.80 dB` (`192k`). Reduction ratio @ 192k: `51.840 M / (7.680 M + 0.810 M = 8.490 M)` = **`6.1060x` (`6.11x`)**. C++ runtime execution remains **`[NOT TESTED]`**.

---

## 6. Authoritative 52-Parameter Cross-Document Consistency Matrix (REV 3.10)

| # | Parameter | Authoritative Reconciled Value (REV 3.10) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (referenced, not locally verified); `64/64` ZIP SHA-256 matched | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Provenance Separation | `.git` absent (`NOT VERIFIED — INSUFFICIENT EVIDENCE` via Git); `64/64` files match reference ZIP byte-for-byte | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Host Shell Environment | Container `GNU bash 5.2.15(1)-release (x86_64-pc-linux-gnu)`; Apple macOS `/bin/bash 3.2.57` absent | Shell | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Dynamic Mono ↔ Stereo Rule | Zero-fill ch1 in `SpscAudioRingBuffer`; zero ch1 IIR/FIR/STFT delay on `1->2`; disable stereo metrics on `1` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 7 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 8 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`32..1024` is user I/O menu setting only) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 9 | Mathematical Callback Endpoints | `1024@44.1k = 23.2200 ms`; `4096@44.1k = 92.8798 ms` (analytical endpoints, not observed traces) | ms | `[MATHEMATICALLY DERIVED]` |
| 10 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 empirical runtime traces collected (`NOT VERIFIED — INSUFFICIENT EVIDENCE`) | Status | `[NOT TESTED]` |
| 11 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 13 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 14 | Large Buffer Admission Ceiling | `N <= audioRing_.capacity()` (`131,072` / `262,144` / `524,288` rate-scaled); `N > capacity()` dropped atomically | Frames | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16` @ 192k) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | `BlockDescriptor` Struct Size & Layout | `40` (`sampleOffset+numSamples+channelCount+flags+dawTimeSec+bpm+steadyTimestampNs`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | `steadyTimestampNs` RT Safety & Mitigation | `std::chrono::steady_clock::now()` (`MixingDoctorPluginUtils.hpp:16-28`) lacks C++/Apple RT guarantee; recommend audio `sampleOffset` + worker wall-clock assignment | Status | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 18 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock/edge latch only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` consumed only on admitted `N>0`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | C++20 SPSC Ordering & Failure Guards | `audioWritePos_(release)` sequenced-before `descWritePos_(release)` synchs-with `descWritePos_(acquire)`; 7 invariants + mismatch reset | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 21 | Discontinuity Strategy (`Strategy A`) | Clear 9 components (K-wt, S3 `31` biquads+phase, STFT `fillPos=0`, TP delay, M/S, partial `100 ms`, EMA); keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 22 | Timestamp Freshness Separation | Audio frame offset, worker wall-clock consumption, last valid audio age, and `150 ms` UI playhead TTL strictly separated | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 23 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 24 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 25 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 26 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 27 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 28 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 29 | LRA Normative Core (EBU Tech 3342 v3.0) | `3.0 s` (`30` sub-blocks) / `<= 0.1 s` hop / `-70.0 LUFS` abs gate / `S_ungated - 20.0 LU` rel gate / `P95 - P10` | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 30 | LRA Indexing: EBU MATLAB vs Proposed NR | EBU `round((N-1)*p)` vs Proposed `ceil(p*N)-1`: match 14/16, differ on `LRA-13` (`-0.1765 LU`) & `LRA-14` (`-0.3628 LU`) | Index / LU | `[OFFLINE CALCULATION EXECUTED]` |
| 31 | LRA Histogram Design & Bounds | `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, `>=+20` clamped to bin `1799`; `HistGam MaxError=0.0399 LU`, `RMSE=0.0219` | Bins / LU | `[OFFLINE CALCULATION EXECUTED]` |
| 32 | LRA 3-Stage Counts (`LRA-07/08/14`) | `LRA-07`: `N_total=2971, N_abs=2971, N_rel=2000`; `LRA-08`: `1171/1171/800`; `LRA-14`: `271/129/127` | Counts | `[OFFLINE CALCULATION EXECUTED]` |
| 33 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 `48` double literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 34 | True Peak Complexity (`Interp A` vs `B`) | Interp A (`4` phases $\times$ `12` taps/phase = `48` MAC/sample/ch): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); legacy Interp B `73.728 M` rejected | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 35 | S3 Frequency Span & BPF Bank (`OD-3`) | `9` bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 36 | S3 Decimation & 8th-Order LPF | `D in {16,32,64}`; `Fs_lf in {2756.25, 3000.0} Hz`; 8th-ord Butter `300 Hz`, droop `0.000160 dB` @ `158.49 Hz` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 37 | S3 `k=1` Aliasing, Poles & `double` Precision | `k=1` atten `>=149.53 dB` (`176.4k`) / `>=155.80 dB` (`192k`); `min(1-|p|) LPF = 0.001913 @ 192k`, `BPF = 0.002729 @ 3k`; IEEE `double` mandated | dB / Margin | `[MATHEMATICALLY DERIVED]` |
| 38 | S3 LF CPU Reduction Ratio | `6.1060x -> 6.11x` @ 192k (`51.840 M` vs `7.680 M LPF + 0.810 M BPF = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 39 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 40 | Baseline `BasicAnalyzer` Exact Op Count | `0.3.3`: `2.112 M bfly/s * 16 FLOP (w*=wLen)` + Hann + `213` bands = `34.416 MFLOP/s` (`35.184 M` w/ `pushSamples` @ 192k) | MFLOP/s | `[OFFLINE CALCULATION EXECUTED]` |
| 41 | Proposed STFT Dual-Ch LUT (`50%` Hann) | `51.840 MFLOP/s` (`25.920 M MAC-eq/s`) @ 192k generic `10 FLOP/bfly`; `47.232 MFLOP/s` trivial-twiddle lower bound | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 42 | Packed `L+iR` STFT: Explicit vs Power-Folded | `50%` @ 192k: Explicit `8*(N/2-1)` unpack (`1.536 M` = `~8*Fs`) -> `28.416 MFLOP/s` (`14.208 M MAC-eq/s`); Folded `4*(N/2-1)` -> `27.648 M` (`13.824 M MAC-eq/s`); `75%` Exp: `56.831 M` | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 43 | Post-FFT Spectral Bands & Descriptors | `8 legacy + 21 mid/high 1/3-oct + Transient Flux + Centroid/Rolloff/Flatness/Slope = 0.858 M MAC-eq/s` (`1.716 MFLOP/s` @ 192k) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 44 | Stereo Cross-Term & Sanitization | `sum(L*R) = 0.192 M MAC-eq/s` (`0.384 MFLOP/s` @ 192k); `!std::isfinite` = `384,000` checks/s | MAC-eq / Checks | `[MATHEMATICALLY DERIVED]` |
| 45 | Total Reconciled Worker DSP (@ 192k, no TP) | `Dual-Ch LUT: 40.461 M MAC-eq/s (80.922 MFLOP/s)`; Packed Explicit: `28.749 M` (`57.498 MFLOP/s`); Packed Folded: `28.365 M` (`56.730 MFLOP/s`) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 46 | Total Reconciled Worker DSP (@ 192k, +TP A) | `Dual-Ch LUT + TP A: 58.893 M MAC-eq/s (117.786 MFLOP/s)`; Packed Explicit + TP A: `47.181 M` (`94.362 MFLOP/s`); Packed Folded + TP A: `46.797 M` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 47 | Quantified Memory Cat A / B / C (@ 192k) | Cat A: `4,259,848 B` `[EXISTING — SOURCE VERIFIED]`; Cat B: `1,555,480 B` (Proposed); Cat C: `8,192 B` (`NOT VERIFIED` provisional estimate) | Bytes | `[MATHEMATICALLY DERIVED]` |
| 48 | Quantified Total RAM & 65-Inst Scaling | `@ 192k: 5,823,520 B (5.554 MiB), 65x=378,528,800 B (360.99 MiB)`; `@ 48k: 2,505,760 B (2.390 MiB), 65x=155.33 MiB` | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 49 | Unquantified Dynamic Runtime/Host Memory | `SessionRegistry`, `UdsServer`/`UdsTransport`, `std::string`/`std::deque`, allocator/JUCE/AU host overhead (`NOT VERIFIED — INSUFFICIENT EVIDENCE`) | Status | `[NOT TESTED]` |
| 50 | Build & Install Script Audit Status | `4` scripts SHA-256 + `bash -n` rc `0` (GNU `5.2.15`); `install:172` (`SIGPIPE` `141`), `:263` (`rollback_failed` exit masked), Apple Bash `3.2.57` & `test_install_step0_3.sh` unrun | Shell | `[NOT EXECUTED]` |
| 51 | Test Evidence Classification | Existing repo (`18` files in `tests/`), Offline Python executed, C++/shell specified unrun, Proposed future telemetry, Blocked (`TP`/`steadyNowNs`) | Matrix | `[EXISTING — SOURCE VERIFIED]` |
| 52 | Hardware/Compliance Blockers & Verdict | Table 4, EBU WAV, HF K-wt, `steadyNowNs` Darwin RT, Logic 11, arm64 CPU, macOS Bash `3.2.57` open; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF DSP SPECIFICATION REV 3.10**
