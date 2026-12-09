# MIXING DOCTOR — PHASE 0.4.1 STEP 1: PERFORMANCE & MEMORY REPORT
## Final Mathematical Correction — Exact Relative Loudness Gating

- **Document ID:** `MD-PHASE-0.4.1-STEP1-PERF-REPORT-FINAL`
- **Revision:** Step 1 Final — Exact Relative Gating
- **Benchmark Source:** `MixingDoctor/tests/bench_integrated_loudness.cpp`

---

## 1. Execution Hardware Disclosure

- **Measured Hardware:** Linux x86_64 container (`4.19.0-gvisor`), `g++ (Debian 12.2.0-14+deb12u1) 12.2.0`, `-std=c++20 -O2`.
- **Hardware Disclaimer:** These measurements reflect execution on the host Linux container environment. They are **NOT** Apple Silicon M1 Pro / arm64 measurements. Native profiling on Apple Silicon via Xcode Instruments (`Time Profiler` / `Allocations`) must be performed on macOS hardware.

---

## 2. Audio Streaming Throughput Benchmarks (`10.0 s` Streams, `5` Iterations)

| Sample Rate | Ch | Block Size | Format | `prepare()` Time | Mean (`ns/frame`) | Per-Ch (`ns/ch-sample`) | Best (`ns/frame`) | Host 1-Core CPU | Throughput (`x RT`) | Memory |
|:---|---:|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| `48,000 Hz` | 2 | 512 | `float32` | `656.51 us` | **13.73** | 6.86 | 12.99 | **0.07%** | `1517.63x` | `576,384 B` |
| `96,000 Hz` | 2 | 512 | `float32` | `700.42 us` | **13.85** | 6.92 | 12.58 | **0.13%** | `752.25x` | `576,384 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `47.64 us` | **14.36** | 7.18 | 13.81 | **0.28%** | `362.81x` | `576,384 B` |
| `192,000 Hz` | 1 | 512 | `float32` | `926.09 us` | **8.89** | 8.89 | 8.55 | **0.17%** | `586.00x` | `576,384 B` |
| `48,000 Hz` | 2 | 64 | `float32` | `61.11 us` | **13.45** | 6.73 | 13.12 | **0.06%** | `1548.61x` | `576,384 B` |
| `192,000 Hz` | 2 | 64 | `float32` | `48.90 us` | **13.87** | 6.94 | 12.85 | **0.27%** | `375.46x` | `576,384 B` |
| `48,000 Hz` | 2 | 512 | `float32` | `42.47 us` | **13.00** | 6.50 | 12.61 | **0.06%** | `1602.32x` | `576,384 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `45.53 us` | **13.29** | 6.65 | 13.01 | **0.26%** | `391.77x` | `576,384 B` |
| `48,000 Hz` | 2 | 4096 | `float32` | `46.77 us` | **12.96** | 6.48 | 12.67 | **0.06%** | `1607.50x` | `576,384 B` |
| `192,000 Hz` | 2 | 4096 | `float32` | `48.36 us` | **13.63** | 6.82 | 12.87 | **0.26%** | `382.07x` | `576,384 B` |
| `192,000 Hz` | 2 | 512 | `float64` | `49.42 us` | **13.40** | 6.70 | 13.09 | **0.26%** | `388.76x` | `576,384 B` |

*(Bare chunking harness overhead measured at `0.00 ns/frame`.)*

---

## 3. Exact `getResult()` & `reset()` Latency Benchmarks

Measured over 100 trials (`getResult()`) and 200 trials (`reset()`) across programme durations up to the full `2.0 hour` (`72,000` active blocks) bounded exact capacity and instance counts `1`, `16`, `32`, and `65`:

