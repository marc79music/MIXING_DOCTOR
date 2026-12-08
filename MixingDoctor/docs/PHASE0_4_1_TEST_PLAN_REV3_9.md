# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN & VERIFICATION SPECIFICATION (REV 3.9)

- **Document ID:** `MD-PHASE-0.4.1-TEST-REV3_9`
- **Revision / Date:** `REV 3.9` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (`public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`; expected commit ref `c0a9423a8ff6865d288861754572b57a58e9fdea`; `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO EXECUTABLE TESTS CREATED OR MODIFIED IN `MixingDoctor/tests/`**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Historical Eligibility, Dynamic Channels & Discontinuity Matrix (`DISC-01` .. `DISC-12`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Input Sequence & State | Expected Behavior & Verification Invariant | Status |
|:---|:---|:---|:---|:---|
| `DISC-01` | Continuous Valid Playback | Audio + desc rings fed; `isPlaying=true, isBypassed=false, discontinuityBefore=false`. | Normal accumulation into $I$ and LRA; M/S windows advance smoothly. | `[NOT TESTED]` |
| `DISC-02` | Audio Ring Overflow | Worker stalls $> 3.0\text{ s}$; audio ring fills (`131,072` / `262,144` / `524,288` rate-scaled). | Option A drops whole callback (`0` audio + `0` desc), increments `droppedSamples_` & `droppedAudioCallbacks_`, sets `discontinuityPending_=true`. | `[NOT TESTED]` |
| `DISC-03` | Descriptor Ring Overflow | Worker stalls with `1`-sample callbacks (`32,768` desc filled in `0.171 s` @ 192k). | Option A drops both audio & descriptor atomically; zero orphan audio frames. | `[NOT TESTED]` |
| `DISC-04` | First Valid Block After Overflow | Next `N > 0` block arrives (`isPlaying=true, isBypassed=false`). | `discontinuityPending_.exchange(false)` inside admit branch sets `discontinuityBefore=true`; Strategy A clears transient/IIR/FIR/STFT/partial `100 ms`; current block accumulates into preserved $I$ & LRA. | `[NOT TESTED]` |
| `DISC-05` | Worker Scheduling Backlog ($500\text{ ms}$) | Worker paused $500\text{ ms}$; historical descriptors queued. | Worker drains queued blocks (looping `>2048`-sample callbacks in sub-chunks with `discontinuityBefore` on chunk `0` only) with historical flags intact; output matches unlagged run. | `[NOT TESTED]` |
| `DISC-06` | Worker Thread Stop/Restart | `release()` / `prepare()` lifecycle cycle during session. | `disableAudioGateAndWaitForProducers()` drains producers; queues, `discontinuityPending_`, and filter states reset cleanly under `dspMutex_`. | `[NOT TESTED]` |
| `DISC-07` | Stop Transport Transition | `isPlaying=false, isBypassed=false`. | Accumulation into $I$ and LRA freezes immediately; cumulative sums preserved untouched. | `[NOT TESTED]` |
| `DISC-08` | Bypass Plugin Transition (TRACK & MASTER) | `isPlaying=true, isBypassed=true`. | Both TRACK and MASTER freeze $I$ and LRA accumulation; live telemetry reflects bypass boundary safely. | `[NOT TESTED]` |
| `DISC-09` | Non-Finite Sample Injection | `NaN`, `+Inf`, `-Inf` float/double samples. | Clamped to `0.0f` on worker thread before IIR/FIR/STFT; `nonFiniteSampleCount_` incremented; K-weight/S3 states unpoisoned. | `[NOT TESTED]` |
| `DISC-10` | Rapid Zero-Drop Discontinuity | `Play -> Stop -> Play` across callbacks with zero samples lost. | `discontinuityBefore=true` flushes partial 100 ms cell & zeros filter states; long-term $I$/LRA intact. | `[NOT TESTED]` |
| `DISC-11` | Zero-Length Callback (`numSamples=0`) | `processBlock` invoked with `0` samples on Play/Bypass transition. | Updates live playhead/bypass snapshot; latches any transport/bypass edge into `discontinuityPending_`; `0` audio & `0` descriptors pushed (`0` orphans). | `[NOT TESTED]` |
| `DISC-12` | Dynamic `Mono <-> Stereo` Transition | Stereo (`2`) $\to$ Mono (`1`) $\to$ Stereo (`2`) callbacks. | On `1`: ch1 zero-filled in `SpscAudioRingBuffer`, $C=1$, stereo correlation `valid=0`. On `1->2`: ch1 IIR/FIR/STFT delay states zeroed before processing ch1 audio. | `[NOT TESTED]` |

---

## 2. Policy 1 Callback-Boundary & Transition Matrix (`TRANS-01` .. `TRANS-06`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Configuration (Analytical Test Point) | Expected Timing & State Invariant | Status |
|:---|:---|:---|:---|:---|
| `TRANS-01` | Boundary Quantization (`128` samples) | $128\text{ samples @ }48\text{ kHz}$ ($\Delta t = 2.6667\text{ ms}$). | Entire callback inherits boundary state; timing uncertainty $\le 2.67\text{ ms}$; loudness sensitivity depends on signal (`LUFS-01`..`10`). | `[NOT TESTED]` |
| `TRANS-02` | Boundary Quantization (`512` samples) | $512\text{ samples @ }48\text{ kHz}$ ($\Delta t = 10.6667\text{ ms}$). | Entire callback inherits boundary state; uncertainty $\le 10.67\text{ ms}$ (`0.0377 LU` max on `LUFS-01`). | `[NOT TESTED]` |
| `TRANS-03` | Theoretical Callback Endpoints (`1024` / `4096`) | `1024 @ 44.1 kHz` ($\Delta t = 23.2200\text{ ms}$) and `4096 @ 44.1 kHz` ($\Delta t = 92.8798\text{ ms}$). | Purely mathematical test endpoints (NOT measured Logic Pro runtime limits); validates whole-block inheritance without sub-callback slicing. | `[NOT TESTED]` |
| `TRANS-04` | Rapid Transport Toggle | 3 consecutive 256-sample blocks: `Play, Stop, Play`. | Block 1 accumulates; Block 2 freezes; Block 3 executes Strategy A reset and resumes accumulation. | `[NOT TESTED]` |
| `TRANS-05` | Bypass Toggle Parity | 3 consecutive 256-sample blocks: `Active, Bypassed, Active`. | Identical behavior on TRACK and MASTER runtimes (fixes `MasterRuntime.cpp:216,232`). | `[NOT TESTED]` |
| `TRANS-06` | TRACK vs MASTER Semantic Parity | Identical double & float streams routed to TRACK and MASTER. | Bit-identical $I$, LRA, $M$, $S$, and drop accounting across `float` and inline `pushBlockDouble`. | `[NOT TESTED]` |

---

## 3. Timeline, `dawTimeValid` & `steadyTimestampNs` RT Matrix (`TIME-01` .. `TIME-07`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Timeline / Clock Inputs | Expected Invariant | Status |
|:---|:---|:---|:---|:---|
| `TIME-01` | Continuous Valid DAW Time | `isPlaying=true, dawTimeValid=true`, monotonic time. | Normal accumulation; `discontinuityBefore=false`. | `[NOT TESTED]` |
| `TIME-02` | Playback Without Valid DAW Time | `isPlaying=true, dawTimeValid=false`. | **Accumulation proceeds normally**; missing timestamp never blocks loudness integration. | `[NOT TESTED]` |
| `TIME-03` | Loop Wrap Jump | `dawTimeSec` jumps $16.0\text{ s} \to 0.0\text{ s}$ ($\Delta t < 0$). | Strategy A reset fires cleanly; $I$ & LRA sums preserved. | `[NOT TESTED]` |
| `TIME-04` | Forward Seek / Scrub | `dawTimeSec` jumps $+45.0\text{ s}$ ($|\Delta t - \Delta t_{\text{exp}}| > 0.5\text{ s}$). | Strategy A reset fires cleanly; $I$ & LRA sums preserved. | `[NOT TESTED]` |
| `TIME-05` | Single-Block `dawTimeValid` Drop | Valid $\to$ invalid $\to$ valid over 3 callbacks. | No false jump triggered if sample continuity holds. | `[NOT TESTED]` |
| `TIME-06` | Playhead Seqlock Retries | Concurrent writer during `tryReadLatestPlayhead()`. | Reader retries cleanly under `seq_cst` without torn read. | `[NOT TESTED]` |
| `TIME-07` | `steadyNowNs()` Darwin CoreAudio RT Audit | `MixingDoctorPluginUtils.hpp:16–28` (`steady_clock::now()`) on audio thread. | Verify Darwin `commpage` / zero-syscall RT execution in Instruments OR switch to `sampleOffset` audio timestamping. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---

## 4. Ring Buffer & Option A Synchronization Matrix (`RING-01` .. `RING-09`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Queue Condition | Expected Synchronization Invariant | Status |
|:---|:---|:---|:---|:---|
| `RING-01` | Audio Full / Desc Free | `audioFree < numSamples`, `descFree >= 1`. | Option A drops whole callback; `0` frames & `0` descriptors written; `discontinuityPending_` remains latched across consecutive drops. | `[NOT TESTED]` |
| `RING-02` | Audio Free / Desc Full | `audioFree >= numSamples`, `descFree == 0`. | Option A drops whole callback; `0` frames & `0` descriptors written. | `[NOT TESTED]` |
| `RING-03` | Small Buffer @ 192 kHz | $F_s=192\text{ kHz}, N=16$ (`12,000 cb/s`). | `32,768`-slot descriptor queue sustains **`2.731 s`**, matching audio ring (`524,288 / 192,000`). | `[NOT TESTED]` |
| `RING-04` | Double-Precision Mid-Callback Fill | Audio ring has `600` frames free; `tapAudioDouble(..., 1024)` called. | Option A `pushBlockDouble` rejects whole `1024`-frame block (`0` partial chunks, fixes 0.3.3 `512`-chunk bug). | `[NOT TESTED]` |
| `RING-05` | Size Jitter & `>2048` Sub-Chunk Drain | Random callbacks `{1, 16, 64, 128, 512, 1024, 4096, 4097, 8192}`. | Audio frame sum == sum of `BlockDescriptor::numSamples`; `>2048` blocks drain in `<=2048` chunks with `discontinuityBefore` on chunk `0` only. | `[NOT TESTED]` |
| `RING-06` | Rate-Scaled Large Buffer Boundary | `N in {131072, 262144, 524288}` & `N > audioRing_.capacity()`. | Admitted iff `N <= audioRing_.capacity()` at prepared rate and space available; `N > capacity()` always cleanly dropped. | `[NOT TESTED]` |
| `RING-07` | Index Wraparound | $> 10^8$ frames pushed & popped. | Power-of-2 bitmask wraps without overflow. | `[NOT TESTED]` |
| `RING-08` | Runtime Re-Prepare Race | `prepare()` invoked while audio running. | `disableAudioGateAndWaitForProducers()` drains producers before clearing queues. | `[NOT TESTED]` |
| `RING-09` | Consumer Audio/Desc Mismatch Guard | Forced corruption (`audioAvail < desc.numSamples`). | Increments `descriptorAudioMismatchCount_`, clears queues, and forces Strategy A reset. | `[NOT TESTED]` |

---

## 5. True Peak (`TP-01` .. `TP-04`) `[UNRESOLVED — IMPLEMENTATION BLOCKED]` & S3 Aliasing (`S3-01` .. `S3-06`)

| Test ID | Scope / Configuration | Expected Quantitative Result | Status |
|:---|:---|:---|:---|
| `TP-01` | 45-deg unit sine $x(t)=\sin(2\pi \frac{F_s}{4}t + \frac{\pi}{4})$ | True Peak **`0.0000 dBTP`**, Sample Peak **`-3.0103 dBFS`**, overshoot **`+3.0103 dB`**. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `TP-02` | Sample-normalized `{+1,+1,-1,-1}` ($A=\sqrt{2}$) | True Peak **`+3.0103 dBTP`**, Sample Peak **`0.0000 dBFS`**. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `TP-03` | 0-deg $F_s/4$ sine `{0,+1,0,-1}` | True Peak **`0.0000 dBTP`**, Sample Peak **`0.0000 dBFS`**, overshoot `0.0000 dB`. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `TP-04` | ITU-R BS.1770-4 Annex 2 Table 4 Checksum | Exact `48` double-precision FIR literals absent from repo. | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `S3-01` | `44,100 Hz`, $D=16$, $F_{s,\text{lf}}=2756.25\text{ Hz}$ | $k=1$ `[2578.42, 2934.08] Hz`: `150.25–159.47 dB`; `min(1-|p|) LPF = 0.008302`, `BPF = 0.002970`. | `[OFFLINE CALCULATION EXECUTED]` / C++ `[NOT TESTED]` |
| `S3-02` | `48,000 Hz`, $D=16$, $F_{s,\text{lf}}=3000.00\text{ Hz}$ | $k=1$ `[2822.17, 3177.83] Hz`: `156.54–165.00 dB`; `min(1-|p|) LPF = 0.007630`, `BPF = 0.002729`. | `[OFFLINE CALCULATION EXECUTED]` / C++ `[NOT TESTED]` |
| `S3-03` | `88,200 Hz`, $D=32$, $F_{s,\text{lf}}=2756.25\text{ Hz}$ | $k=1$ `[2578.42, 2934.08] Hz`: `149.67–158.71 dB`; `min(1-|p|) LPF = 0.004160`, `BPF = 0.002970`. | `[OFFLINE CALCULATION EXECUTED]` / C++ `[NOT TESTED]` |
| `S3-04` | `96,000 Hz`, $D=32$, $F_{s,\text{lf}}=3000.00\text{ Hz}$ | $k=1$ `[2822.17, 3177.83] Hz`: `155.95–164.25 dB`; `min(1-|p|) LPF = 0.003823`, `BPF = 0.002729`. | `[OFFLINE CALCULATION EXECUTED]` / C++ `[NOT TESTED]` |
| `S3-05` | `176,400 Hz`, $D=64$, $F_{s,\text{lf}}=2756.25\text{ Hz}$ | $k=1$ `[2578.42, 2934.08] Hz`: `149.53–158.52 dB`; `min(1-|p|) LPF = 0.002082`, `BPF = 0.002970`. | `[OFFLINE CALCULATION EXECUTED]` / C++ `[NOT TESTED]` |
| `S3-06` | `192,000 Hz`, $D=64$, $F_{s,\text{lf}}=3000.00\text{ Hz}$ | $k=1$ `[2822.17, 3177.83] Hz`: `155.80–164.06 dB`; `min(1-|p|) LPF = 0.001913`, `BPF = 0.002729`. | `[OFFLINE CALCULATION EXECUTED]` / C++ `[NOT TESTED]` |

> **Mandatory S3 Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

---

## 6. Integrated LUFS (`LUFS-01` .. `LUFS-10`) & LRA (`LRA-01` .. `LRA-16`) Ledgers `[OFFLINE CALCULATION EXECUTED]`

### 6.1 Ten Integrated LUFS Scenarios

| ID | Profile | $J_{\text{rel}}$ | $\Gamma_{\text{rel}}$ (LUFS) | $I_0$ (LUFS) | `512@48k` | `1024@48k` | `1024@44.1k` | `4096@48k` | Sweep Max `|δ|<=N` |
|:---|:---|---:|---:|---:|---:|---:|---:|---:|---:|
| `LUFS-01` | 10s@-23 + 20s@-40 | 100 | -37.6220 | **-23.0643** | **0.0377 LU** | 0.0331 LU | 0.0323 LU | 0.0370 LU | 0.0403 LU (`44.1k`) |
| `LUFS-02` | 10s@-23 + 20s@-36 | 297 | -37.3753 | **-27.3753** | 0.0041 LU | 0.0081 LU | 0.0088 LU | 0.0326 LU | 0.0355 LU (`44.1k`) |
| `LUFS-03` | 10s@-40 + 20s@-23 | 200 | -34.7072 | **-23.0320** | 0.0023 LU | 0.0167 LU | 0.0162 LU | 0.0030 LU | 0.0173 LU |
| `LUFS-04` | 2s@-40 + 3s@-23 | 30 | -35.1166 | **-23.2182** | 0.0159 LU | **0.1077 LU** | **0.1049 LU** | 0.0140 LU | 0.1263 LU (`44.1k`) |
| `LUFS-05` | 1s@-23 + 1s@-40 | 10 | -35.9245 | **-23.6905** | 0.0536 LU | **0.2989 LU** | **0.2897 LU** | **0.4481 LU** | 0.4699 LU (`44.1k`) |
| `LUFS-06` | 5.0s@-23 + 5.0s@-40 | 50 | -35.9245 | **-23.1296** | 0.0094 LU | 0.0656 LU | 0.0639 LU | 0.0755 LU | 0.0770 LU (`44.1k`) |
| `LUFS-07` | 5.05s@-23 + 4.95s@-40 | 51 | -35.8817 | **-23.1702** | 0.0093 LU | 0.0186 LU | 0.0202 LU | 0.0095 LU | 0.0516 LU (`44.1k`) |
| `LUFS-08` | 5.025s@-23 + 4.975s@-40 | 51 | -35.9030 | **-23.1920** | 0.0093 LU | 0.0648 LU | 0.0635 LU | 0.0716 LU | 0.0732 LU (`44.1k`) |
| `LUFS-09` | 5s@-40 + 0.1s@-10 + 4.9s@-40 | 4 | -39.4696 | **-16.0076** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** | **0.9648 LU** (`3<=d<=4797`) |
| `LUFS-10` | 5s@-23 + 0.1s@-60 + 4.9s@-23 | 97 | -33.0450 | **-23.0450** | 0.0000 LU | 0.0000 LU | 0.0000 LU | 0.0000 LU | 0.0000 LU |

### 6.2 Sixteen Deterministic LRA Scenarios (3-Stage Window Counts & Proposed Engineering Histogram vs. Hybrid)

| ID | Dur | $N_{\text{total}}$ | $N_{\text{abs}}$ | $N_{\text{rel}}$ | $P_{10}$ | $P_{95}$ | Ref (`NR`) | Proposed `HistGam` ($N_h$/LRA/$|\Delta|$) | Hybrid ($N_h$/$|\Delta|$) | Status |
|:---|---:|---:|---:|---:|---:|---:|---:|:---|:---|:---|
| `LRA-01` | 20.0s | 171 | 171 | 171 | -20.0000 | -20.0000 | **0.0000** | 171 / **0.0000** / 0.0000 | 171 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-02` | 40.0s | 371 | 371 | 371 | -30.0000 | -15.0000 | **15.0000** | 371 / **15.0000** / 0.0000 | 371 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-03` | 60.0s | 571 | 571 | 563 | -36.0468 | -12.1069 | **23.9399** | 563 / **23.9000** / **0.0399** | **562 / 0.0899** | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-04` | 90.0s | 871 | 871 | 871 | -30.0000 | -12.0000 | **18.0000** | 871 / **18.0000** / 0.0000 | 871 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-05` | 45.0s | 421 | 421 | 421 | -21.0076 | -18.1471 | **2.8604** | 421 / **2.9000** / 0.0396 | 421 / 0.0396 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-06` | 180.0s | 1771 | 1771 | 1771 | -12.3896 | -11.2741 | **1.1155** | 1771 / **1.1000** / 0.0155 | 1771 / 0.0155 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-07` | 300.0s | **2971** | **2971** | **2000** | -22.0000 | -10.0000 | **12.0000** | 2000 / **12.0000** / 0.0000 | 2000 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-08` | 120.0s | **1171** | **1171** | **800** | -28.0000 | -14.0000 | **14.0000** | 800 / **14.0000** / 0.0000 | 800 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-09` | 60.0s | 571 | 571 | 571 | -12.9828 | -12.9828 | **0.0000** | 571 / **0.0000** / 0.0000 | 571 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-10` | 75.0s | 721 | 721 | 721 | -23.2994 | -17.9159 | **5.3835** | 721 / **5.3500** / 0.0335 | 721 / 0.0335 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-11` | 90.0s | 871 | 871 | 871 | -53.7920 | -35.7053 | **18.0867** | 871 / **18.0500** / 0.0367 | 871 / 0.0367 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-12` | 5.0s | 21 | 21 | 21 | -21.0786 | -18.3031 | **2.7755** | 21 / **2.7500** / 0.0255 | 21 / 0.0255 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-13` | 3.5s | 6 | 6 | 6 | -21.1758 | -20.2935 | **0.8824** | 6 / **0.9000** / 0.0176 | 6 / 0.0176 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-14` | 30.0s | **271** | **129** | **127** | -36.9005 | -22.3678 | **14.5327** | 127 / **14.5500** / 0.0173 | 127 / 0.0173 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-15` | 50.0s | 471 | 471 | 471 | -28.0000 | -12.0000 | **16.0000** | 471 / **16.0000** / 0.0000 | 471 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-16` | 100.0s | 971 | 971 | 971 | -30.4698 | -16.8436 | **13.6262** | 971 / **13.6500** / 0.0238 | 971 / 0.0238 | `[OFFLINE CALCULATION EXECUTED]` |

**Offline Summary (`[OFFLINE CALCULATION EXECUTED]`):** Proposed self-consistent `HistGam`: `MaxError = 0.0399 LU`, `RMSE = 0.0219 LU`; Hybrid straddling (`LRA-03`): `MaxError = 0.0899 LU`, `RMSE = 0.0298 LU`. Official EBU WAV bitstreams (`seq-3341-*.wav`, `seq-3342-*.wav`) and C++ integration tests remain **`[NOT TESTED]`**.

---

## 7. Shell Automation (`SH-01` .. `SH-08`) & Logic Pro 11 Callback Telemetry Plan

- **Shell Matrix (`[NOT EXECUTED]`):** `SH-01` (`build_step0_3.sh` exit `13`), `SH-02` (`tee` `ENOSPC` exit `4`), `SH-03` (stage `7` + `tee` `4` -> `7`), `SH-04` (unwritable log -> `1`), `SH-05` (`lipo` arch mismatch -> `1`), `SH-06` (install fail + rollback -> `1`), `SH-07` (`rollback_failed=1` logged + exit `1`), `SH-08` (`auval` absent -> `2`).
- **Logic Pro 11 Callback Telemetry Plan (`[NOT TESTED]` / `[PROPOSED — NOT IMPLEMENTED]`):** Zero Phase 0.4.1 Logic Pro 11 callback traces have been executed. Future diagnostic instrumentation records `minBlockSamples`, `maxBlockSamples`, power-of-2 bucket histograms (`[1..15], [16..31], ..., [2049..4096], [>4096]`), and `zeroLengthCount` via lock-free atomics across live playback, freeze, offline bounce, and cycle wraps.

---

## 8. Frozen 50-Parameter Cross-Document Consistency Matrix (REV 3.9)

| # | Parameter | Authoritative Reconciled Value (REV 3.9) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (referenced, not locally verified); `64/64` ZIP SHA-256 matched | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Provenance Separation | `.git` absent (`exit 128`); `64/64 files match the reference ZIP; commit identity is referenced but not locally verified in this workspace.` | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Host Shell Environment | Container `GNU bash 5.2.15(1)-release (x86_64-pc-linux-gnu)`; Apple Bash `3.2.57` absent | Shell | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Dynamic Mono ↔ Stereo Rule | Zero-fill ch1 in `SpscAudioRingBuffer`; zero ch1 IIR/FIR/STFT delay on `1->2`; disable stereo metrics on `1` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 7 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 8 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`32..1024` is user I/O menu setting only) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 9 | Mathematical Callback Endpoints | `1024@44.1k = 23.2200 ms`; `4096@44.1k = 92.8798 ms` (theoretical test endpoints, not observed traces) | ms | `[MATHEMATICALLY DERIVED]` |
| 10 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 empirical runtime traces collected (`min/max/histogram` specified only) | Status | `[NOT TESTED]` |
| 11 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 13 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 14 | Large Buffer Admission Ceiling | `N <= audioRing_.capacity()` (`131,072` / `262,144` / `524,288` rate-scaled); `N > capacity()` dropped atomically | Frames | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16` @ 192k) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | `BlockDescriptor` Struct Size & Layout | `40` (`sampleOffset+numSamples+channelCount+flags+dawTimeSec+bpm+steadyTimestampNs`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | `steadyTimestampNs` RT Safety | `std::chrono::steady_clock::now()` (`MixingDoctorPluginUtils.hpp:16-28`); NOT C++ guaranteed lock-free; Darwin audit needed | Status | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 18 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock/edge latch only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` consumed only on admitted `N>0`) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | C++20 SPSC Ordering & Mismatch Guard | `audioWritePos_(release)` sequenced-before `descWritePos_(release)` synchronizes-with `descWritePos_(acquire)`; reset on mismatch | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 21 | Discontinuity Strategy (`Strategy A`) | Clear 9 components (K-wt, S3 `31` biquads+phase, STFT `fillPos=0`, TP delay, M/S, partial `100 ms`, EMA); keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 22 | Live Transport Freshness Timeout | `150` (UI playhead TTL, orthogonal to historical eligibility) | ms | `[PROPOSED — NOT IMPLEMENTED]` |
| 23 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 24 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 25 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 26 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 27 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 28 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 29 | LRA Normative Core (EBU Tech 3342 v3.0) | `3.0 s` (`30` sub-blocks) / `<= 0.1 s` hop / `-70.0 LUFS` abs gate / `S_ungated - 20.0 LU` rel gate / `P95 - P10` | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 30 | LRA Engineering Choices (Non-Normative) | `ceil(p*N)-1`; `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, self-consistent `Gamma_LRA,hist` | Index / Bins | `[PROPOSED — NOT IMPLEMENTED]` |
| 31 | LRA 3-Stage Counts (`LRA-07/08/14`) | `LRA-07`: `N_total=2971, N_abs=2971, N_rel=2000`; `LRA-08`: `1171/1171/800`; `LRA-14`: `271/129/127` | Counts | `[OFFLINE CALCULATION EXECUTED]` |
| 32 | LRA 16-Scenario Reconciled Bounds | `HistGam`: `MaxError=0.0399 LU`, `RMSE=0.0219 LU`; Hybrid straddling (`LRA-03`): `0.0899 LU`, `RMSE=0.0298 LU` | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 33 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 `48` double literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 34 | True Peak Complexity (`Interp A` vs `B`) | Interp A (48-tap 4-phase): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); legacy Interp B overcount `73.728 M` | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 35 | S3 Frequency Span & BPF Bank (`OD-3`) | `9` bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 36 | S3 Decimation & 8th-Order LPF | `D in {16,32,64}`; `Fs_lf in {2756.25, 3000.0} Hz`; 8th-ord Butter `300 Hz`, droop `0.000160 dB` @ `158.49 Hz` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 37 | S3 `k=1` Aliasing & Dual Pole Margins | `k=1` atten `>=149.53 dB` (`176.4k`) / `>=155.80 dB` (`192k`); `min(1-|p|) LPF = 0.001913 @ 192k`, `BPF = 0.002729 @ 3k` | dB / Margin | `[MATHEMATICALLY DERIVED]` |
| 38 | S3 LF CPU Reduction Ratio | `6.1060x -> 6.11x` @ 192k (`51.840 M` vs `7.680 M LPF + 0.810 M BPF = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 39 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 40 | Baseline `BasicAnalyzer` Exact Op Count | `0.3.3`: `2.112 M bfly/s * 16 FLOP (w*=wLen)` + Hann + `213` bands = `34.416 MFLOP/s` (`35.184 M` w/ `pushSamples` @ 192k) | MFLOP/s | `[OFFLINE CALCULATION EXECUTED]` |
| 41 | Proposed STFT Dual-Ch LUT (`50%` Hann) | `51.840 MFLOP/s` (`25.920 M MAC-eq/s`) @ 192k generic `10 FLOP/bfly`; `47.232 MFLOP/s` trivial-twiddle lower bound | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 42 | Proposed STFT Packed `L+iR` (`50%`/`75%`) | `50%`: `27.648 MFLOP/s` (`13.824 M MAC-eq/s`) generic / `25.344 M` lower bound; `75%`: `55.297 MFLOP/s` @ 192k | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 43 | Post-FFT Spectral Bands & Descriptors | `8 legacy + 21 mid/high 1/3-oct + Transient Flux + Centroid/Rolloff/Flatness/Slope = 0.858 M MAC-eq/s` (`1.716 MFLOP/s` @ 192k) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 44 | Stereo Cross-Term & Sanitization | `sum(L*R) = 0.192 M MAC-eq/s` (`0.384 MFLOP/s` @ 192k); `!std::isfinite` = `384,000` checks/s | MAC-eq / Checks | `[MATHEMATICALLY DERIVED]` |
| 45 | Total Reconciled Worker DSP (@ 192k, no TP) | `Dual-Ch LUT: 40.461 M MAC-eq/s (80.922 MFLOP/s)` [REV 3.8 `39.411 M` + Post-STFT `0.858 M` + Stereo `0.192 M`]; Packed `28.365 M` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 46 | Total Reconciled Worker DSP (@ 192k, +TP A) | `Dual-Ch LUT + TP Interp A: 58.893 M MAC-eq/s (117.786 MFLOP/s)`; Packed + TP: `46.797 M MAC-eq/s` | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 47 | Memory Budget Cat A / B / C (@ 192k) | Cat A: `4,259,848 B` `[EXISTING — SOURCE VERIFIED]`; Cat B: `1,555,480 B` (Proposed); Cat C: `8,192 B` (Provisional estimate) | Bytes | `[MATHEMATICALLY DERIVED]` |
| 48 | Total RAM & 65-Inst Scaling (48k vs 192k) | `@ 192k: 5,823,520 B (5.554 MiB), 65x=378,528,800 B (360.99 MiB, 2.203%/16 GiB); @ 48k: 2,505,760 B (2.390 MiB), 65x=155.33 MiB` | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 49 | Build & Install Script Audit Status | `4` scripts SHA-256 verified (`bash -n` rc 0 GNU 5.2.15); `install:172,263` logged; Apple Bash 3.2 & `SH-01..08` unrun | Shell | `[NOT EXECUTED]` |
| 50 | Hardware/Compliance Blockers & Verdict | Table 4, EBU WAV, HF K-wt, `steadyNowNs` Darwin RT, Logic 11, arm64 CPU blocked/unexecuted; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF TEST PLAN REV 3.9**
