# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN (REV 3.2)

- **Document ID:** `MD-PHASE-0.4.1-TESTS-REV3_2`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Supported Sample Rates:** `44100, 48000, 88200, 96000, 176400, 192000 Hz`
- **Authorization Status:** **SPECIFICATION ONLY — ZERO NEW PHASE 0.4.1 TESTS IMPLEMENTED OR EXECUTED**

### Test Evidence & Execution Status Legend
- **Calculation (`[Calc]`):** Analytical or Python reference calculation verified in this audit (`NO C++ test run`).
- **Simulation (`[Sim]`):** Deterministic algorithmic simulation in Python (`LRA-01..LRA-16`).
- **Executable Test (`[C++ Planned — NOT EXECUTED]`):** Planned Catch2 / CTest unit or TSan stress test for Phase 0.4.1 implementation.
- **Native macOS / Logic Pro 11 (`[Native Planned — NOT EXECUTED]`):** Hardware, `auval`, and Logic Pro 11 verification.

---

## 1. Playhead Freshness & Per-Block Association Matrix (`T18-01 .. T18-13`, Issues B & C)

| ID | Lifecycle / Transition Scenario | Input / Fault Injection | Expected Exact Result & Pass Criterion | Status |
|---|---|---|---|---|
| `T18-01` | `4` seqlock retries fail within `150 ms` | Lock mock seqlock odd sequence for 1 tick after valid `isPlaying=true` (`age <= 150 ms`) | Enters `ContendedGrace`, keeps `lastValidPlayhead_.isPlaying=true`; `0` false pauses | `[C++ Planned — NOT EXECUTED]` |
| `T18-02` | **Audio producer stopped while seqlock stays even & valid (`isPlaying=true`)** | Stop calling `pushBlock` while seqlock sits at even `2m` (`tryReadLatestPlayhead == true` forever); advance monotonic clock `151 ms` | `pubGen` unchanged & `(nowNs - lastAudioCallbackSteadyNs_) > 150 ms` $\implies$ flips to **`Expired`** (`isPlaying=false`); `I`/`LRA` halt cleanly without wiping totals | `[C++ Planned — NOT EXECUTED]` |
| `T18-03` | Startup before first block (`Unknown`) | Drain tick before any `pushBlock()` | `Unknown`: `effectiveIsPlaying=false`, `dawTimeValid=false`, `0` `I`/`LRA` energy | `[C++ Planned — NOT EXECUTED]` |
| `T18-04` | Exact `150 ms` TTL boundary check | Hold producer silent for `149 ms`, then `151 ms` | `<= 150 ms`: `ContendedGrace` preserved; `> 150 ms`: immediate `Expired` | `[C++ Planned — NOT EXECUTED]` |
| `T18-05` | Multi-block drain: `Play -> Stop` inside single drain | Queue 3 blocks (`isPlaying=true`) + 1 block (`isPlaying=false`) before single worker drain | Pre-stop 3 blocks enter `I`/`LRA`; sliding windows flush at exact boundary; Block 4 excluded | `[C++ Planned — NOT EXECUTED]` |
| `T18-06` | Multi-block drain: `Stop -> Play` inside single drain | Queue 2 blocks (`isPlaying=false` loud `-6 dBFS`) + 2 blocks (`isPlaying=true` `-23 LUFS`) before single drain | Loud stopped blocks NEVER enter `I`/`LRA` (`I = -23.00 ± 0.05 LUFS`) | `[C++ Planned — NOT EXECUTED]` |
| `T18-07` | Multi-block drain: `Active <-> Bypass` inside BOTH `TrackRuntime` & `MasterRuntime` | Interleave `processBlock` (`-23 LUFS`) and `processBlockBypassed` (`0 dBFS`) in one drain cycle | Bypassed blocks excluded from `I`/`LRA` (`M`/`S` still live); validates `OD-1`+`OD-2` on `MasterRuntime` | `[C++ Planned — NOT EXECUTED]` |
| `T18-08` | Multi-block drain: Loop wrap (`dawTimeSec` backward jump) | Push block at `t=8.0 s` then block at `t=0.0 s` in single drain | `kAudioDiscontinuity` triggers at exact boundary: TP FIR & partial sliding windows reset; `I`/`LRA` preserved | `[C++ Planned — NOT EXECUTED]` |
| `T18-09` | Multi-block drain: Seek / Scrub jump | `dawTimeSec` jumps `+30.0 s` while `isPlaying` true or false | Discontinuity resets TP FIR & partial sliding windows cleanly (`0` splice spike) | `[C++ Planned — NOT EXECUTED]` |
| `T18-10` | Ring / Descriptor overflow drop | Fill ring to capacity, push overflow block (`droppedAudioSamples` > 0), then drain and push clean block | Overflow sets `kDiscontinuityBeforeBlock` on next accepted block; zero PCM/descriptor desync | `[C++ Planned — NOT EXECUTED]` |
| `T18-11` | Large block (`4096`) drained in `2048` chunks & `double` `512`-chunking | Push `4096` float block and `4096` double block (`dawTimeValid=true`) | Descriptor remains pinned across `2048` pops; `512`-chunks advance `dawTimeSec` smoothly (no false seek!) | `[C++ Planned — NOT EXECUTED]` |
| `T18-12` | Project close/reopen, project switch, rate change & `reset()` | Re-`prepare(96000)` / `release()` / `reset()` | Clears ring, descriptors, `lastSeenPubGen_`, `lastAudioCallbackSteadyNs_`, `state=Unknown` (`0` carryover) | `[C++ Planned — NOT EXECUTED]` |
| `T18-13` | TSan 60 s contention stress (`TrackRuntime` + `MasterRuntime`) | `32`-sample blocks @ `192 kHz` under `-fsanitize=thread` with rapid play/bypass flips | `0` TSan races, `0` descriptor desyncs, `0` false pauses | `[C++ Planned — NOT EXECUTED]` |

