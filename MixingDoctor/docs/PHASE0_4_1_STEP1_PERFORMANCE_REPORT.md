# MIXING DOCTOR — PHASE 0.4.1 STEP 1: PERFORMANCE & MEMORY REPORT (CORRECTED)

- **Document ID:** `MD-PHASE-0.4.1-STEP1-PERF-REPORT-CORRECTED`
- **Revision:** Step 1 Corrective Audit & Validation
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
| `48,000 Hz` | 2 | 512 | `float32` | `858.43 us` | **13.33** | 6.67 | 12.53 | **0.06%** | `1562.61x` | `824,680 B` |
| `96,000 Hz` | 2 | 512 | `float32` | `769.91 us` | **13.59** | 6.79 | 12.75 | **0.13%** | `766.52x` | `824,680 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `65.75 us` | **13.52** | 6.76 | 13.02 | **0.26%** | `385.33x` | `824,680 B` |
| `192,000 Hz` | 1 | 512 | `float32` | `1015.34 us` | **9.77** | 9.77 | 8.80 | **0.19%** | `532.88x` | `824,680 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `917.82 us` | **13.12** | 6.56 | 12.92 | **0.25%** | `397.10x` | `824,680 B` |
| `48,000 Hz` | 2 | 64 | `float32` | `64.92 us` | **14.36** | 7.18 | 13.47 | **0.07%** | `1451.03x` | `824,680 B` |
| `192,000 Hz` | 2 | 64 | `float32` | `87.81 us` | **13.86** | 6.93 | 13.38 | **0.27%** | `375.77x` | `824,680 B` |
| `48,000 Hz` | 2 | 512 | `float32` | `60.16 us` | **12.99** | 6.49 | 12.46 | **0.06%** | `1603.97x` | `824,680 B` |
| `192,000 Hz` | 2 | 512 | `float32` | `70.81 us` | **13.15** | 6.57 | 12.69 | **0.25%** | `396.18x` | `824,680 B` |
| `48,000 Hz` | 2 | 4096 | `float32` | `66.09 us` | **13.08** | 6.54 | 12.44 | **0.06%** | `1592.41x` | `824,680 B` |
| `192,000 Hz` | 2 | 4096 | `float32` | `68.08 us` | **12.80** | 6.40 | 12.53 | **0.25%** | `406.89x` | `824,680 B` |
| `192,000 Hz` | 2 | 512 | `float64` | `67.48 us` | **13.10** | 6.55 | 12.41 | **0.25%** | `397.63x` | `824,680 B` |

---

## 3. Dedicated `getResult()` Latency & Multi-Instance Benchmarks

Measured over 100 trials across various programme durations and instance counts ($1$, $16$, and $65$ instances):

| Programme Length | Gating Mode & Blocks | Instances | Mean ($\mu\text{s}$) | Median ($\mu\text{s}$) | 95th Percentile ($\mu\text{s}$) | Max ($\mu\text{s}$) |
|:---|:---|---:|---:|---:|---:|---:|
| **$0.5\text{ seconds}$** | Exact ($2$ blocks) | **1** | 0.07 | 0.06 | 0.07 | 0.40 |
| **$0.5\text{ seconds}$** | Exact ($2$ blocks) | **16** | 0.63 | 0.63 | 0.63 | 1.35 |
| **$0.5\text{ seconds}$** | Exact ($2$ blocks) | **65** | 2.67 | 2.46 | 2.53 | 16.59 |
| **$1\text{ minute}$** | Exact ($597$ blocks) | **1** | 0.66 | 0.65 | 0.66 | 0.85 |
| **$1\text{ minute}$** | Exact ($597$ blocks) | **16** | 11.53 | 10.00 | 10.18 | 135.00 |
| **$1\text{ minute}$** | Exact ($597$ blocks) | **65** | 44.94 | 40.65 | 69.56 | 82.87 |
| **$10\text{ minutes}$** | Exact ($5,997$ blocks) | **1** | 6.03 | 5.90 | 6.85 | 12.10 |
| **$10\text{ minutes}$** | Exact ($5,997$ blocks) | **16** | 98.58 | 95.08 | 117.90 | 192.64 |
| **$10\text{ minutes}$** | Exact ($5,997$ blocks) | **65** | 412.67 | 392.49 | 519.58 | 548.91 |
| **$2\text{ hours}$** | Exact ($71,997$ blocks) | **1** | 83.00 | 69.95 | 125.53 | 422.29 |
| **$2\text{ hours}$** | Exact ($71,997$ blocks) | **16** | 1241.26 | 1199.73 | 1503.89 | 1936.54 |
| **$2\text{ hours}$** | Exact ($71,997$ blocks) | **65** | 5263.98 | 5190.43 | 5993.11 | 8122.18 |
| **Continuous** | Fallback ($15\text{k}$ bins + overflow) | **1** | 12.97 | 10.78 | 15.55 | 84.98 |
| **Continuous** | Fallback ($15\text{k}$ bins + overflow) | **16** | 185.40 | 175.43 | 247.95 | 389.99 |
| **Continuous** | Fallback ($15\text{k}$ bins + overflow) | **65** | 749.07 | 722.32 | 857.47 | 1008.19 |

