# MIXING DOCTOR — PHASE 0.4.1 TEST PLAN (REV 3.1)

- **Document ID:** `MD-PHASE-0.4.1-TESTS-REV3_1`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Status:** **SPECIFICATION ONLY — ZERO NEW TESTS EXECUTED**

Builds on `PHASE0_4_1_TEST_PLAN_REV3.md` (`T01..T27`) and adds the mandatory Rev 3.1 verification matrices for **Playhead 10-case fallback (`T18a..T18e`)**, **LRA 12 deterministic EBU Tech 3342 scenarios (`LRA01..LRA12`)**, **S3 coefficient & response verification (`T24a..T24b`)**, and **BS.1770-4 Table 4 validation (`T05..T08`)**.

---

## 1. Point Critique A — Playhead Option A (4-Retry + 10-Case Validity Policy)

| ID | Scenario | Input / Fault Injection | Expected State & Behavior | Pass Criterion | Evidence |
|---|---|---|---|---|---|
| `T18a` | `4` consecutive read failures within `150 ms` | Lock/stall mock seqlock `odd` sequence for 1 tick (`<= 4` attempts) after prior `Valid` (`isPlaying = true`) | Enters `ContendedGrace`, preserves `lastValidPlayhead_.isPlaying = true` | `0` spurious `isPlaying = false` freezes of `I`/`LRA` | `[calcul]` |
| `T18b` | Startup before first block (`Unknown`) & TTL Expiry (`> 150 ms`) | (a) Drain tick before first `pushBlock`; (b) `Valid` (`isPlaying = true`), then seqlock stays busy/audio stops for `> 150 ms` | (a) `Unknown` (`isPlaying = false`); (b) transitions to `Expired` at `> 150 ms` | `I`/`LRA` halt at `150 ms` without resetting prior totals | `[calcul]` |
| `T18c` | Transport Stop / Start & Seek / Discontinuity | `isPlaying: true -> false -> true`, `dawTimeSec` backward jump (`-5.0 s`), and `droppedAudioSamples` delta `> 0` | Stop freezes `I`/`LRA` & flushes partial `100ms`/`400ms`/`3s` slots; discontinuity/seek resets TP FIR & partial windows; preserves `I`/`LRA` | Zero tail bleed across pause/seek/drop | `[calcul]` |
| `T18d` | Project Change, Sample Rate Change & `reset()` | Re-`prepare(96000)` / `release()` / new instance | Resets `lastValidPlayhead_ = {}`, `state = Unknown`, all DSP/histograms cleared | `0` cross-project / cross-rate state leakage | `[calcul]` |
| `T18e` | `TrackRuntime` & `MasterRuntime` TSan Contention Stress | Audio producer hammering `pushBlock` (`32` samples @ `192 kHz`) while worker drains (`OD-1` + `OD-2`) under `-fsanitize=thread` | Both `TrackRuntime` & `MasterRuntime` obey Option A; `0` TSan races; `0` false pauses | Passes cleanly under TSan `-O2`/`-O3` | `[expérimentation]` |

---

## 2. Point Critique B — 12 Deterministic LRA Scenarios (EBU Tech 3342 v3.0 vs `0.05 LU` Histogram)

*(All Reference values below are **mathematically calculated** on `3.0 s` windows, `100 ms` hop, `-70.0 LUFS` raw gate, `-20.0 LU` relative gate, EBU nearest-rank `ceil(p*N)-1` percentile index; **NOT YET EXECUTED** in C++.)*