---

## 2. Issue D — Exact **16 Deterministic LRA Scenarios** (`LRA-01` .. `LRA-16`)

- **Declared Total Scenarios:** **`16`** (`LRA-01` through `LRA-16` — exact 1:1 count match!).
- **Percentile Convention Documented Explicitly:**
  - **Primary Exact Reference (`Ref_NR`):** EBU Tech 3342 v3.0 `3.0 s` sliding blocks (`30 × 100 ms`), `100 ms` hop, `-70.0 LUFS` raw absolute gate, `-20.0 LU` relative gate, **nearest-rank percentile** index `ceil(p * N_rel) - 1` (0-indexed), matching cumulative lookup `ceil(p * N_rel)` in the `0.05 LU` sorted histogram (`[-70.0, +20.0]`, `1800` bins).
  - **Linear Interpolation Cross-Check (`Ref_Lin`):** Shows `p * (N_rel - 1)` linear quantile values for transparency on small-$N$ stepped edges (`LRA-05`, `LRA-07`).
- **Epistemic Tag:** All numbers below are **`[Sim]`** (Python 3 IEEE-754 double simulation over `100 ms` power blocks); **NOT YET EXECUTED** in C++.
- **Aggregate Statistics Across All 16 Scenarios (vs `Ref_NR`):**
  - **Max Absolute Error:** **`0.0498 LU`** (`<= 0.10 LU` internal tolerance).
  - **RMS Error:** **`0.0236 LU`**.

