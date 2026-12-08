# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN & VERIFICATION SPECIFICATION (REV 3.8)

- **Document ID:** `MD-PHASE-0.4.1-TEST-REV3_8`
- **Revision / Date:** `REV 3.8` / `2026-12-08`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 baseline files SHA-256 matched against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO EXECUTABLE TESTS CREATED OR MODIFIED IN `tests/`**

---

## 0. Epistemic Classification Ledger

Tags used exclusively across this document: `[EXISTING — SOURCE VERIFIED]`, `[PROPOSED — NOT IMPLEMENTED]`, `[MATHEMATICALLY DERIVED]`, `[OFFLINE CALCULATION EXECUTED]`, `[NOT EXECUTED]`, `[NOT TESTED]`, `[UNRESOLVED — IMPLEMENTATION BLOCKED]`.

---

## 1. Historical Eligibility & Discontinuity Matrix (`DISC-01` .. `DISC-11`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Input Sequence & State | Expected Behavior & Verification Invariant | Status |
|:---|:---|:---|:---|:---|
| `DISC-01` | Continuous Valid Playback | Audio + desc rings fed; `isPlaying=true, isBypassed=false, discontinuityBefore=false`. | Normal accumulation into $I$ and LRA; M/S windows advance smoothly. | `[NOT TESTED]` |
| `DISC-02` | Audio Ring Overflow | Worker stalls $> 3.0\text{ s}$; audio ring fills (`131,072` @ 48k). | Option A drops whole callback (`0` audio + `0` desc), increments `droppedSamples_` & `droppedAudioCallbacks_`, sets `discontinuityPending_=true`. | `[NOT TESTED]` |
| `DISC-03` | Descriptor Ring Overflow | Worker stalls with `1`-sample callbacks (`32,768` desc filled in `0.171 s` @ 192k). | Option A drops both audio & descriptor atomically; zero orphan audio frames. | `[NOT TESTED]` |
| `DISC-04` | First Valid Block After Overflow | Next non-zero block arrives (`isPlaying=true, isBypassed=false`). | `discontinuityPending_.exchange(false)` inside admit branch sets `discontinuityBefore=true`; Strategy A clears transient/IIR/FIR/STFT/partial `100 ms`; current valid block accumulates into preserved $I$ & LRA. | `[NOT TESTED]` |
| `DISC-05` | Worker Scheduling Backlog ($500\text{ ms}$) | Worker paused $500\text{ ms}$; historical descriptors queued. | Worker drains queued blocks (looping `>2048`-sample callbacks in sub-chunks with `discontinuityBefore` on chunk `0` only) with historical flags intact; output matches unlagged run. | `[NOT TESTED]` |
| `DISC-06` | Worker Thread Stop/Restart | `release()` / `prepare()` lifecycle cycle during session. | `disableAudioGateAndWaitForProducers()` drains producers; queues, `discontinuityPending_`, and filter states reset cleanly under `dspMutex_`. | `[NOT TESTED]` |
| `DISC-07` | Stop Transport Transition | `isPlaying=false, isBypassed=false`. | Accumulation into $I$ and LRA freezes immediately; cumulative sums preserved untouched. | `[NOT TESTED]` |
| `DISC-08` | Bypass Plugin Transition (TRACK & MASTER) | `isPlaying=true, isBypassed=true`. | Both TRACK and MASTER freeze $I$ and LRA accumulation; live telemetry reflects bypass boundary safely. | `[NOT TESTED]` |
| `DISC-09` | Non-Finite Sample Injection | `NaN`, `+Inf`, `-Inf` float/double samples. | Clamped to `0.0f` on worker thread before IIR/FIR/STFT; `nonFiniteSampleCount_` incremented; K-weight/S3 states unpoisoned. | `[NOT TESTED]` |
| `DISC-10` | Rapid Zero-Drop Discontinuity | `Play -> Stop -> Play` across callbacks with zero samples lost. | `discontinuityBefore=true` flushes partial 100 ms cell & zeros filter states; long-term $I$/LRA intact. | `[NOT TESTED]` |
| `DISC-11` | Zero-Length Callback (`numSamples=0`) | `processBlock` invoked with `0` samples on Play/Bypass transition. | Updates live playhead/bypass snapshot; latches any transport/bypass edge into `discontinuityPending_`; `0` audio & `0` descriptors pushed (`0` orphans). | `[NOT TESTED]` |

