# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN (REV 3.3)

- **Document ID:** `MD-PHASE-0.4.1-TESTS-REV3_3`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Supported Channels:** Mono (`1`) and Stereo (`2`), dynamic Mono ↔ Stereo switches
- **Authorization Status:** **SPECIFICATION ONLY — ZERO NEW PHASE 0.4.1 TESTS IMPLEMENTED OR EXECUTED**

---

## 0. Epistemic Classification Ledger

- **[Verified by Source Inspection]** — Inspected directly in the actual repository source code at baseline commit `c0a9423a8ff6865d288861754572b57a58e9fdea`.
- **[Verified by Mathematical Calculation]** — Analytically derived or computed via IEEE-754 double precision numerical script.
- **[Simulation]** — Algorithmic simulation executed in Python 3; NOT executed inside JUCE/C++ audio plugins.
- **[Proposed Specification]** — Proposed test design for Phase 0.4.1 (NOT yet implemented in Phase 0.3.3).
- **[Blocked by Missing Authoritative Reference Data]** — Test execution blocked until official specification tables/vectors are provided.
- **[Not Yet Validated]** — Requires C++ compilation, automated test execution, or native macOS / Logic Pro 11 verification.

---

## 1. Transport Freshness & Per-Block Association Matrix (`T18-01` .. `T18-14`)

| ID | Operational Situation | Input Stimulus / Injection Method | Expected Exact State & Behavior | Verification Criterion | Status |
|---|---|---|---|---|---|
| `T18-01` | Valid playing block, processed immediately | Feed $1\text{ kHz}$ sine @ $-23\text{ LUFS}$ with `isPlaying=true, isBypassed=false`. Worker drains within $15\text{ ms}$. | State remains `FRESH_PLAYING`. Block accumulates into $100\text{ ms}$ sub-blocks and updates $I$/LRA. | $I = -23.00 \pm 0.05\text{ LUFS}$; `kIsPlaying=1`. | `[Not Yet Validated]` |
| `T18-02` | Valid playing block, processed 100 ms late | Enqueue $100\text{ ms}$ of audio with `isPlaying=true`. Artificially delay worker thread wake-up by $100\text{ ms}$. | Historical validity holds (`desc.isPlaying && !desc.isBypassed`). Block is fully accumulated upon drain. | Identical accumulation to `T18-01`; zero dropped energy. | `[Not Yet Validated]` |
| `T18-03` | Valid playing block, processed 500 ms late | Enqueue $500\text{ ms}$ of audio with `isPlaying=true`. Delay worker wake-up by $500\text{ ms}$ ($< 2.0\text{ s}$ ring capacity). | All blocks drained in FIFO order. Every valid playing block accumulates into $I$/LRA. | Zero retroactive invalidation; $I$ matches exact continuous stream. | `[Not Yet Validated]` |
| `T18-04` | Valid stopped block (`isPlaying == false`) | Feed audio with `isPlaying=false`. | State is `FRESH_STOPPED`. Excluded from $I$/LRA. $M$, $S$, Peak, RMS remain live. | $I$ and LRA stay frozen at prior totals. | `[Not Yet Validated]` |
| `T18-05` | Valid bypassed block (`isBypassed == true`) | Invoke `processBlockBypassed`. | Audio excluded from $I$/LRA. Pass-through meters ($M$, $S$, Peak) live. | $I$ and LRA stay frozen during bypass. | `[Not Yet Validated]` |
| `T18-06` | Boundary split: `Play -> Stop` inside single drain | Enqueue $3$ blocks playing then $1$ block stopped before single worker drain pass. | Split at boundary sample. Pre-stop blocks accumulate; stopped block excluded. Partial sub-block flushed. | Zero stop-tail bleed into $I$/LRA. | `[Not Yet Validated]` |
| `T18-07` | Boundary split: `Bypass <-> Active` on TRACK and MASTER | Toggle bypass mid-queue during single drain pass. | Split at boundary sample. Bypassed audio excluded; active audio accumulated. | Parity verified on both `TrackRuntime` and `MasterRuntime`. | `[Not Yet Validated]` |
| `T18-08` | Missing callback / Stall ($> 150\text{ ms}$) | Cease `pushBlock` calls while seqlock remains even & valid. Advance monotonic clock $151\text{ ms}$. | Flips to `STALE`. Future accumulation halted. Prior queued blocks in ring are drained. Prior totals preserved. | Fixes infinite TTL reset bug; $I$/LRA frozen. | `[Not Yet Validated]` |
| `T18-09` | Recovery after stall (`STALE -> RECOVERING`) | Resume audio callbacks after $200\text{ ms}$ silence with fresh `pubGen > lastSeenPubGen_`. | Enters `RECOVERING` then `FRESH_PLAYING`. Begins clean $100\text{ ms}$ sub-block without stale residue. | Seamless resume; prior totals preserved. | `[Not Yet Validated]` |
| `T18-10` | Loop wrap / Timeline scrub | `dawTimeSec` jumps backward or jumps $> 250\text{ ms}$ while `dawTimeValid && isPlaying`. | Sets `kAudioDiscontinuity`. Resets TP FIR delay lines & partial sliding windows. Preserves $I$/LRA totals. | Zero boundary splice spikes. | `[Not Yet Validated]` |
| `T18-11` | Ring / Descriptor overflow | Overfill ring buffer. | Producer drops block; sets `pendingDiscontinuity_`. Next accepted block has `kDiscontinuityBeforeBlock`. | Zero PCM/descriptor desynchronization. | `[Not Yet Validated]` |
| `T18-12` | Large block ($4096$) & `tapAudioDouble` $512$-chunking | Push $4096$-frame block drained in $2048$ chunks; push double precision block. | Descriptor metadata pinned across chunks; $512$-chunks advance `dawTimeSec` smoothly without false scrub. | Continuous accumulation without false seek. | `[Not Yet Validated]` |
| `T18-13` | Plugin `prepareToPlay` / `reset` | Re-invoke `prepare(96000, 2, 512)`. | Complete reset: rings, descriptors, filters, histograms, state set to `UNINITIALIZED`. | Zero cross-session state leakage. | `[Not Yet Validated]` |
| `T18-14` | 60-second TSan contention stress | Audio thread hammers `pushBlock` ($32$ samples @ $192\text{ kHz}$) with rapid bypass/play toggles. | Zero data races under `-fsanitize=thread`; zero descriptor desyncs; zero false pauses. | Clean TSan run with `-O2`/`-O3`. | `[Not Yet Validated]` |

