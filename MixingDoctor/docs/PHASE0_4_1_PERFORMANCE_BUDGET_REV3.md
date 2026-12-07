# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE & MEMORY BUDGET (REV 3)

- **Document ID:** `MD-PHASE-0.4.1-PERF-REV3`
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea`
- **Target Hardware:** Apple Silicon macOS (M1 Pro benchmark target post-implementation)

Each quantity below is strictly separated into:
- **(A) Mathematically Calculated**
- **(B) Theoretical Estimate**
- **(C) Empirically Measured** *(Note: NO Phase 0.4.1 DSP measurements exist yet.)*

---

## 1. Audio Thread Budget (Real-Time Callback)

- **(A) Mathematically Calculated / Architecture Invariant:**
  - Additional instructions vs Phase 0.3.3: **0**.
  - Heap allocations: **0 bytes**.
  - Mutex locks / syscalls: **0**.
  - Added latency: **0 samples** (`setLatencySamples(0)`).

---

## 2. Preallocated Worker RAM per Stereo Plugin Instance **(A) Mathematically Calculated**

Zero dynamic heap allocations occur inside `pushSamples()` or `computeResult()`. All buffers below are sized once in `prepare()`:

| Component | @ 44.1 / 48 kHz | @ 88.2 / 96 kHz | @ 176.4 / 192 kHz |
|---|---|---|---|
| Existing SPSC Ring (`max(2*Fs, 8*blk, 16384)` pow2 × 2 ch × 4 B) | `1,048,576 B` (`1.0 MiB`) | `2,097,152 B` (`2.0 MiB`) | `4,194,304 B` (`4.0 MiB`) |
| Uniform 4x True Peak (2 ch × 24 × 8 B `double` delay lines) | `384 B` | `384 B` | `384 B` |
| K-Weighting (`4` biquads × `2` `double` states) + 30×100 ms steps | `~1 KB` | `~1 KB` | `~1 KB` |
| `I` & `LRA` `0.05 LU` Histograms (`2 × 1800 × 16 B`) | `57,600 B` (`56.3 KiB`) | `57,600 B` (`56.3 KiB`) | `57,600 B` (`56.3 KiB`) |
| Main STFT (`2×N×4` ch + `N×4` win + `N×8` complex + `(N/2)×4` prevMag + maps) | `~57,344 B` (`56 KiB`, `N=2048`) | `~114,688 B` (`112 KiB`, `N=4096`) | `~229,376 B` (`224 KiB`, `N=8192`) |
| S3 Decimated LF Bank (2 ch × `(4 LPF + 9×3 BPF)` `double` biquad states) | `992 B` | `992 B` | `992 B` |
| **Total NEW Phase 0.4.1 DSP RAM / Stereo Instance** | **`~117 KiB`** | **`~173 KiB`** | **`~285 KiB`** |
| **64-Track Aggregate NEW DSP RAM** | **`~7.3 MiB`** | **`~10.8 MiB`** | **`~17.8 MiB`** |

---

## 3. Exact Arithmetic Operations per Second (Stereo Instance) **(A) Mathematically Calculated**

Assumptions for exact MAC counting (1 MAC = 1 multiply + 1 accumulate; DF-II-T biquad = 5 MACs/sample/channel):
- **Uniform 4x True Peak:** 48 taps/sample/channel (4 phases × 12 MACs) → `2 ch × 48 = 96 MACs/frame`.
- **K-Weighting:** 2 biquads × 5 MACs × 2 ch = `20 MACs/frame`.
- **S3 Decimated LF Filter Bank:**
  - Anti-alias 8th-order Butterworth LPF (4 biquads × 5 MACs × 2 ch) = `40 MACs/frame`.
  - 9 bands × 3 biquads × 5 MACs × 2 ch at $F_{s,\text{lf}} = F_s / D \le 3000\text{ Hz}$ ($D \in \{16, 32, 64\}$) = `270 × 3000 = 0.81M MAC/s` constant across ALL sample rates!
  - *(Comparison if run undecimated at 192 kHz: `270 × 192,000 = 51.84M MAC/s` — decimation achieves a **~11x reduction** at 192 kHz.)*
- **Main STFT (`hop = N/4`, packed real $L + iR$ in 1 complex radix-2 FFT):**
  - Radix-2 butterfly flops $\approx 5 N \log_2 N$ real flops/frame ($\approx 2.5 N \log_2 N$ MAC-equivalents) + Hann multiply/unpack $\approx 6 N$. Executed `Fs / (N/4)` times/sec.
- **RMS / Peak / Stereo / Sanitization:** ~12 ops/frame (`0.58M ops/s` @ 48k, `2.30M ops/s` @ 192k).

| Sample Rate (`Hz`) | Main `N_fft` | True Peak (`4x`) | K-Weight | S3 LF (Decimated) | Main STFT (Packed) | Total (1 Stereo Track) | **64 Tracks Aggregate** |
|---|---|---|---|---|---|---|---|
| `44,100` | `2048` | `4.23M` | `0.88M` | `1.76M + 0.74M = 2.50M` | `4.85M` | **`12.46M MAC/s`** | **`0.80 GMAC/s`** |
| `48,000` | `2048` | `4.61M` | `0.96M` | `1.92M + 0.81M = 2.73M` | `5.28M` | **`13.58M MAC/s`** | **`0.87 GMAC/s`** |
| `88,200` | `4096` | `8.47M` | `1.76M` | `3.53M + 0.74M = 4.27M` | `10.58M` | **`25.08M MAC/s`** | **`1.61 GMAC/s`** |
| `96,000` | `4096` | `9.22M` | `1.92M` | `3.84M + 0.81M = 4.65M` | `11.52M` | **`27.31M MAC/s`** | **`1.75 GMAC/s`** |
| `176,400` | `8192` | `16.93M` | `3.53M` | `7.06M + 0.74M = 7.80M` | `22.93M` | **`51.19M MAC/s`** | **`3.28 GMAC/s`** |
| `192,000` | `8192` | `18.43M` | `3.84M` | `7.68M + 0.81M = 8.49M` | `24.96M` | **`55.72M MAC/s`** | **`3.57 GMAC/s`** |

---

## 4. Theoretical CPU Load Estimates **(B) Theoretical Estimate**

- Assuming conservative non-vectorized scalar execution (~`3–5 GMAC/s` single-core throughput on modern Apple Silicon M1 Pro P-cores, or faster with NEON):
  - **1 Stereo Track @ 48 kHz (`13.58M MAC/s`):** ~`0.3%–0.5%` of 1 core.
  - **64 Tracks @ 48 kHz (`0.87 GMAC/s`):** ~`18%–29%` of 1 core equivalent (~`2.5%–4.5%` across 8–10 cores).
  - **64 Tracks @ 192 kHz (`3.57 GMAC/s`):** ~`75%–120%` of 1 core equivalent (~`10%–18%` total multi-core CPU).
- *Explicit Caveat:* Cache misses, branch mispredictions, `log10`/`ln` transcendentals, and thread wake-up overhead are **not** captured by MAC counts alone.

---

## 5. Planned Measurements **(C) Empirically Measured — NOT YET EXECUTED**

Post-implementation verification plan:
1. Linux `g++ -O3` microbenchmark measuring `ns/sample` across 1 and 64 simulated tracks at `44.1..192 kHz`.
2. User's **Apple Silicon M1 Pro (macOS, Logic Pro 11)** benchmark: CPU meter & Activity Monitor / `powermetrics` across 1, 16, 32, and 64 `TRACK` + `MASTER` instances at `48 kHz`, `96 kHz`, and `192 kHz`, verifying zero audio dropouts (`droppedAudioSamples == 0`).