### Analysis of `getResult()` Execution Behavior
1. **Zero Real-Time Audio Callback Impact:** `getResult()` is designed to execute strictly on the worker/UI thread under `dspMutex_`. It is never called inside `tapAudioFloat()` or JUCE `processBlock()`.
2. **Exact Mode Complexity:** Linear scan over $N$ doubles in cache. At 2 hours ($72,000$ doubles = $576\text{ KB}$), 1 instance executes in $\approx 70\text{ }\mu\text{s}$ (median). For 65 instances (64 tracks + 1 master), total execution time is $\approx 5.19\text{ ms}$ (median) / $\approx 5.26\text{ ms}$ (mean).
3. **Fallback Mode Complexity:** Fixed scan over $15,000$ bins. 1 instance executes in $\approx 10.8\text{ }\mu\text{s}$ (median), and 65 instances execute in $\approx 0.72\text{ ms}$ (median).

---

## 4. Exact Quantified Memory Footprint

Measured via `IntegratedLoudness::memoryFootprintBytes()`: **`824,680 B` (`~805.35 KiB` / `0.786 MiB`)** per instance with default `maxExactBlocks = 72,000`:

| Component | Sizing | Exact Bytes | Lifetime / Allocation Timing |
|:---|---:|---:|:---|
| `exactBlocks_` (`72,000` `double`s, `2.0 h` exact storage) | `72,000 * 8 B` | `576,000 B` | Preallocated once in `prepare()` |
| `histEnergySum_` (`15,000` `double` bins @ `0.01 LU`) | `15,000 * 8 B` | `120,000 B` | Preallocated once in `prepare()` |
| `histCount_` (`15,000` `uint64_t` bins) | `15,000 * 8 B` | `120,000 B` | Preallocated once in `prepare()` |
| `highOverflowExact_` (`1,024` `double`s for $\ge +80$ LUFS) | `1,024 * 8 B` | `8,192 B` | Preallocated once in `prepare()` |
| `sizeof(IntegratedLoudness)` (DF2T states, 4-slot ring, scalars) | fixed struct | `488 B` | Inline class storage |
| **Total per instance** | — | **`824,680 B`** | **`0 B` allocated in `processBlock()` / `getResult()`** |

- **Multi-Instance Scaling (`65 = 64 TRACK + 1 MASTER`):**
  $$65 \times 824,680\text{ B} = 53,604,200\text{ B} \quad (\approx 51.12\text{ MiB})$$
  This remains well within the Phase 0.4.1 memory budget of $< 100\text{ MiB}$ total for 65 instances.
- **Audio Callback Footprint Added:** **`0 B`** (zero allocations in audio thread, worker thread, or UI thread).

---

## 5. Apple Silicon M1 Pro Analytical Translation & Projections

1. **CPU Execution Throughput:** On Apple Silicon M1 Pro (Apple Firestorm / Icestorm cores, arm64), hardware L1 D-cache is 128 KB per core and L2 cache is 12 MB shared. Direct Form II Transposed biquads compile cleanly to NEON scalar double instructions (`fmla.2d` / `fadd.2d`). Processing time is expected to remain $\le 10\text{ ns/frame}$ per instance.
2. **`getResult()` L2 Cache Fit:** A 2-hour exact buffer ($576\text{ KB}$) easily fits inside the M1 Pro L2 cache ($12\text{ MB}$), ensuring high-bandwidth memory traversal during gating scans.
3. **Mandatory Native Validation:** Actual Instruments traces (`Time Profiler` and `Allocations` instruments) on Apple Silicon running Logic Pro 11 must be gathered when native Mac hardware is provisioned.