| Programme Length | Exact Blocks | Instances | Mean ($\mu\text{s}$) | Median ($\mu\text{s}$) | 95th % ($\mu\text{s}$) | Max ($\mu\text{s}$) |
|:---|---:|---:|---:|---:|---:|---:|
| **$0.5\text{ seconds}$** | `2` | **1** | 0.08 | 0.07 | 0.08 | 0.51 |
| **$0.5\text{ seconds}$** | `2` | **16** | 0.88 | 0.74 | 1.12 | 9.90 |
| **$0.5\text{ seconds}$** | `2` | **32** | 1.49 | 1.44 | 1.45 | 6.37 |
| **$0.5\text{ seconds}$** | `2` | **65** | 3.49 | 2.90 | 4.20 | 37.73 |
| **$1\text{ minute}$** | `597` | **1** | 2.24 | 1.62 | 2.07 | 57.52 |
| **$1\text{ minute}$** | `597` | **16** | 28.59 | 25.52 | 41.69 | 192.19 |
| **$1\text{ minute}$** | `597` | **32** | 55.79 | 50.97 | 82.13 | 198.00 |
| **$1\text{ minute}$** | `597` | **65** | 109.71 | 104.19 | 137.99 | 179.61 |
| **$10\text{ minutes}$** | `5,997` | **1** | 15.87 | 15.57 | 17.53 | 22.66 |
| **$10\text{ minutes}$** | `5,997` | **16** | 263.93 | 259.26 | 300.73 | 371.48 |
| **$10\text{ minutes}$** | `5,997` | **32** | 523.11 | 517.43 | 573.02 | 592.63 |
| **$10\text{ minutes}$** | `5,997` | **65** | 1,263.65 | 1,201.28 | 1,698.22 | 2,555.25 |
| **$1\text{ hour}$** | `35,997` | **1** | 106.46 | 96.26 | 162.96 | 468.09 |
| **$1\text{ hour}$** | `35,997` | **16** | 1,647.58 | 1,551.44 | 1,834.37 | 6,307.48 |
| **$1\text{ hour}$** | `35,997` | **32** | 3,143.12 | 3,090.91 | 3,421.48 | 5,097.30 |
| **$1\text{ hour}$** | `35,997` | **65** | 6,450.08 | 6,358.72 | 7,071.90 | 7,778.86 |
| **$2\text{ hours}$** | `71,997` | **1** | 210.05 | 206.36 | 252.91 | 384.07 |
| **$2\text{ hours}$** | `71,997` | **16** | 3,427.01 | 3,269.86 | 3,629.15 | 14,714.64 |
| **$2\text{ hours}$** | `71,997` | **32** | 6,569.94 | 6,440.23 | 7,529.39 | 9,770.51 |
| **$2\text{ hours}$** | `71,997` | **65** | 14,999.14 | 14,073.86 | 22,332.17 | 25,915.97 |

### `reset()` Cost
- `1` instance: Mean **`0.03 us`**, Median **`0.03 us`**, p95 `0.04 us`, Max `0.09 us`
- `16` instances: Mean **`0.13 us`**, Median **`0.13 us`**, p95 `0.13 us`, Max `0.46 us`
- `32` instances: Mean **`0.24 us`**, Median **`0.23 us`**, p95 `0.24 us`, Max `1.70 us`
- `65` instances: Mean **`0.45 us`**, Median **`0.44 us`**, p95 `0.45 us`, Max `2.43 us`

---

## 4. Exact Memory Footprint & Multi-Instance Scaling

| Metric | Exact Bytes | MiB |
|:---|---:|---:|
| `sizeof(IntegratedLoudness)` | `384 B` | — |
| `exactBlocks_` (`72,000 * 8 B`, `2.0 h` active `> -70 LUFS`) | `576,000 B` | `0.549 MiB` |
| **Per Instance Total** | **`576,384 B`** | **`0.550 MiB`** |
| **16 Instances** | **`9,222,144 B`** | **`8.795 MiB`** |
| **32 Instances** | **`18,444,288 B`** | **`17.590 MiB`** |
| **65 Instances (`64 TRACK + 1 MASTER`)** | **`37,464,960 B`** | **`35.729 MiB`** |
| **Audio Callback Heap Footprint** | **`0 B`** | **`0 MiB`** |