---

## 2. Issue F — Complete 16-Scenario LRA Reproducibility Ledger

- Specification parameters:
  * Short-term sliding window: $3.0\text{ s}$ ($30 \times 100\text{ ms}$ sub-blocks).
  * Hop size: $100\text{ ms}$ ($10\text{ Hz}$ update rate).
  * Absolute gate: raw unquantized $L_S > -70.0\text{ LUFS}$ checked before binning.
  * Relative gate: $\Gamma_{\text{LRA}} = L_{\text{ungated}} - 20.0\text{ LU}$.
  * Primary percentile convention: **nearest-rank** index $\lceil p \cdot N_{\text{rel}} \rceil - 1$ ($0$-indexed).
  * Linear percentile convention: $p \cdot (N_{\text{rel}} - 1)$ shown for comparison.
  * Histogram: $1800$ bins covering $[-70.0, +20.0]\text{ LUFS}$ ($0.05\text{ LU}$ width).

### 16 Deterministic Scenarios Table **[Simulation]**

| ID | Exact Input Sequence (100 ms Steps) | Duration | $N_{\text{st}}$ | $N_{\text{rel}}$ | $P_{10}$ (NR) | $P_{95}$ (NR) | LRA (NR) | $P_{10}$ (Lin) | $P_{95}$ (Lin) | LRA (Lin) | $P_{10}$ (Hist) | $P_{95}$ (Hist) | Hist LRA | Abs Err vs NR |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `LRA-01` | Linear ramp `[-30, -10]` LUFS (600 blocks) | $60.0\text{ s}$ | `571` | `571` | `-27.6031` | `-11.4094` | **`16.1937`** | `-27.6031` | `-11.4261` | `16.1770` | `-27.6250` | `-11.4250` | `16.2000` | **`0.0063`** |
| `LRA-02` | Bimodal: $100 \times -18\text{ LUFS} + 100 \times -28\text{ LUFS}$ | $20.0\text{ s}$ | `171` | `171` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-03` | Concentrated: $-23 + 0.178\sin(2\pi i / 60)$ (329 blocks) | $32.9\text{ s}$ | `300` | `300` | `-23.1091` | `-22.8876` | **`0.2214`** | `-23.1057` | `-22.8876` | `0.2180` | `-23.1250` | `-22.8750` | `0.2500` | **`0.0286`** |
| `LRA-04` | Bin boundaries: $100 \times -25.0001 + 129 \times -15.0499$ | $22.9\text{ s}$ | `200` | `200` | `-25.0001` | `-15.0499` | **`9.9502`** | `-25.0001` | `-15.0499` | `9.9502` | `-25.0250` | `-15.0250` | `10.0000` | **`0.0498`** |
| `LRA-05` | Near abs gate: $100 \times -70.02 + 79 \times -69.97 + 50 \times -20.0$ | $22.9\text{ s}$ | `200` | `50` | `-27.7813` | `-20.0000` | **`7.7813`** | `-27.0687` | `-20.0000` | `7.0687` | `-27.7750` | `-19.9750` | `7.8000` | **`0.0187`** |
| `LRA-06` | Near rel gate: $100 \times -20.0 + 79 \times -40.03 + 50 \times -39.96$ | $22.9\text{ s}$ | `200` | `200` | `-40.0300` | `-20.0000` | **`20.0300`** | `-40.0300` | `-20.0000` | `20.0300` | `-40.0250` | `-19.9750` | `20.0500` | **`0.0200`** |
| `LRA-07` | Short: $20 \times -18\text{ LUFS} + 20 \times -28\text{ LUFS}$ | $4.0\text{ s}$ | `11` | `11` | `-21.6653` | `-19.5490` | **`2.1163`** | `-21.6653` | `-19.6441` | `2.0212` | `-21.6750` | `-19.5250` | `2.1500` | **`0.0337`** |
| `LRA-08` | Short: $25 \times -18\text{ LUFS} + 25 \times -28\text{ LUFS}$ | $5.0\text{ s}$ | `21` | `21` | `-23.0864` | `-18.8619` | **`4.2245`** | `-23.0864` | `-18.8619` | `4.2245` | `-23.0750` | `-18.8750` | `4.2000` | **`0.0245`** |
| `LRA-09` | Program: $50 \times -18\text{ LUFS} + 50 \times -28\text{ LUFS}$ | $10.0\text{ s}$ | `71` | `71` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-10` | Program: $100 \times -18\text{ LUFS} + 100 \times -28\text{ LUFS}$ | $20.0\text{ s}$ | `171` | `171` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-11` | Program: $150 \times -18\text{ LUFS} + 150 \times -28\text{ LUFS}$ | $30.0\text{ s}$ | `271` | `271` | `-28.0000` | `-18.0000` | **`10.0000`** | `-28.0000` | `-18.0000` | `10.0000` | `-27.9750` | `-17.9750` | `10.0000` | **`0.0000`** |
| `LRA-12` | Long: $6 \times (1200 \times \{-28, -24, -20, -16, -14, -22\})$ | $720.0\text{ s}$ | `7171` | `7171` | `-28.0000` | `-14.0000` | **`14.0000`** | `-28.0000` | `-14.0000` | `14.0000` | `-27.9750` | `-13.9750` | `14.0000` | **`0.0000`** |
| `LRA-13` | Silence edges: $50 \times -90 + 100 \times -18 + 100 \times -26 + 50 \times -90$ | $30.0\text{ s}$ | `271` | `229` | `-27.7609` | `-18.0000` | **`9.7609`** | `-27.5914` | `-18.0000` | `9.5914` | `-27.7750` | `-17.9750` | `9.8000` | **`0.0391`** |
| `LRA-14` | Mid silence: $100 \times -18 + 60 \times -90 + 100 \times -28$ | $26.0\text{ s}$ | `231` | `199` | `-29.7609` | `-18.0000` | **`11.7609`** | `-29.7609` | `-18.0000` | `11.7609` | `-29.7750` | `-17.9750` | `11.8000` | **`0.0391`** |
| `LRA-15` | Wide dynamic: $50 \times -10 + 100 \times -22 + 100 \times -34 + 50 \times -12$ | $30.0\text{ s}$ | `271` | `271` | `-34.0000` | `-10.0000` | **`24.0000`** | `-34.0000` | `-10.0000` | `24.0000` | `-33.9750` | `-9.9750` | `24.0000` | **`0.0000`** |
| `LRA-16` | Constant steady: $100 \times -23.0\text{ LUFS}$ | $10.0\text{ s}$ | `71` | `71` | `-23.0000` | `-23.0000` | **`0.0000`** | `-23.0000` | `-23.0000` | `0.0000` | `-22.9750` | `-22.9750` | `0.0000` | **`0.0000`** |

- **Statistical Summary:**
  * Declared total test count: **`16`** (`LRA-01` through `LRA-16`).
  * Maximum error vs Nearest-Rank: **`0.0498 LU`** (`LRA-04`).
  * RMS error vs Nearest-Rank: **`0.0236 LU`**.
  * Normative conformity note: Does not claim official EBU conformity without running `seq-3342-*` bitstream vectors.

---

## 3. S3 Hybrid Low-Frequency Bank Test Matrix (`T24a` .. `T24d`)

| ID | Test Scope | Sample Rates | Input Stimulus | Pass Criterion | Status |
|---|---|---|---|---|---|
| `T24a` | 8th-order anti-aliasing LPF ($f_c = 300\text{ Hz}$) frequency response | All 6 rates ($44.1\dots 192\text{k}$) | Swept and fixed sines over $[22.39, 300]\text{ Hz}$ and stopband ($> 1200\text{ Hz}$). | Droop over $[25, 160]\text{ Hz} \le 0.0002\text{ dB}$; droop @ $177.83\text{ Hz} \le 0.0011\text{ dB}$; gain @ $300\text{ Hz} = -3.01 \pm 0.05\text{ dB}$; gain @ $1200\text{ Hz} \le -96.3\text{ dB}$. | `[Not Yet Validated]` |
| `T24b` | 9 cascaded 6th-order BPFs ($25.12 \dots 158.49\text{ Hz}$) response | All 6 rates ($44.1\dots 192\text{k}$) | Steady sines at $f_c$, $f_1, f_2$, $\pm 1/3\text{ oct}$, $\pm 1\text{ oct}$, and white noise for ENBW. | $f_c$: $0.00 \pm 0.02\text{ dB}$; $f_1/f_2$: $-3.01 \pm 0.03\text{ dB}$; $\pm 1/3\text{ oct}$: $-18.30 \pm 0.25\text{ dB}$; $\pm 1\text{ oct}$: $-48.78 \pm 0.60\text{ dB}$; ENBW ratio $+0.20 \pm 0.03\text{ dB}$. | `[Not Yet Validated]` |
| `T24c` | Decimation aliasing rejection across all 6 rates | All 6 rates ($44.1\dots 192\text{k}$) | Injected $0\text{ dBFS}$ tones at $k \cdot F_{s,\text{lf}} \pm \{25.12, 63.10, 158.49, 177.83\}\text{ Hz}$ ($k=1, 2, D/2$) + swept sine $[500\text{ Hz}, F_s/2]$ + $>500\text{ Hz}$ HPF white noise. | Residual aliased energy in every band $0\dots 8$ is **$\le -120.0\text{ dBFS}$** (theoretical rejection $> 149.4\text{ dB}$). | `[Not Yet Validated]` |
| `T24d` | Multi-tone and composite ripple test | All 6 rates ($44.1\dots 192\text{k}$) | Multi-tone sum across all 9 center frequencies simultaneously. | Composite power-sum ripple over $[25.12, 158.49]\text{ Hz} \le 0.35\text{ dB}$ peak-to-peak. | `[Not Yet Validated]` |

---

## 4. True Peak Reference Tests (`TP-01` .. `TP-08`) **[Blocked by Missing Authoritative Reference Data]**

*Notice: Implementation of the True Peak metric is blocked until Table 4 coefficients are transcribed verbatim.*

| ID | Test Purpose | Stimulus | Target Behavior & Pass Threshold | Status |
|---|---|---|---|---|
| `TP-01` | Impulse response verification | Discrete unit impulse ($1.0$ at $n=0$ followed by $24$ zeros). | Output samples match verbatim Table 4 impulse response; peak aligns with group delay. | `[Blocked]` |
| `TP-02` | DC gain unity | Constant DC $+0.5$ and $-1.0$. | Each polyphase branch sums to $1.0 \pm 10^{-6}$; True Peak equals Sample Peak. | `[Blocked]` |
| `TP-03` | Mid-band sine wave | $997\text{ Hz}$ and $1\text{ kHz}$ sine at $0\text{ dBFS}$. | True Peak matches continuous-time peak ($0.000 \pm 0.05\text{ dBTP}$). | `[Blocked]` |
| `TP-04` | Near-Nyquist envelope recovery | $f = 0.42 F_s \dots 0.47 F_s$ with fractional phase sweep. | Reconstructed True Peak matches continuous envelope within $\pm 0.25\text{ dBTP}$. | `[Blocked]` |
| `TP-05` | $45^\circ$ inter-sample overshoot | $f = F_s/4, \phi = 45^\circ$, samples at $\pm 0.707107$ ($-3.0103\text{ dBFS}$). | True Peak recovers **$0.000 \pm 0.15\text{ dBTP}$** (overshoot $+3.0103 \pm 0.15\text{ dB}$) at all 6 rates (`OD-5`). | `[Blocked]` |
| `TP-06` | Phase-sensitive stereo channels | Anti-phase ($L = -R$) and arbitrary fractional phase offsets. | Independent per-channel True Peak; no synthetic mono artifacts. | `[Blocked]` |
| `TP-07` | Discontinuity / Buffer wrap | DC followed by missing block (`droppedAudioSamples > 0`). | FIR delay lines reset to zero; zero transient Gibbs spikes. | `[Blocked]` |
| `TP-08` | Official ITU-R BS.1770-4 compliance | Official ITU/EBU True Peak bitstream reference files. | Output matches official reference values within normative tolerance. | `[Blocked]` |

---

## 5. Build Script Mock Harness Matrix (`SH-01` .. `SH-08`) *(NOT EXECUTED)*

| ID | Test Scope | Mock Trigger | Pass Criterion | Status |
|---|---|---|---|---|
| `SH-01` | Build failure exit code propagation | Mock `build_step0_3.sh` returns $13$. | `BUILD_RC=13` captured; script logs error and exits with code $13$. | `[Not Yet Validated]` |
| `SH-02` | `tee` failure on full disk | Mock `tee` returns $4$; stage returns $0$. | `PIPESTATUS[1]=4` caught; script exits with code $4$. | `[Not Yet Validated]` |
| `SH-03` | Concurrent stage and `tee` failure | Mock stage returns $7$; `tee` returns $4$. | Logs both codes; returns primary stage code $7$. | `[Not Yet Validated]` |
| `SH-04` | Unwritable log directory | `MD_LOG_DIR=/proc/invalid_dir`. | Pre-flight detects error; outputs to stderr; exits $1$ before build runs. | `[Not Yet Validated]` |
| `SH-05` | Architecture mismatch | Request `x86_64` on `arm64`-only build. | `lipo -archs` catches missing arch; aborts with code $1$ before install. | `[Not Yet Validated]` |
| `SH-06` | Verified install rollback | Mock `install_step0_3.sh` returns $1$. | Restores previous bundles; wrapper exits with code $1$. | `[Not Yet Validated]` |
| `SH-07` | Failed install rollback | Corrupt backup directory during install. | `install_step0_3.sh` logs critical error; wrapper exits with code $1$. | `[Not Yet Validated]` |
| `SH-08` | `auval` tool absent | Mock `install_step0_3.sh` returns $2$. | Wrapper logs `PARTIAL (exit 2)` and exits with code $2$. | `[Not Yet Validated]` |

---

## 6. Native macOS Apple Silicon & Logic Pro 11 Benchmark Protocol (`T27`) *(NOT EXECUTED)*

*Notice: Native hardware execution is strictly prohibited in specification mode.*

- Target Hardware: Apple Silicon M1 Pro, macOS.
- Host DAW: Logic Pro 11.
- Target Builds: Native `arm64` Release AUv2 (`MIXING DOCTOR TRACK.component` & `MIXING DOCTOR MASTER.component`).
- Validation Suite:
  1. `auval -v aufx Mdtr MxDr` (TRACK) $\to$ **PASS**.
  2. `auval -v aufx Mdms MxDr` (MASTER) $\to$ **PASS**.
  3. Logic Pro 11 multi-track session: $1, 16, 32,$ and $64$ `TRACK` instances $+ 1$ `MASTER` instance across all 6 rates ($44.1, 48, 88.2, 96, 176.4, 192\text{ kHz}$).
  4. Automation verification: continuous playback with bypass toggles, loop boundary wraps, and seek scrubbing.
  5. Acceptance: `droppedAudioSamples == 0`, smooth $15\text{ Hz}$ UI update, zero audio dropouts, zero Logic Pro crashes.
