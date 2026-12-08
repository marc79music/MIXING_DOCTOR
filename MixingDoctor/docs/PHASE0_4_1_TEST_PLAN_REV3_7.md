# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN & VERIFICATION SPECIFICATION (REV 3.7)

- **Document ID:** `MD-PHASE-0.4.1-TEST-REV3_7`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Implementation:** Phase 0 Step 0.3.3 FINAL (64/64 non-doc files SHA-256 verified against `public/MixingDoctor-Phase0-Step0.3.3-FINAL.zip`)
- **Authorization Status:** **SPECIFICATION ONLY — NO EXECUTABLE TESTS MODIFIED OR CREATED IN `tests/`**

---

## 0. Epistemic Classification Ledger

- **`[EXISTING — SOURCE VERIFIED]`** *(Cat A)* — Baseline test harnesses verified untouched.
- **`[PROPOSED — NOT IMPLEMENTED]`** *(Cat F)* — Test case designed for Phase 0.4.1 implementation; **not yet added to `tests/`**.
- **`[MATHEMATICALLY DERIVED]`** *(Cat B/C)* — Reference outputs mathematically calculated/simulated via IEEE-754 double-precision inline Python scripts (`LUFS-01..10`, `LRA-01..16`, `S3-01..06`).
- **`[NOT EXECUTED]` / `[NOT TESTED]`** *(Cat C/D/E)* — C++ tests, shell matrix `SH-01..08`, and Logic Pro 11 tests have NOT been executed.
- **`[UNRESOLVED — IMPLEMENTATION BLOCKED]`** *(Cat G)* — Blocked pending ITU-R BS.1770-4 Table 4 literals and official EBU Tech 3341/3342 WAV vectors.

---

## 1. Historical Eligibility & Discontinuity Matrix (`DISC-01` .. `DISC-11`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Input Sequence & State | Expected Behavior & Verification Invariant | Status |
|:---|:---|:---|:---|:---|
| `DISC-01` | Continuous Valid Playback | Audio + desc rings fed; `isPlaying=true, isBypassed=false, discontinuityBefore=false`. | Normal accumulation into $I$ and LRA; M/S windows advance smoothly. | `[NOT TESTED]` |
| `DISC-02` | Audio Ring Overflow | Worker stalls $> 3.0\text{ s}$; audio ring fills (`131,072` @ 48k). | Option A drops whole callback (`0` audio + `0` desc), increments `droppedSamples` & `droppedAudioCallbacks`, sets `discontinuityPending=true`. | `[NOT TESTED]` |
| `DISC-03` | Descriptor Ring Overflow | Worker stalls with `1`-sample callbacks (`32,768` desc filled in `0.171 s` @ 192k). | Option A drops both audio & descriptor atomically; zero orphan audio frames. | `[NOT TESTED]` |
| `DISC-04` | First Valid Block After Overflow | Next block arrives (`isPlaying=true, isBypassed=false`). | Preceding discontinuity runs Strategy A (discard partial 100 ms, reset M/S/IIR/FIR/STFT); current valid block **IS accumulated** into preserved $I$ & LRA. | `[NOT TESTED]` |
| `DISC-05` | Worker Scheduling Backlog ($500\text{ ms}$) | Worker paused $500\text{ ms}$; historical descriptors queued. | Worker drains queued blocks with historical `isPlaying/isBypassed` intact; output matches unlagged run. | `[NOT TESTED]` |
| `DISC-06` | Worker Thread Stop/Restart | `release()` / `prepare()` lifecycle cycle during session. | Audio gate drains in-flight producers (`audioGate_` mask); queues & filter states reset cleanly. | `[NOT TESTED]` |
| `DISC-07` | Stop Transport Transition | `isPlaying=false, isBypassed=false`. | Accumulation into $I$ and LRA freezes immediately; cumulative sums preserved untouched. | `[NOT TESTED]` |
| `DISC-08` | Bypass Plugin Transition (TRACK & MASTER) | `isPlaying=true, isBypassed=true`. | Both TRACK and MASTER freeze $I$ and LRA accumulation; live telemetry reflects bypass boundary safely. | `[NOT TESTED]` |
| `DISC-09` | Non-Finite Sample Injection | `NaN`, `+Inf`, `-Inf` float/double samples. | Clamped to `0.0f`; `nonFiniteSampleCount` incremented; K-weight/S3 states unpoisoned. | `[NOT TESTED]` |
| `DISC-10` | Rapid Zero-Drop Discontinuity | `Play -> Stop -> Play` across callbacks with zero samples lost. | `discontinuityBefore=true` flushes partial 100 ms cell & zeros filter states; long-term $I$/LRA intact. | `[NOT TESTED]` |
| `DISC-11` | Zero-Length Callback (`numSamples=0`) | `processBlock` with 0 samples. | Updates live playhead/bypass snapshot safely; `0` audio frames & `0` descriptors written (`0` orphans). | `[NOT TESTED]` |

