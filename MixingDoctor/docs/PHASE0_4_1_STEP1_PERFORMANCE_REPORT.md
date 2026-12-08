# MIXING DOCTOR — PHASE 0.4.1 STEP 1: PERFORMANCE & MEMORY REPORT
## Final Corrective Patch — Histogram Gating Accuracy & High-Level Overflow

- **Document ID:** `MD-PHASE-0.4.1-STEP1-PERF-REPORT-FINAL`
- **Revision:** Step 1 Final Corrective Patch
- **Benchmark Source:** `MixingDoctor/tests/bench_integrated_loudness.cpp`

---

## 1. Execution Hardware Disclosure

- **Measured Hardware:** Linux x86_64 container (`4.19.0-gvisor`), AuthenticAMD Family 25 Model 1 (`3057.283 MHz`, `2` vCPUs, `8192 KB` cache), compiled with `g++ 12.2.0 -std=c++20 -O2`.
- **Hardware Disclaimer:** These measurements reflect execution on the host Linux container environment. They are **NOT** Apple Silicon M1 Pro / arm64 measurements. Apple Silicon profiling with Xcode Instruments must be performed on the target macOS system.

---

## 2. Audio Callback Streaming Throughput Benchmarks (`10.0 s` Audio Streams, `5` Iterations)

All runs pre-generate audio outside the timed region, isolate initial `prepare()` allocation time, measure bare `while`-loop chunking overhead (`harness = 0.00 ns/frame`), and assign DSP output to a sink.