| ID | Deterministic Scenario (`100 ms` Input Sequence) | $N_{\text{st}}$ | $N_{\text{rel}}$ | `Ref_NR` (`LU`) | `Ref_Lin` (`LU`) | `Hist 0.05 LU` (`LU`) | Abs Err vs `Ref_NR` (`LU`) | Rel Err | Cause / Note |
|---|---|---|---|---|---|---|---|---|---|
| `LRA-01` | Uniform ramp `[-30, -10]` LUFS over `60.0 s` (`600` blks) | `571` | `571` | `16.1937` | `16.1770` | `16.2000` | `0.0063` | `0.04%` | Smooth `0.05 LU` bin-center rounding. |
| `LRA-02` | Bimodal (`10 s @ -18` + `10 s @ -28`) | `171` | `171` | `10.0000` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Modes land squarely on bin centers. |
| `LRA-03` | Concentrated `6 s` sine $\pm 0.178\text{ LU}$ around `-23` ($\sigma=0.08\text{ LU}$) | `300` | `300` | `0.2214` | `0.2180` | `0.2500` | `0.0286` | `12.91%` | Tiny `0.22 LU` denominator exaggerates `%`; abs `0.029 LU`. |
| `LRA-04` | Bin-boundary stress (`-25.0001` & `-15.0499`, `22.9 s`) | `200` | `200` | `9.9502` | `9.9502` | `10.0000` | **`0.0498`** | `0.50%` | **Theoretical non-gate worst-case:** `0.0249 + 0.0249 LU`. |
| `LRA-05` | Near abs gate (`10 s@-70.02`, `7.9 s@-69.97`, `5 s@-20.0`) | `200` | `50` | `7.7813` | `7.0687` | `7.8000` | `0.0187` | `0.24%` | Raw pre-gate `>-70.0` exact; `Ref_Lin` differs on stepped tail (`N=50`). |
| `LRA-06` | Near rel gate (`10 s@-20`, `7.9 s@-40.03`, `5 s@-39.96`) | `200` | `200` | `20.0300` | `20.0300` | `20.0500` | `0.0200` | `0.10%` | Passes `<=0.05 LU`; bin-straddle caveat documented if $\ge 10\%$ mass on $\Gamma_{\text{rel}}$. |
| `LRA-07` | Short program `4.0 s` (`2 s @ -18` + `2 s @ -28`) | `11` | `11` | `2.1163` | `2.0212` | `2.1500` | `0.0337` | `1.59%` | Coarse quantiles (`N=11`); within `±0.25 LU` marginal allowance. |
| `LRA-08` | Short program `5.0 s` (`2.5 s @ -18` + `2.5 s @ -28`) | `21` | `21` | `4.2245` | `4.2245` | `4.2000` | `0.0245` | `0.58%` | Transition quantization. |
| `LRA-09` | Program `10.0 s` (`5 s @ -18` + `5 s @ -28`) | `71` | `71` | `10.0000` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Plateaus dominate `P10` / `P95`. |
| `LRA-10` | Program `20.0 s` (`10 s @ -18` + `10 s @ -28`) | `171` | `171` | `10.0000` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Plateaus dominate `P10` / `P95`. |
| `LRA-11` | Program `30.0 s` (`15 s @ -18` + `15 s @ -28`) | `271` | `271` | `10.0000` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Plateaus dominate `P10` / `P95`. |
| `LRA-12` | Long program `12 min` (`6 × 2 min` sections `-28..-14`) | `7171` | `7171` | `14.0000` | `14.0000` | `14.0000` | `0.0000` | `0.00%` | Proves `O(1)` `28.8 KiB` bounded RAM at `N=7171`. |
| `LRA-13` | Initial & final silence (`5s@-90`, `10s@-18`, `10s@-26`, `5s@-90`) | `271` | `229` | `9.7609` | `9.5914` | `9.8000` | `0.0391` | `0.40%` | Silence gated by `-70.0`; fade block quantized. |
| `LRA-14` | Mid silence (`10 s @ -18`, `6 s @ -90`, `10 s @ -28`) | `231` | `199` | `11.7609` | `11.7609` | `11.8000` | `0.0391` | `0.33%` | `6 s` mid-silence excluded by `-70.0` gate. |
| `LRA-15` | Large variation `24 LU` (`5s@-10, 10s@-22, 10s@-34, 5s@-12`) | `271` | `271` | `24.0000` | `24.0000` | `24.0000` | `0.0000` | `0.00%` | Wide dynamic plateau preserved accurately. |
| `LRA-16` | Constant steady signal (`10 s @ -23.0 LUFS`) | `71` | `71` | `0.0000` | `0.0000` | `0.0000` | `0.0000` | `0.00%` | Single bin $\implies P_{95} - P_{10} = 0.0000$. |

- **Explicit Normative Disclaimer:** `LRA-01..LRA-16` validate internal `0.05 LU` histogram accuracy (`Max = 0.0498 LU`, `RMS = 0.0236 LU`) ONLY; **no EBU R128 / Tech 3342 compliance is claimed** until official `seq-3342-*` vectors are executed in C++.

---

## 3. Issue E — True Peak Table 4 (`T05..T08`) 7-Category Plan *(NOT EXECUTED)*

| Category | Test Stimulus | Rates | Expected Behavior & Pass Criterion | Status |
|---|---|---|---|---|
| `TP-01` | Unit impulse (`1.0` at $n=0$ + `flushTail(12)`) | All 6 | Peak aligns with verbatim Table 4 max tap (`~1.0`); zero spurious NaN/edge error | `[C++ Planned — NOT EXECUTED]` |
| `TP-02` | DC signals (`+0.5`, `-1.0`) | All 6 | All 4 polyphase branches sum to `1.0 ± 1e-6`; `truePeakDb = 0.000 / -6.021 dBTP` | `[C++ Planned — NOT EXECUTED]` |
| `TP-03` | Mid-band sines (`997 Hz`, `1 kHz`, `0 dBFS`) | All 6 | `truePeakDb >= peakDb` and `0.000 ± 0.05 dBTP` steady-state | `[C++ Planned — NOT EXECUTED]` |
| `TP-04` | Near-Nyquist stress (`0.42 F_s .. 0.47 F_s`, fractional phases) | All 6 | Envelope recovery within `±0.25 dBTP` (`truePeakDb >= peakDb` always) | `[C++ Planned — NOT EXECUTED]` |
| `TP-05` | Inter-sample peak ($F_s/4, 45^\circ$, sample peak `-3.01 dBFS`) | All 6 | Recovers **`0.00 ± 0.15 dBTP`** (`+3.01 dB` overshoot) uniformly across all 6 rates (`OD-5`) | `[C++ Planned — NOT EXECUTED]` |
| `TP-06` | Phase-sensitive stereo (`L=-R`, fractional offset `L/R`) & Mono | All 6 | Independent per-channel True Peak; Mono mirrors `ch0` only for UI | `[C++ Planned — NOT EXECUTED]` |
| `TP-07` | Buffer-edge wrap, `droppedAudioSamples` discontinuity & official ITU/EBU vectors | All 6 | Delay lines zero on discontinuity (`0` bogus spikes); official Table 4 vectors pass verbatim | `[C++ Planned — NOT EXECUTED]` |