---

## 2. Policy 1 Callback-Boundary & Transition Matrix (`TRANS-01` .. `TRANS-06`) `[PROPOSED — NOT IMPLEMENTED]`

| Test ID | Scenario | Configuration | Expected Timing & State Invariant | Status |
|:---|:---|:---|:---|:---|
| `TRANS-01` | Boundary Quantization (128 samples) | $128\text{ samples @ }48\text{ kHz}$ ($\Delta t = 2.6667\text{ ms}$). | Entire callback inherits boundary state; timing uncertainty $\le 2.67\text{ ms}$; sensitivity depends on signal (`LUFS-01`..`10`). | `[NOT TESTED]` |
| `TRANS-02` | Boundary Quantization (512 samples) | $512\text{ samples @ }48\text{ kHz}$ ($\Delta t = 10.6667\text{ ms}$). | Entire callback inherits boundary state; uncertainty $\le 10.67\text{ ms}$ (`0.0377 LU` max on `LUFS-01`). | `[NOT TESTED]` |
| `TRANS-03` | Logic Pro Live I/O Max (1024 samples) | $1024\text{ samples @ }44.1\text{ kHz}$ ($\Delta t = 23.2200\text{ ms}$). | Entire callback inherits boundary state; uncertainty $\le 23.22\text{ ms}$ (offline `4096` = `92.88 ms`). | `[NOT TESTED]` |
| `TRANS-04` | Rapid Transport Toggle | 3 consecutive 256-sample blocks: `Play, Stop, Play`. | Block 1 accumulates; Block 2 freezes; Block 3 executes Strategy A reset and resumes accumulation. | `[NOT TESTED]` |
| `TRANS-05` | Bypass Toggle Parity | 3 consecutive 256-sample blocks: `Active, Bypassed, Active`. | Identical behavior on TRACK and MASTER runtimes (fixes `MasterRuntime.cpp:216,232`). | `[NOT TESTED]` |
| `TRANS-06` | TRACK vs MASTER Semantic Parity | Identical double & float streams routed to TRACK and MASTER. | Bit-identical $I$, LRA, $M$, $S$, and drop accounting across float and inline `pushBlockDouble`. | `[NOT TESTED]` |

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
| `RING-01` | Audio Full / Desc Free | `audioFree < numSamples`, `descFree >= 1`. | Option A drops whole callback; `0` frames & `0` descriptors written. | `[NOT TESTED]` |
| `RING-02` | Audio Free / Desc Full | `audioFree >= numSamples`, `descFree == 0`. | Option A drops whole callback; `0` frames & `0` descriptors written. | `[NOT TESTED]` |
| `RING-03` | Small Buffer @ 192 kHz | $F_s=192\text{ kHz}, N=16$ (`12,000 cb/s`). | `32,768`-slot descriptor queue sustains **`2.731 s`**, matching audio ring. | `[NOT TESTED]` |
| `RING-04` | Double-Precision Mid-Callback Fill | Audio ring has `600` frames free; `tapAudioDouble(..., 1024)` called. | Option A `pushBlockDouble` rejects whole `1024`-frame block (`0` partial chunks, fixes 0.3.3 bug). | `[NOT TESTED]` |
| `RING-05` | Dynamic Size Jitter | Random callbacks $\{1, 16, 64, 128, 512, 1024, 4096\}$. | Audio frame sum == sum of `BlockDescriptor::numSamples`. | `[NOT TESTED]` |
| `RING-06` | Index Wraparound | $> 10^8$ frames pushed & popped. | Power-of-2 bitmask wraps without overflow. | `[NOT TESTED]` |
| `RING-07` | Runtime Re-Prepare Race | `prepare()` invoked while audio running. | `disableAudioGateAndWaitForProducers()` drains producers before clearing queues. | `[NOT TESTED]` |
| `RING-08` | 64-Bit Sequence Wrap | Sequence counter forced near $2^{64}-1$. | Unsigned arithmetic wraps cleanly. | `[NOT TESTED]` |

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