| ID | Deterministic Scenario | $N_{\text{blk}}$ | Ref LRA (`LU`) | Hist `0.05 LU` (`LU`) | Abs Err (`LU`) | Rel Err | Max Err / Cause |
|---|---|---|---|---|---|---|---|
| `LRA01` | **Uniform distribution** (`[-30, -10]` LUFS linear over `60 s`) | `571` | `17.0175` | `17.0000` | `0.0175` | `0.10%` | Quantization of $P_{10}, P_{95}$ to `0.05 LU` bin centers ($\le 0.05\text{ LU}$). |
| `LRA02` | **Bimodal** (`10 s @ -18` + `10 s @ -28`, 3 s sliding) | `171` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Modes land squarely in bins `[-18.00,-17.95)` / `[-28.00,-27.95)` (`err = 0.00`). |
| `LRA03` | **Strongly concentrated** ($\sigma \approx 0.08\text{ LU}$ around `-23 LUFS`, `300` blk) | `300` | `0.1874` | `0.2000` | `0.0126` | `6.71%` | Relative error appears `6.7%` only because denominator `0.187 LU` is tiny; absolute quantization `<= 0.025 LU` per tail. |
| `LRA04` | **Bin-boundary stress** (`-25.0001` & `-15.0499`, opposite bin edges) | `200` | `9.9502` | `10.0000` | **`0.0498`** | `0.50%` | **Theoretical max non-gate quantization:** `-0.0249` + `+0.0249` = `0.0498 LU` (`< 0.05 LU`). |
| `LRA05` | **Near absolute gate `-70.0`** (`100@-70.02`, `50@-69.97`, `50@-20.0`) | `200` | `0.0000` | `0.0000` | `0.0000` | `0.00%` | Exact `L_S > -70.0` check *before* binning prevents `-70` bin-straddling error; `-69.97` falls `< Gamma_rel (-23.0 - 20 = -43)`. |
| `LRA06` | **Near relative gate `-20 LU`** (`100@-20.0`, `50@-40.03`, `50@-39.96`) + straddle caveat | `200` | `20.0300` | `20.0500` | `0.0200` | `0.10%` | Normal straddle error `0.020 LU`. *(Caveat: if $\ge 10\%$ of blocks cluster within $\pm 0.025\text{ LU}$ of $\Gamma_{\text{rel}}$, bin-center gating can flip a whole bin.)* |
| `LRA07a` | **Program `4.0 s`** (`2 s @ -18` + `2 s @ -28`) | `11` | `2.1163` *(lin: `2.0212`)* | `2.1500` | `0.0337` *(vs lin `0.129`)* | `1.59%` | Only `11` blocks: coarse quantile spacing makes `nearest_ceil` vs linear interp differ by `0.095 LU` + `0.034 LU` bin width. |
| `LRA07b` | **Program `5.0 s`** (`2.5 s @ -18` + `2.5 s @ -28`) | `21` | `4.2245` | `4.2000` | `0.0245` | `0.58%` | Quantization of transition blocks to `0.05 LU` bins. |
| `LRA07c` | **Program `10.0 s`** (`5 s @ -18` + `5 s @ -28`) | `71` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Plateau blocks dominate `P10` and `P95`. |
| `LRA07d` | **Program `20.0 s`** (`10 s @ -18` + `10 s @ -28`) | `171` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Same plateau dominance. |
| `LRA07e` | **Program `30.0 s`** (`15 s @ -18` + `15 s @ -28`) | `271` | `10.0000` | `10.0000` | `0.0000` | `0.00%` | Same plateau dominance. |
| `LRA08` | **Long program `> 10 min`** (`12 min`, 6 dynamic sections `-28..-14`) | `7171` | `14.0000` | `14.0000` | `0.0000` | `0.00%` | O(1) RAM (`28.8 KiB`) remains bounded regardless of `N=7171` (or `N=100,000+`). |
| `LRA09` | **Initial & final silence** (`5s@-90` + `10s@-18` + `10s@-26` + `5s@-90`) | `271` | `9.7609` | `9.8000` | `0.0391` | `0.40%` | Silent blocks gated out by `-70.0`; partial edge `3 s` fade blocks shift $P_{10}$ slightly (`0.0391 LU` snap). |
| `LRA10` | **Mid silence between music** (`10s@-18` + `6s@-90` + `10s@-28`) | `231` | `11.7609` | `11.8000` | `0.0391` | `0.33%` | `6 s` middle silence drops completely below `-70.0`; edge transition blocks snap by `0.0391 LU`. |
| `LRA11` | **Large variation `28 LU`** (`5s@-10`, `10s@-22`, `10s@-34`, `5s@-12`) | `271` | `24.0000` | `24.0000` | `0.0000` | `0.00%` | All sections above `-30.5` relative gate; wide range preserves exact plateau quantiles. |
| `LRA12` | **Constant signal** (`10 s @ -23.0 LUFS`) | `71` | `0.0000` | `0.0000` | `0.0000` | `—` | All blocks fall into identical single bin $\implies P_{95} - P_{10} = 0.0000\text{ LU}$. |

- **Observed maximum non-pathological error across `LRA01..LRA12`:** **`0.0498 LU`** vs `nearest_ceil` reference (`<= 0.10 LU` internal acceptance criterion satisfied; `< 3.0 s` active returns `kValidLra = 0`).
- **Additional Required Normative Vector Tests *(NOT YET EXECUTED)*:** Run official **EBU Tech 3342 v3.0 test suite (`seq-3342-*`)** + `seq-3341-*` verifying within `±0.10 LU` (or document EBU compatibility limits explicitly).

---

## 3. Point Critique C & D — S3 Filter Bank & True Peak Table 4 Verification Matrix

| ID | Test Scope | Rates | Pass Criterion | Status |
|---|---|---|---|---|
| `T24a` | **S3 LPF (`8th-order @ 300 Hz`)** across `D in {16, 32, 64}` | All 6 (`44.1..192k`) | Magnitude matches table (`25.12 Hz`: `0.000 dB`, `158.5 Hz`: `-0.00016 dB`, `177.8 Hz`: `-0.00101 dB`, `300 Hz`: `-3.010 dB`, `1200 Hz`: `<= -96.3 dB`) within `±0.02 dB` / `±0.5 dB` | **NOT EXECUTED** |
| `T24b` | **S3 9 Bandpass (`6th-order`, `25..160 Hz`)** at `2756.25 & 3000 Hz` | All 6 | `fc`: `0.000 ± 0.02 dB`; `f1/f2`: `-3.01 ± 0.03 dB`; `±1/3 oct`: `-18.30 ± 0.25 dB`; `±1 oct`: `-48.78 ± 0.6 dB`; white noise ENBW `+0.20 ± 0.03 dB` | **NOT EXECUTED** |
| `T05–T08` | **True Peak Table 4 9-Point Control + Vectors** | All 6 | Verbatim Table 4 48 values verified; branch DC sums `1.0 ± 1e-6`; `TruePeak >= SamplePeak`; $F_s/4, 45^\circ$ `+3.01 ± 0.15 dBTP`; `flushTail(12)` edge check; drop-reset zeroing; official ITU/EBU True Peak vectors pass | **NOT EXECUTED** |

*(All remaining tests `T01..T04`, `T09..T17`, `T20..T23`, `T25..T27` from `PHASE0_4_1_TEST_PLAN_REV3.md` remain integral parts of Rev 3.1.)*