---

## 2. Policy 1 Callback-Boundary & Transition Matrix (`TRANS-01` .. `TRANS-06`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Configuration | Expected Timing & State Invariant | Status |
|:---|:---|:---|:---|:---|
| `TRANS-01` | Boundary Quantization (`128` samples) | $128\text{ samples @ }48\text{ kHz}$ ($\Delta t = 2.6667\text{ ms}$). | Entire callback inherits boundary state; timing uncertainty $\le 2.67\text{ ms}$; loudness sensitivity depends on signal (`LUFS-01`..`10`). | `[NOT TESTED]` |
| `TRANS-02` | Boundary Quantization (`512` samples) | $512\text{ samples @ }48\text{ kHz}$ ($\Delta t = 10.6667\text{ ms}$). | Entire callback inherits boundary state; uncertainty $\le 10.67\text{ ms}$ (`0.0377 LU` max on `LUFS-01`). | `[NOT TESTED]` |
| `TRANS-03` | Logic Pro Live I/O Max (`1024` samples) | $1024\text{ samples @ }44.1\text{ kHz}$ ($\Delta t = 23.2200\text{ ms}$). | Entire callback inherits boundary state; uncertainty $\le 23.2200\text{ ms}$ (offline `4096@44.1k` = `92.8798 ms`). | `[NOT TESTED]` |
| `TRANS-04` | Rapid Transport Toggle | 3 consecutive 256-sample blocks: `Play, Stop, Play`. | Block 1 accumulates; Block 2 freezes; Block 3 executes Strategy A reset and resumes accumulation. | `[NOT TESTED]` |
| `TRANS-05` | Bypass Toggle Parity | 3 consecutive 256-sample blocks: `Active, Bypassed, Active`. | Identical behavior on TRACK and MASTER runtimes (fixes `MasterRuntime.cpp:216,232`). | `[NOT TESTED]` |
| `TRANS-06` | TRACK vs MASTER Semantic Parity | Identical double & float streams routed to TRACK and MASTER. | Bit-identical $I$, LRA, $M$, $S$, and drop accounting across `float` and inline `pushBlockDouble`. | `[NOT TESTED]` |

---

## 3. Timeline & `dawTimeValid` Matrix (`TIME-01` .. `TIME-06`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Timeline Inputs | Expected Invariant | Status |
|:---|:---|:---|:---|:---|
| `TIME-01` | Continuous Valid DAW Time | `isPlaying=true, dawTimeValid=true`, monotonic time. | Normal accumulation; `discontinuityBefore=false`. | `[NOT TESTED]` |
| `TIME-02` | Playback Without Valid DAW Time | `isPlaying=true, dawTimeValid=false`. | **Accumulation proceeds normally**; missing timestamp never blocks loudness integration. | `[NOT TESTED]` |
| `TIME-03` | Loop Wrap Jump | `dawTimeSec` jumps $16.0\text{ s} \to 0.0\text{ s}$ ($\Delta t < 0$). | Strategy A reset fires cleanly; $I$ & LRA sums preserved. | `[NOT TESTED]` |
| `TIME-04` | Forward Seek / Scrub | `dawTimeSec` jumps $+45.0\text{ s}$ ($|\Delta t - \Delta t_{\text{exp}}| > 0.5\text{ s}$). | Strategy A reset fires cleanly; $I$ & LRA sums preserved. | `[NOT TESTED]` |
| `TIME-05` | Single-Block `dawTimeValid` Drop | Valid $\to$ invalid $\to$ valid over 3 callbacks. | No false jump triggered if sample continuity holds. | `[NOT TESTED]` |
| `TIME-06` | Playhead Seqlock Retries | Concurrent writer during `tryReadLatestPlayhead()`. | Reader retries cleanly under `seq_cst` without torn read. | `[NOT TESTED]` |

---