---

## 4. Issue F — S3 Hybrid Spectral Bank Test Matrix (`T24a..T24d`) *(NOT EXECUTED)*

| ID | Scope | Rates | Input / Protocol | Pass Criterion | Status |
|---|---|---|---|---|---|
| `T24a` | **8th-Order LPF (`300 Hz`) Ripple, Droop & $\tau_g$** | All 6 | Swept & fixed tones across `[25, 160] Hz`, `177.83 Hz`, `300 Hz` | Droop `[25,160] Hz <= 0.0002 dB` (`-0.000185 dB` @ `160 Hz`); `-0.00101 dB` @ `177.83 Hz`; `-3.010 dB` @ `300 Hz`; LPF $\tau_g \in [2.725, 3.061]\text{ ms}$ | `[Calc]` / `[C++ Planned]` |
| `T24b` | **9×6th-Order BPF (`25..160 Hz`) & Edges/Offsets** | All 6 | Exact $f_c$, edges $f_1/f_2$, offsets $\pm 1/3\text{ oct}$, $\pm 1\text{ oct}$, swept sine (`20..200 Hz`), white-noise ENBW | $f_c$: `0.000 ± 0.02 dB`; $f_1/f_2$: `-3.010 ± 0.03 dB`; $\pm 1/3\text{ oct}$: `-18.30 ± 0.25 dB`; $\pm 1\text{ oct}$: `-48.78 ± 0.6 dB`; composite `[25.12, 158.49] Hz` power-sum ripple `~0.314 dB`; ENBW `+0.200 ± 0.03 dB` | `[Calc]` / `[C++ Planned]` |
| `T24c` | **S3 Rigorous Anti-Aliasing** | All 6 | Fixed `0 dBFS` tones at $k\cdot F_{s,\text{lf}} \pm \{22.39, f_c, 177.83\}\text{ Hz}$ ($k=1..\lfloor D/2 \rfloor$, incl. `2578.42` / `2822.17 Hz`); sweep `500 Hz -> 0.49 Fs`; HPF `>500 Hz` (`>140 dB` LF stopband) white noise vs undecimated ref | Residual aliased energy in every band `0..8` **`<= -120.0 dBFS`** (`-149.4..-156.5 dB` expected) across all 6 rates | `[Calc]` / `[C++ Planned]` |
| `T24d` | **Main STFT `[20, 60) Hz` Resolution & Baseline `T01..T04, T09..T17, T20..T23, T25`** | All 6 | `40 Hz` `-12 dBFS` @ `176.4/192 kHz` (`N=8192`), K-weighting (`T10` `-3.7013/-0.6910`, `T11` `997/1000 Hz`, `T13` `-23/-40` -> `-23.0643`, `T14` `-23/-36` -> `-27.3753`), Transients, Stereo, `NaN/Inf` | All unit checks pass within spec tolerances; `0` heap allocs; `0` TSan races | `[C++ Planned — NOT EXECUTED]` |

---

## 5. Build Wrapper & Apple Silicon / Logic Pro 11 Matrix (`T26`, `T27`) *(NOT EXECUTED)*

- **`T26` (`SH-01 .. SH-08`):** Non-destructive Bash 3.2.57 mock harness verifying `build_and_install.sh` top-level `set +e`/`set -e` ownership, `PIPESTATUS` atomic capture, arch check abort, rollback preservation (`exit 1`), and `auval`-absent preservation (`exit 2`). **NOT EXECUTED** (`bash -n` syntax only).
- **`T27` (Apple Silicon M1 Pro + Logic Pro 11):** Native Release `arm64` build $\to$ `auval -v aufx Mdtr MxDr` & `Mdms MxDr` $\to$ Logic Pro 11 (`44.1..192 kHz`, `1..64` tracks, Session Groups `1..4`, close/reopen, duplicate track, 2 consecutive projects, bypass toggle, loop wrap). **NOT EXECUTED**.