| Test ID | $F_s$ (Hz) | $D$ | $F_{s,\text{lf}}$ (Hz) | Nyquist (Hz) | Folding Band into $[22.39, 177.83]\text{ Hz}$ | Min Attenuation (8th Butter @ $300\text{ Hz}$) | Status |
|:---|---:|---:|---:|---:|:---|---:|:---|
| `S3-01` | 44,100 | 16 | 2756.25 | 1378.12 | $2578.35 \dots 2934.15\text{ Hz}$ | **150.25 dB** (`150.79 dB` @ center) | `[MATHEMATICALLY DERIVED]` |
| `S3-02` | 48,000 | 16 | 3000.00 | 1500.00 | $2822.10 \dots 3177.90\text{ Hz}$ | **156.54 dB** (`157.03 dB` @ center) | `[MATHEMATICALLY DERIVED]` |
| `S3-03` | 88,200 | 32 | 2756.25 | 1378.12 | $2578.35 \dots 2934.15\text{ Hz}$ | **149.67 dB** (`150.19 dB` @ center) | `[MATHEMATICALLY DERIVED]` |
| `S3-04` | 96,000 | 32 | 3000.00 | 1500.00 | $2822.10 \dots 3177.90\text{ Hz}$ | **155.95 dB** (`156.43 dB` @ center) | `[MATHEMATICALLY DERIVED]` |
| `S3-05` | 176,400 | 64 | 2756.25 | 1378.12 | $2578.35 \dots 2934.15\text{ Hz}$ | **149.52 dB** (`150.05 dB` @ center) | `[MATHEMATICALLY DERIVED]` |
| `S3-06` | 192,000 | 64 | 3000.00 | 1500.00 | $2822.10 \dots 3177.90\text{ Hz}$ | **155.80 dB** (`156.28 dB` @ center) | `[MATHEMATICALLY DERIVED]` |

---

## 7. Integrated LUFS (`LUFS-01` .. `LUFS-10`) & LRA (`LRA-01` .. `LRA-16`) Ledgers `[MATHEMATICALLY DERIVED]`

### 7.1 Ten Integrated LUFS Scenarios ($F_s = 48\text{ kHz}$ nominal, ITU-R BS.1770-4)

| ID | Profile | $J_{\text{rel}}$ | $\Gamma_{\text{rel}}$ (LUFS) | $I_0$ (LUFS) | Max $|\Delta I|$ 512@48k | Max $|\Delta I|$ 1024@44.1k | Max $|\Delta I|$ 4096@48k |
|:---|:---|---:|---:|---:|---:|---:|---:|
| `LUFS-01` | 10s@-23 + 20s@-40 | 100 | -37.6220 | **-23.0643** | 0.0377 LU | 0.0323 LU | 0.0370 LU |
| `LUFS-02` | 10s@-23 + 20s@-36 | 297 | -37.3753 | **-27.3753** | 0.0041 LU | 0.0088 LU | 0.0326 LU |
| `LUFS-03` | 10s@-40 + 20s@-23 | 200 | -34.7072 | **-23.0320** | 0.0023 LU | 0.0162 LU | 0.0030 LU |
| `LUFS-04` | 2s@-40 + 3s@-23 | 30 | -35.1166 | **-23.2182** | 0.0159 LU | 0.1049 LU | 0.0140 LU |
| `LUFS-05` | 1s@-23 + 1s@-40 | 10 | -35.9245 | **-23.6905** | 0.0536 LU | 0.2897 LU | 0.4481 LU |
| `LUFS-06` | 5.0s@-23 + 5.0s@-40 | 50 | -35.9245 | **-23.1296** | 0.0094 LU | 0.0639 LU | 0.0755 LU |
| `LUFS-07` | 5.05s@-23 + 4.95s@-40 | 51 | -35.8817 | **-23.1702** | 0.0093 LU | 0.0202 LU | 0.0095 LU |
| `LUFS-08` | 5.025s@-23 + 4.975s@-40 | 51 | -35.9030 | **-23.1920** | 0.0093 LU | 0.0635 LU | 0.0716 LU |
| `LUFS-09` | 5s@-40 + 0.1s@-10 + 4.9s@-40 | 4 | -39.4696 | **-16.0076** | 0.9648 LU | 0.9648 LU | 0.9648 LU |
| `LUFS-10` | 5s@-23 + 0.1s@-60 + 4.9s@-23 | 97 | -33.0450 | **-23.0450** | 0.0000 LU | 0.0000 LU | 0.0000 LU |