## 4. Ring Buffer & Option A Synchronization Matrix (`RING-01` .. `RING-08`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Queue Condition | Expected Synchronization Invariant | Status |
|:---|:---|:---|:---|:---|
| `RING-01` | Audio Full / Desc Free | `audioFree < numSamples`, `descFree >= 1`. | Option A drops whole callback; `0` frames & `0` descriptors written; `discontinuityPending_` remains latched across multiple drops. | `[NOT TESTED]` |
| `RING-02` | Audio Free / Desc Full | `audioFree >= numSamples`, `descFree == 0`. | Option A drops whole callback; `0` frames & `0` descriptors written. | `[NOT TESTED]` |
| `RING-03` | Small Buffer @ 192 kHz | $F_s=192\text{ kHz}, N=16$ (`12,000 cb/s`). | `32,768`-slot descriptor queue sustains **`2.731 s`**, matching audio ring (`524,288 / 192,000`). | `[NOT TESTED]` |
| `RING-04` | Double-Precision Mid-Callback Fill | Audio ring has `600` frames free; `tapAudioDouble(..., 1024)` called. | Option A `pushBlockDouble` rejects whole `1024`-frame block (`0` partial chunks, fixes 0.3.3 `512`-chunk bug). | `[NOT TESTED]` |
| `RING-05` | Dynamic Size Jitter & `>2048` Chunk Drain | Random callbacks $\{1, 16, 64, 128, 512, 1024, 4096, 8192\}$. | Audio frame sum == sum of `BlockDescriptor::numSamples`; `>2048` blocks loop cleanly carrying `discontinuityBefore` on chunk `0` only. | `[NOT TESTED]` |
| `RING-06` | Index Wraparound | $> 10^8$ frames pushed & popped. | Power-of-2 bitmask wraps without overflow. | `[NOT TESTED]` |
| `RING-07` | Runtime Re-Prepare Race | `prepare()` invoked while audio running. | `disableAudioGateAndWaitForProducers()` drains producers before clearing queues. | `[NOT TESTED]` |
| `RING-08` | Consumer Audio/Desc Mismatch Guard | Forced corruption (`audioAvail < desc.numSamples`). | Increments `descriptorAudioMismatchCount_`, clears queues, and forces Strategy A reset. | `[NOT TESTED]` |

---

## 5. True Peak Test Matrix (`TP-01` .. `TP-04`) `[UNRESOLVED — IMPLEMENTATION BLOCKED]`

| Test ID | Signal / Check | Analytical True Peak | Sample Peak | Overshoot | Status |
|:---|:---|---:|---:|---:|:---|
| `TP-01` | 45-deg unit sine $x(t)=\sin(2\pi \frac{F_s}{4}t + \frac{\pi}{4})$ | **0.0000 dBTP** | **-3.0103 dBFS** | **+3.0103 dB** | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `TP-02` | Sample-normalized $\{+1,+1,-1,-1\}$ ($A=\sqrt{2}$) | **+3.0103 dBTP** | **0.0000 dBFS** | **+3.0103 dB** | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `TP-03` | 0-deg $F_s/4$ sine $\{0,+1,0,-1\}$ | **0.0000 dBTP** | **0.0000 dBFS** | **0.0000 dB** | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| `TP-04` | BS.1770-4 Annex 2 Table 4 Checksum | Exact 48 literals | N/A | N/A | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---

## 6. S3 Six-Rate Aliasing Matrix (`S3-01` .. `S3-06`) `[MATHEMATICALLY DERIVED]`

> **Mandatory Normative Disclaimer (Verbatim):**  
> **« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »**

| Test ID | $F_s$ (Hz) | $D$ | $F_{s,\text{lf}}$ (Hz) | Nyquist (Hz) | Exact `k=1` Folding Band into $[22.39, 177.83]\text{ Hz}$ | Min Attenuation (8th Butter @ $300\text{ Hz}$) | Status |
|:---|---:|---:|---:|---:|:---|---:|:---|
| `S3-01` | 44,100 | 16 | 2756.25 | 1378.125 | `[2578.42, 2934.08] Hz` | **150.25 dB** (`159.47 dB` upper edge) | `[MATHEMATICALLY DERIVED]` |
| `S3-02` | 48,000 | 16 | 3000.00 | 1500.000 | `[2822.17, 3177.83] Hz` | **156.54 dB** (`165.00 dB` upper edge) | `[MATHEMATICALLY DERIVED]` |
| `S3-03` | 88,200 | 32 | 2756.25 | 1378.125 | `[2578.42, 2934.08] Hz` | **149.67 dB** (`158.71 dB` upper edge) | `[MATHEMATICALLY DERIVED]` |
| `S3-04` | 96,000 | 32 | 3000.00 | 1500.000 | `[2822.17, 3177.83] Hz` | **155.95 dB** (`164.25 dB` upper edge) | `[MATHEMATICALLY DERIVED]` |
| `S3-05` | 176,400 | 64 | 2756.25 | 1378.125 | `[2578.42, 2934.08] Hz` | **149.53 dB** (`158.52 dB` upper edge) | `[MATHEMATICALLY DERIVED]` |
| `S3-06` | 192,000 | 64 | 3000.00 | 1500.000 | `[2822.17, 3177.83] Hz` | **155.80 dB** (`164.06 dB` upper edge) | `[MATHEMATICALLY DERIVED]` |

