# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE & MEMORY BUDGET (REV 3.1)

- **Document ID:** `MD-PHASE-0.4.1-PERF-REV3_1`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Correction Applied vs Rev 3:** Corrected S3 decimated LF subsystem CPU reduction at `192 kHz` from **`11x` (erroneous)** to **`6.11x`** (`51.84M -> 8.49M MAC/s`, saving `43.35M MAC/s`), and added Playhead Option A (`+32 B`) vs Option B (`+96 B`) accounting.

Each quantity below is strictly classified as:
- **(A) Mathematically Calculated**
- **(B) Theoretical Estimate**
- **(C) Empirically Measured** *(NO Phase 0.4.1 DSP measurements exist yet.)*

---

## 1. Audio Thread Budget (Real-Time Callback) **(A) Mathematically Calculated**

- Additional instructions vs Phase 0.3.3: **0** (with Option A; Option B would replace 6 `STLR` stores by 1 `SWPALB` + 32 B copy).
- Heap allocations: **0 bytes**.
- Mutex locks / syscalls: **0**.
- Added latency: **0 samples** (`setLatencySamples(0)`).

---

## 2. Preallocated Worker RAM per Stereo Instance **(A) Mathematically Calculated**

| Component | @ 44.1 / 48 kHz | @ 88.2 / 96 kHz | @ 176.4 / 192 kHz |
|---|---|---|---|
| Existing SPSC Ring (`pow2`, 2 ch × 4 B) | `1,048,576 B` (`1.0 MiB`) | `2,097,152 B` (`2.0 MiB`) | `4,194,304 B` (`4.0 MiB`) |
| Playhead Fallback Option A (`lastValidPlayhead_` + state) | `40 B` | `40 B` | `40 B` |
| *(Fallback Option B if ever adopted: 3-slot triple buffer)* | *(`96 B`)* | *(`96 B`)* | *(`96 B`)* |
| Uniform 4x True Peak (2 ch × 24 × 8 B `double` delay lines) | `384 B` | `384 B` | `384 B` |
| K-Weighting (`4` biquads × `2` `double`) + `30×100 ms` slots | `~1 KB` | `~1 KB` | `~1 KB` |
| `I` & `LRA` `0.05 LU` Histograms (`2 × 1800 × 16 B`) | `57,600 B` (`56.3 KiB`) | `57,600 B` (`56.3 KiB`) | `57,600 B` (`56.3 KiB`) |
| Main STFT (`2×N×4` + `N×4` + `N×8` + `(N/2)×4` + maps) | `~57,344 B` (`56 KiB`, `N=2048`) | `~114,688 B` (`112 KiB`, `N=4096`) | `~229,376 B` (`224 KiB`, `N=8192`) |
| S3 Decimated LF Bank (`2 ch × (4 LPF + 9×3 BPF)` `double` states) | `992 B` | `992 B` | `992 B` |
| **Total NEW Phase 0.4.1 DSP RAM / Stereo Instance** | **`~117 KiB`** | **`~173 KiB`** | **`~285 KiB`** |
| **64-Track Aggregate NEW DSP RAM** | **`~7.3 MiB`** | **`~10.8 MiB`** | **`~17.8 MiB`** |

---

## 3. Exact Arithmetic Operations per Second **(A) Mathematically Calculated**

- **Uniform 4x True Peak (`OD-5`):** `48 taps × 2 ch = 96 MACs/frame`.
- **K-Weighting (`OD-6`):** `2 biquads × 5 MACs × 2 ch = 20 MACs/frame`.
- **S3 Decimated LF Bank (`OD-3`):**
  - 8th-order Butterworth anti-aliasing LPF (`4` biquads × `5` MACs × `2` ch) = `40 MACs/frame` at full $F_s$.
  - 9 bands × 3 biquads × 5 MACs × 2 ch at $F_{s,\text{lf}} = F_s / D \in \{2756.25, 3000.0\}\text{ Hz}$ = `270 × Fs_lf` (`0.744M MAC/s` @ 44.1/88.2/176.4k, `0.810M MAC/s` @ 48/96/192k).
  - **Exact Undecimated vs Decimated LF Subsystem Savings (`[1. Mathematically established]`):**
    - `@ 48 kHz (D=16)`: Undecimated `12.96M` vs Decimated `1.92M + 0.81M = 2.73M MAC/s` (**`4.75x` reduction**, saving `10.23M MAC/s`).
    - `@ 96 kHz (D=32)`: Undecimated `25.92M` vs Decimated `3.84M + 0.81M = 4.65M MAC/s` (**`5.57x` reduction**, saving `21.27M MAC/s`).
    - `@ 192 kHz (D=64)`: Undecimated `51.84M` vs Decimated `7.68M + 0.81M = 8.49M MAC/s` (**`6.11x` reduction**, saving `43.35M MAC/s` — *replaces erroneous Rev 3 `11x` claim*).
    - *(Note: On total per-track DSP at `192 kHz`, decimation reduces total arithmetic from `99.07M` to `55.72M MAC/s`, a **`1.78x` total reduction**.)*
- **Main STFT (`hop = N/4`, packed real $L + iR$):** `Fs / (N/4)` transforms/sec.

| Sample Rate (`Hz`) | Main `N_fft` | True Peak (`4x`) | K-Weight | S3 LF (Decimated) | Main STFT (Packed) | Total (1 Stereo Track) | **64 Tracks Aggregate** |
|---|---|---|---|---|---|---|---|
| `44,100` | `2048` | `4.23M` | `0.88M` | `1.76M + 0.74M = 2.50M` | `4.85M` | **`12.46M MAC/s`** | **`0.80 GMAC/s`** |
| `48,000` | `2048` | `4.61M` | `0.96M` | `1.92M + 0.81M = 2.73M` | `5.28M` | **`13.58M MAC/s`** | **`0.87 GMAC/s`** |
| `88,200` | `4096` | `8.47M` | `1.76M` | `3.53M + 0.74M = 4.27M` | `10.58M` | **`25.08M MAC/s`** | **`1.61 GMAC/s`** |
| `96,000` | `4096` | `9.22M` | `1.92M` | `3.84M + 0.81M = 4.65M` | `11.52M` | **`27.31M MAC/s`** | **`1.75 GMAC/s`** |
| `176,400` | `8192` | `16.93M` | `3.53M` | `7.06M + 0.74M = 7.80M` | `22.93M` | **`51.19M MAC/s`** | **`3.28 GMAC/s`** |
| `192,000` | `8192` | `18.43M` | `3.84M` | `7.68M + 0.81M = 8.49M` | `24.96M` | **`55.72M MAC/s`** | **`3.57 GMAC/s`** |

---

## 4. Theoretical Estimates **(B)** & Empirical Plan **(C — NOT EXECUTED)**

- **Theoretical CPU Load `(B)`:** Assuming ~`3–5 GMAC/s` scalar per Apple Silicon M1 Pro P-core, 64 stereo tracks represent ~`18%–29%` of 1 core @ `48 kHz` (`0.87 GMAC/s`) and ~`75%–120%` of 1 core equivalent (~`10%–18%` total multi-core CPU) @ `192 kHz` (`3.57 GMAC/s`). Cache behavior, `log10`/`ln` transcendentals, and thread scheduling are **not** captured in MAC counts.
- **Empirical Benchmarks `(C)` — NOT EXECUTED:** Real measurements across `1, 16, 32, 64` tracks at `48/96/192 kHz` on the user's Apple Silicon M1 Pro in Logic Pro 11 remain mandatory post-implementation.