| Sample Rate | Ch | Block Size | Format | `prepare()` Time | Mean DSP Time (`ns/frame`) | Per-Channel (`ns/ch-sample`) | Best (`ns/frame`) | Host 1-Core CPU | Throughput (`x RT`) | Memory Footprint |
|:---|---:|---:|:---|---:|---:|---:|---:|---:|---:|---:|
| `48,000 Hz` | 2 | 512 | `float32` | `5757.65 us` | **12.91** | 6.45 | 12.42 | **0.06%** | `1613.97x` | `5,376,424 B` |
| `96,000 Hz` | 2 | 512 | `float32` | `5654.48 us` | **12.90** | 6.45 | 12.57 | **0.12%** | `807.40x` | `5,376,424 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `5131.82 us` | **13.16** | 6.58 | 12.87 | **0.25%** | `395.84x` | `5,376,424 B` |
| `192,000 Hz` | 1 | 512 | `float32` | `5272.24 us` | **9.05** | 9.05 | 8.34 | **0.17%** | `575.70x` | `5,376,424 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `5317.75 us` | **13.55** | 6.78 | 13.08 | **0.26%** | `384.27x` | `5,376,424 B` |
| `48,000 Hz` | 2 | 64 | `float32` | `410.85 us` | **13.12** | 6.56 | 12.64 | **0.06%** | `1587.80x` | `5,376,424 B` |
| `192,000 Hz` | 2 | 64 | `float32` | `377.37 us` | **13.11** | 6.56 | 12.74 | **0.25%** | `397.18x` | `5,376,424 B` |
| `48,000 Hz` | 2 | 512 | `float32` | `398.85 us` | **12.55** | 6.28 | 12.43 | **0.06%** | `1660.01x` | `5,376,424 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `401.37 us` | **15.01** | 7.51 | 12.60 | **0.29%** | `346.88x` | `5,376,424 B` |
| `48,000 Hz` | 2 | 4096 | `float32` | `404.56 us` | **13.02** | 6.51 | 12.43 | **0.06%** | `1599.99x` | `5,376,424 B` |
| `192,000 Hz` | 2 | 4096 | `float32` | `466.49 us` | **16.20** | 8.10 | 13.04 | **0.31%** | `321.47x` | `5,376,424 B` |
| `192,000 Hz` | 2 | 512 | `float64` | `460.23 us` | **13.57** | 6.79 | 12.77 | **0.26%** | `383.74x` | `5,376,424 B` |

---

## 3. Dedicated `getResult()` Latency & Multi-Instance Benchmarks

Measured over 100 trials across various programme durations and instance counts ($1$, $16$, and $65$ instances):

| Programme Length | Gating Mode & Blocks | Instances | Mean ($\mu\text{s}$) | Median ($\mu\text{s}$) | 95th Percentile ($\mu\text{s}$) | Max ($\mu\text{s}$) |
|:---|:---|---:|---:|---:|---:|---:|
| **$0.5\text{ seconds}$** | Exact ($2$ blocks) | **1** | 0.12 | 0.09 | 0.14 | 1.76 |
| **$0.5\text{ seconds}$** | Exact ($2$ blocks) | **16** | 0.78 | 0.62 | 0.68 | 9.34 |
| **$0.5\text{ seconds}$** | Exact ($2$ blocks) | **65** | 2.98 | 2.39 | 3.96 | 29.07 |
| **$1\text{ minute}$** | Exact ($597$ blocks) | **1** | 0.66 | 0.64 | 0.65 | 2.20 |
| **$1\text{ minute}$** | Exact ($597$ blocks) | **16** | 10.94 | 9.77 | 10.45 | 104.97 |
| **$1\text{ minute}$** | Exact ($597$ blocks) | **65** | 51.34 | 50.17 | 82.32 | 187.85 |
| **$10\text{ minutes}$** | Exact ($5,997$ blocks) | **1** | 5.91 | 5.88 | 5.95 | 7.59 |
| **$10\text{ minutes}$** | Exact ($5,997$ blocks) | **16** | 112.85 | 95.53 | 162.21 | 573.38 |
| **$10\text{ minutes}$** | Exact ($5,997$ blocks) | **65** | 404.86 | 388.25 | 468.86 | 800.21 |
| **$2\text{ hours}$** | Exact ($71,997$ blocks) | **1** | 78.67 | 71.46 | 101.16 | 142.11 |
| **$2\text{ hours}$** | Exact ($71,997$ blocks) | **16** | 1221.70 | 1144.50 | 1451.72 | 1559.96 |
| **$2\text{ hours}$** | Exact ($71,997$ blocks) | **65** | 5321.88 | 5172.43 | 6185.19 | 8157.02 |
| **Continuous** | Fallback ($200\text{k}$ bins unified) | **1** | 10.17 | 9.81 | 13.48 | 20.45 |
| **Continuous** | Fallback ($200\text{k}$ bins unified) | **16** | 202.36 | 173.23 | 388.05 | 625.11 |
| **Continuous** | Fallback ($200\text{k}$ bins unified) | **65** | 955.29 | 927.16 | 1256.92 | 1566.21 |

### Analysis of `getResult()` Execution Behavior
1. **Zero Real-Time Audio Callback Impact:** `getResult()` is designed to execute strictly on the worker/UI thread under `dspMutex_`. It is never called inside `tapAudioFloat()` or JUCE `processBlock()`.
2. **Exact Mode Complexity:** Linear scan over $N$ doubles in cache. At 2 hours ($72,000$ doubles = $576\text{ KB}$), 1 instance executes in $\approx 71.5\text{ }\mu\text{s}$ (median). For 65 instances (64 tracks + 1 master), total execution time is $\approx 5.17\text{ ms}$ (median) / $\approx 5.32\text{ ms}$ (mean).
3. **Fallback Mode Complexity:** Scan over occupied bins in the unified 200,000-bin histogram. 1 instance executes in $\approx 9.8\text{ }\mu\text{s}$ (median), and 65 instances execute in $\approx 0.93\text{ ms}$ (median).

---

## 4. Exact Quantified Memory Footprint

Measured via `IntegratedLoudness::memoryFootprintBytes()`: **`5,376,424 B` (`~5.13 MiB`)** per instance with default `maxExactBlocks = 72,000`:

| Component | Sizing | Exact Bytes | Lifetime / Allocation Timing |
|:---|---:|---:|:---|
| `exactBlocks_` (`72,000` `double`s, `2.0 h` exact storage) | `72,000 * 8 B` | `576,000 B` | Preallocated once in `prepare()` |
| `bins_` (`200,000` `HistogramBin` structs, `[-70.0, +130.0] LUFS` @ 1 milli-LU) | `200,000 * 24 B` | `4,800,000 B` | Preallocated once in `prepare()` |
| `sizeof(IntegratedLoudness)` (DF2T states, 4-slot ring, scalars) | fixed struct | `424 B` | Inline class storage |
| **Total per instance** | — | **`5,376,424 B`** | **`0 B` allocated in `processBlock()` / `getResult()`** |

- **Multi-Instance Scaling (`16 Instances`):**
  $$16 \times 5,376,424\text{ B} = 86,022,784\text{ B} \quad (\approx 82.04\text{ MiB})$$
- **Multi-Instance Scaling (`65 Instances = 64 TRACK + 1 MASTER`):**
  $$65 \times 5,376,424\text{ B} = 349,467,560\text{ B} \quad (\approx 333.28\text{ MiB})$$
  This remains strictly within the Phase 0.4.1 REV 3.10 buffer model ceiling ($360\text{ MiB}$).
- **Audio Callback Footprint Added:** **`0 B`** (zero allocations in audio thread, worker thread, or UI thread).

---

## 5. Apple Silicon M1 Pro Analytical Translation & Projections

1. **CPU Execution Throughput:** On Apple Silicon M1 Pro (Apple Firestorm / Icestorm cores, arm64), hardware L1 D-cache is 128 KB per core and L2 cache is 12 MB shared. Direct Form II Transposed biquads compile cleanly to NEON scalar double instructions (`fmla.2d` / `fadd.2d`). Processing time is expected to remain $\le 10\text{ ns/frame}$ per instance.
2. **`getResult()` L2 Cache Fit:** A 2-hour exact buffer ($576\text{ KB}$) easily fits inside the M1 Pro L2 cache ($12\text{ MB}$), ensuring high-bandwidth memory traversal during gating scans.
3. **Mandatory Native Validation:** Actual Instruments traces (`Time Profiler` and `Allocations` instruments) on Apple Silicon running Logic Pro 11 must be gathered when native Mac hardware is provisioned.