*(Passband droop at `158.49 Hz` = `0.000160 dB`; at `177.83 Hz` = `0.001009 dB`; `500 Hz` attenuation = `35.50–35.52 dB`; min pole distance `0.00273` BPF / `0.00191` LPF. C++ filter execution remains `[NOT TESTED]`.)*

---

## 7. Integrated LUFS (`LUFS-01` .. `LUFS-10`) & LRA (`LRA-01` .. `LRA-16`) Ledgers `[OFFLINE CALCULATION EXECUTED]`

### 7.1 Ten Integrated LUFS Scenarios (Explicit `(Fs, N_block)` + Full Interior Sweep `|δ| <= N`)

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

### 7.2 Sixteen Deterministic LRA Scenarios ($F_s = 48\text{ kHz}$, EBU Tech 3342 v3.0 — Normative `HistGam` vs. Hybrid Straddling & Percentile Sensitivity)

| ID | Duration | $N_{\text{ref}}$ | $P_{10}$ (LUFS) | $P_{95}$ (LUFS) | Ref LRA (`NR`) | Floor / Lin Ref | `HistGam` ($N_h$ / LRA / $|\Delta|$) | Hybrid ($N_h$ / $|\Delta|$) | Status |
|:---|---:|---:|---:|---:|---:|---:|:---|:---|:---|
| `LRA-01` | 20.0s | 171 | -20.0000 | -20.0000 | **0.0000** | 0.0000 / 0.0000 | 171 / **0.0000** / 0.0000 | 171 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-02` | 40.0s | 371 | -30.0000 | -15.0000 | **15.0000** | 15.0000 / 15.0000 | 371 / **15.0000** / 0.0000 | 371 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-03` | 60.0s | 563 | -36.0468 | -12.1069 | **23.9399** | 23.8898 / 23.9249 | 563 / **23.9000** / **0.0399** | **562 / 0.0899** | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-04` | 90.0s | 871 | -30.0000 | -12.0000 | **18.0000** | 18.0000 / 18.0000 | 871 / **18.0000** / 0.0000 | 871 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-05` | 45.0s | 421 | -21.0076 | -18.1471 | **2.8604** | 2.8604 / 2.8604 | 421 / **2.9000** / 0.0396 | 421 / 0.0396 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-06` | 180.0s | 1771 | -12.3896 | -11.2741 | **1.1155** | 1.1155 / 1.1155 | 1771 / **1.1000** / 0.0155 | 1771 / 0.0155 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-07` | 300.0s | 2000 | -22.0000 | -10.0000 | **12.0000** | 12.0000 / 12.0000 | 2000 / **12.0000** / 0.0000 | 2000 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-08` | 120.0s | 800 | -28.0000 | -14.0000 | **14.0000** | 14.0000 / 14.0000 | 800 / **14.0000** / 0.0000 | 800 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-09` | 60.0s | 571 | -12.9828 | -12.9828 | **0.0000** | 0.0000 / 0.0000 | 571 / **0.0000** / 0.0000 | 571 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-10` | 75.0s | 721 | -23.2994 | -17.9159 | **5.3835** | 5.3835 / 5.3835 | 721 / **5.3500** / 0.0335 | 721 / 0.0335 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-11` | 90.0s | 871 | -53.7920 | -35.7053 | **18.0867** | 18.0867 / 18.0867 | 871 / **18.0500** / 0.0367 | 871 / 0.0367 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-12` | 5.0s | 21 | -21.0786 | -18.3031 | **2.7755** | 2.7755 / 2.7755 | 21 / **2.7500** / 0.0255 | 21 / 0.0255 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-13` | 3.5s | 6 | -21.1758 | -20.2935 | **0.8824** | 0.7059 / 0.7500 | 6 / **0.9000** / 0.0176 | 6 / 0.0176 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-14` | 30.0s | 127 | -36.9005 | -22.3678 | **14.5327** | 14.4452 / 14.2887 | 127 / **14.5500** / 0.0173 | 127 / 0.0173 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-15` | 50.0s | 471 | -28.0000 | -12.0000 | **16.0000** | 16.0000 / 16.0000 | 471 / **16.0000** / 0.0000 | 471 / 0.0000 | `[OFFLINE CALCULATION EXECUTED]` |
| `LRA-16` | 100.0s | 971 | -30.4698 | -16.8436 | **13.6262** | 13.6222 / 13.6242 | 971 / **13.6500** / 0.0238 | 971 / 0.0238 | `[OFFLINE CALCULATION EXECUTED]` |