### 7.2 Sixteen Deterministic LRA Scenarios ($F_s = 48\text{ kHz}$, EBU Tech 3342 v3.0 vs. `1800`-Bin Histogram)

| ID | Duration | $N_{\text{ref}}$ | $P_{10}$ (LUFS) | $P_{95}$ (LUFS) | Ref LRA | $N_h$ | Hist LRA | $|\Delta|$ (LU) | Status |
|:---|---:|---:|---:|---:|---:|---:|---:|---:|:---|
| `LRA-01` | 20.0s | 171 | -20.0000 | -20.0000 | **0.0000** | 171 | **0.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-02` | 40.0s | 371 | -30.0000 | -15.0000 | **15.0000** | 371 | **15.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-03` | 60.0s | 563 | -36.0468 | -12.1069 | **23.9399** | 563 | **23.9000** | **0.0399** | `[MATHEMATICALLY DERIVED]` |
| `LRA-04` | 90.0s | 871 | -30.0000 | -12.0000 | **18.0000** | 871 | **18.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-05` | 45.0s | 421 | -21.0076 | -18.1471 | **2.8604** | 421 | **2.9000** | **0.0396** | `[MATHEMATICALLY DERIVED]` |
| `LRA-06` | 180.0s | 1771 | -12.3896 | -11.2741 | **1.1155** | 1771 | **1.1000** | **0.0155** | `[MATHEMATICALLY DERIVED]` |
| `LRA-07` | 300.0s | 2000 | -22.0000 | -10.0000 | **12.0000** | 2000 | **12.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-08` | 120.0s | 800 | -28.0000 | -14.0000 | **14.0000** | 800 | **14.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-09` | 60.0s | 571 | -12.9828 | -12.9828 | **0.0000** | 571 | **0.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-10` | 75.0s | 721 | -23.2994 | -17.9159 | **5.3835** | 721 | **5.3500** | **0.0335** | `[MATHEMATICALLY DERIVED]` |
| `LRA-11` | 90.0s | 871 | -53.7920 | -35.7053 | **18.0867** | 871 | **18.0500** | **0.0367** | `[MATHEMATICALLY DERIVED]` |
| `LRA-12` | 5.0s | 21 | -21.0786 | -18.3031 | **2.7755** | 21 | **2.7500** | **0.0255** | `[MATHEMATICALLY DERIVED]` |
| `LRA-13` | 3.5s | 6 | -21.1758 | -20.2935 | **0.8824** | 6 | **0.9000** | **0.0176** | `[MATHEMATICALLY DERIVED]` |
| `LRA-14` | 30.0s | 127 | -36.9005 | -22.3678 | **14.5327** | 127 | **14.5500** | **0.0173** | `[MATHEMATICALLY DERIVED]` |
| `LRA-15` | 50.0s | 471 | -28.0000 | -12.0000 | **16.0000** | 471 | **16.0000** | **0.0000** | `[MATHEMATICALLY DERIVED]` |
| `LRA-16` | 100.0s | 971 | -30.4698 | -16.8436 | **13.6262** | 971 | **13.6500** | **0.0238** | `[MATHEMATICALLY DERIVED]` |

**Metrics:** `MaxError = 0.0399 LU`, `RMSError = 0.0219 LU` ($\le 0.10\text{ LU}$). Official EBU WAV bitstreams (`seq-3341-*.wav`, `seq-3342-*.wav`) remain `[NOT TESTED]`.

---

## 8. Shell Script Automation Matrix (`SH-01` .. `SH-08`) `[NOT EXECUTED]`

`SH-01` (build exit 13), `SH-02` (`tee` ENOSPC exit 4), `SH-03` (both fail -> 7), `SH-04` (unwritable log -> 1), `SH-05` (`lipo` arch mismatch -> 1), `SH-06` (install fail w/ rollback -> 1), `SH-07` (rollback fail logged + exit 1), `SH-08` (`auval` absent -> exit 2). All 8 scenarios are **`[NOT EXECUTED]`**.

---
**END OF TEST PLAN REV 3.7**