**Metrics (`[OFFLINE CALCULATION EXECUTED]`):** Normative `HistGam`: `MaxError = 0.0399 LU`, `RMSError = 0.0219 LU`; Hybrid straddling (`LRA-03` bin 622): `MaxError = 0.0899 LU`, `RMSError = 0.0298 LU` (both $\le 0.10\text{ LU}$). Official EBU WAV vectors (`seq-3341-*.wav`, `seq-3342-*.wav`) remain `[NOT TESTED]`.

---

## 8. Shell Script Automation Matrix (`SH-01` .. `SH-08`) & Logic Pro 11 Telemetry Plan

- **Shell Matrix (`[NOT EXECUTED]`):** `SH-01` (`build_step0_3.sh` exit `13`), `SH-02` (`tee` `ENOSPC` exit `4`), `SH-03` (stage `7` + `tee` `4` -> `7`), `SH-04` (unwritable log -> `1`), `SH-05` (`lipo` arch mismatch -> `1`), `SH-06` (install fail + rollback -> `1`), `SH-07` (`rollback_failed=1` logged + exit `1`), `SH-08` (`auval` absent -> `2`).
- **Logic Pro 11 Callback Telemetry Plan (`[NOT TESTED]` / `[PROPOSED — NOT IMPLEMENTED]`):** Future empirical harness records `minBlockSamples`, `maxBlockSamples`, logarithmic size histogram buckets (`[1..15], [16..31], [32..63], [64..127], [128..255], [256..511], [512..1023], [1024..2047], [2048..4095], [4096], [>4096]`), and `zeroLengthCount` via lock-free atomics across live playback, freeze, offline bounce, and cycle wraps.

---

## 9. Frozen 39-Parameter Cross-Document Consistency Matrix

| # | Parameter | Authoritative Reconciled Value (REV 3.8) | Units | Epistemic Tag |
|:---|:---|:---|:---|:---|
| 1 | Baseline Upstream Commit Ref | `c0a9423a8ff6865d288861754572b57a58e9fdea` (64/64 ZIP SHA-256) | SHA / Hash | `[EXISTING — SOURCE VERIFIED]` |
| 2 | Local `.git` & Host Shell Env | `.git` absent (`exit 128`); container GNU bash `5.2.15` (no Apple Bash `3.2.57`) | Env | `[EXISTING — SOURCE VERIFIED]` |
| 3 | Supported Sample Rates | `44100, 48000, 88200, 96000, 176400, 192000` | Hz | `[EXISTING — SOURCE VERIFIED]` |
| 4 | Supported Channel Modes | Mono (`1`), Stereo (`2`), dynamic Mono ↔ Stereo | Channels | `[EXISTING — SOURCE VERIFIED]` |
| 5 | Audio Thread Algorithmic Latency | `0` (`setLatencySamples(0)`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 6 | Host Callback Size Guarantee | `NO UNIVERSAL CALLBACK MAXIMUM OR MINIMUM ESTABLISHED` (`1..4096+`) | Samples | `[EXISTING — SOURCE VERIFIED]` |
| 7 | Callback Duration Extremes (78-Cell) | Logic live max `23.2200 ms` (`1024@44.1k`); offline `92.8798 ms` (`4096@44.1k`) | ms | `[MATHEMATICALLY DERIVED]` |
| 8 | Logic Pro 11 Callback Traces | Zero Phase 0.4.1 runtime traces (`min/max/histogram` specified only) | Status | `[NOT TESTED]` |
| 9 | Audio Ring Capacity (44.1 / 48 kHz) | `131,072` (`2^17`; `2.972 s` @ 44.1k; `2.731 s` @ 48k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 10 | Audio Ring Capacity (88.2 / 96 kHz) | `262,144` (`2^18`; `2.972 s` @ 88.2k; `2.731 s` @ 96k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 11 | Audio Ring Capacity (176.4 / 192 kHz) | `524,288` (`2^19`; `2.972 s` @ 176.4k; `2.731 s` @ 192k) | Frames | `[EXISTING — SOURCE VERIFIED]` |
| 12 | Descriptor Ring Capacity (`descRing_`) | `32,768` (`2^15`; `1,310,720 B` = `1.250 MiB`; `T_desc >= 2.731 s` for `N >= 16`) | Entries | `[PROPOSED — NOT IMPLEMENTED]` |
| 13 | `BlockDescriptor` Struct Size | `40` (`u64+u32+u16+u16+f64+f64+u64`) | Bytes | `[PROPOSED — NOT IMPLEMENTED]` |
| 14 | Callback Admission Policy | Option A (Atomic whole-callback admission + inline `pushBlockDouble`; `N=0` seqlock only) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 15 | Overflow & Drop Accounting | Drop-both atomically (`droppedSamples`, `droppedAudioCallbacks`, `discontinuityPending` on next admit) | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 16 | SPSC Ring Ordering & Mismatch Guard | Producer `release` audio before `desc`; consumer `acquire` `desc` first; defensive reset on mismatch | Protocol | `[PROPOSED — NOT IMPLEMENTED]` |
| 17 | Discontinuity Strategy (`Strategy A`) | Clear K-wt, S3 (`31` biquads + phase), STFT (`fillPos=0`), TP delay, M/S, partial `100 ms`, EMA; keep $I$/LRA | Strategy | `[PROPOSED — NOT IMPLEMENTED]` |
| 18 | Live Transport Freshness Timeout | `150` (UI playhead TTL, orthogonal to historical eligibility) | ms | `[PROPOSED — NOT IMPLEMENTED]` |
| 19 | TRACK / MASTER Semantic Parity | Unified `BlockDescriptor` gating (`isPlaying && !isBypassed && !corrupt`); fixes `MasterRuntime:216,232,376` | Policy | `[PROPOSED — NOT IMPLEMENTED]` |
| 20 | Protocol V1 Compatibility | `Protocol.hpp` structs (`16/120/104/112/48/32 B`) preserved untouched; V2 deferred | Protocol | `[EXISTING — SOURCE VERIFIED]` |
| 21 | Integrated LUFS Window & Hop | `400 ms` (`0.4 Fs`) / `100 ms` (`0.1 Fs`), left-aligned `[j*Lh, j*Lh+Lw)`, partial `<400ms` dropped, `|J_abs|=0 -> -inf` | Time | `[MATHEMATICALLY DERIVED]` |
| 22 | LUFS Absolute & Relative Gates | `-70.0 LUFS` / `L_ungated - 10.0 LU` (`G_L = G_R = 1.0`, Mono `C=1`) | LUFS / LU | `[MATHEMATICALLY DERIVED]` |
| 23 | LUFS-01 Mixed Blocks & Baseline `I` | `-24.2206, -25.9245, -28.7681`; `Gamma_rel=-37.6220`; `|J_rel|=100`; `I=-23.0643` | LUFS | `[MATHEMATICALLY DERIVED]` |
| 24 | LUFS Boundary Shift Results (`LUFS-01..10`) | `LUFS-04`: `0.1077` (48k)/`0.1049` (44.1k); `LUFS-05`: `0.2989` (48k)/`0.2897` (44.1k); `LUFS-09`: `0.9648` (`3<=d<=4797`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 25 | LRA Window, Hop & Relative Gate | `3.0 s` (`30` sub-blocks) / `100 ms` / `S_ungated - 20.0 LU` (EBU Tech 3342 v3.0) | Time / LU | `[MATHEMATICALLY DERIVED]` |
| 26 | LRA Percentile & Histogram Norm | `ceil(p*N)-1`; `1,800` bins (`[-70,+20]`, `0.05 LU`, `28,800 B`), pre-gated `>-70`, `Gamma_LRA,hist` bin-consistent | Index / Bins | `[MATHEMATICALLY DERIVED]` |
| 27 | LRA 16-Scenario Reconciled Bounds | `HistGam`: `MaxError=0.0399 LU`, `RMSE=0.0219 LU`; Hybrid straddling (`LRA-03`): `0.0899 LU` (`<=0.10 LU`) | LU | `[OFFLINE CALCULATION EXECUTED]` |
| 28 | True Peak Status & 45-Deg Math (`OD-5`) | `0.0000 dBTP` vs `-3.0103 dBFS` (`+3.0103 dB` overshoot); Table 4 48 literals missing | dBTP / dBFS | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |
| 29 | True Peak Complexity (Interp A vs B) | Interp A (48-tap 4-phase): `18.432 M MAC/s` (`36.864 MFLOP/s` @ 192k); Interp B overcount `73.728 M` | M MAC/s | `[MATHEMATICALLY DERIVED]` |
| 30 | S3 Frequency Span & BPF Bank (`OD-3`) | 9 bands (`m=-16..-8`): exact centers `25.12–158.49 Hz` (nominal `25–160 Hz`); `-3 dB` span `[22.39, 177.83] Hz` | Hz | `[MATHEMATICALLY DERIVED]` |
| 31 | S3 Decimation, LPF & Aliasing Bounds | `D in {16,32,64}`; 8th-ord Butter `300 Hz`; `k=1` `[2578.42,2934.08]`/`[2822.17,3177.83]` atten `>=149.53 dB`; `min(1-|p|)=0.00273` | Filter / dB | `[MATHEMATICALLY DERIVED]` |
| 32 | S3 LF CPU Reduction Ratio | `6.1060x` -> `6.11x` @ 192k (`51.840 M` vs `7.680 M + 0.810 M = 8.490 M MAC/s`) | Ratio | `[MATHEMATICALLY DERIVED]` |
| 33 | S3 Normative Disclaimer (Verbatim) | `« Ce banc IIR est une architecture d'analyse interne. Il ne revendique pas la conformité IEC 61260 Classe 1. »` | Text | `[PROPOSED — NOT IMPLEMENTED]` |
| 34 | STFT Architecture & First Principles | Dual-ch LUT 50%: `51.840 MFLOP/s` (`25.920 M MAC-eq/s`); Packed `L+iR` 50%: `27.648 MFLOP/s`; Baseline `0.3.3`: `35.135 MFLOP/s` | MFLOP/s | `[MATHEMATICALLY DERIVED]` |
| 35 | Total Active Worker DSP (@ 192 kHz) | `39.411 M MAC-eq/s` (`78.822 MFLOP/s`); `+TP Interp A = 57.843 M MAC-eq/s` (`27.315 M MAC-eq/s` packed) | MAC-eq / FLOP | `[MATHEMATICALLY DERIVED]` |
| 36 | Memory Budget Cat A / B / C (@ 192k) | Cat A: `4,259,848 B`; Cat B: `1,555,480 B`; Cat C: `8,192 B` | Bytes | `[MATHEMATICALLY DERIVED]` |
| 37 | Total RAM & 65-Inst Scaling (@ 192k) | `5,823,520 B` (`5.824 MB` / `5.554 MiB`); 65-inst `378,528,800 B` (`360.99 MiB`, `2.204%` / 16 GiB) | Bytes / MiB | `[MATHEMATICALLY DERIVED]` |
| 38 | Build & Install Script Audit Status | 4 scripts SHA-256 verified (`bash -n` rc 0 GNU 5.2.15); `install:172,263` logged; Apple Bash 3.2 & `SH-01..08` unrun | Shell | `[NOT EXECUTED]` |
| 39 | Hardware/Compliance & Final Verdict | Native arm64, Logic Pro 11, EBU WAV `[NOT TESTED]`; Apple Silicon CPU unmeasured; Verdict **B** | Verdict | `[UNRESOLVED — IMPLEMENTATION BLOCKED]` |

---
**END OF TEST PLAN REV 3.8**
