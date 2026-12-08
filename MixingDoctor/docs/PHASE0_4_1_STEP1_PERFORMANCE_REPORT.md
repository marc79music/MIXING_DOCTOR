# MIXING DOCTOR — PHASE 0.4.1 STEP 1: PERFORMANCE & MEMORY REPORT

- **Document ID:** `MD-PHASE-0.4.1-STEP1-PERF-REPORT`
- **Benchmark Source:** `MixingDoctor/tests/bench_integrated_loudness.cpp`

---

## 1. Execution Hardware Disclosure

- **Measured Hardware:** Linux x86_64 container (`4.19.0-gvisor`), AuthenticAMD Family 25 Model 1 (`3057.283 MHz`, `2` vCPUs, `8192 KB` cache), compiled with `g++ 12.2.0 -std=c++20 -O2`.
- **Important Hardware Disclaimer:** These results are **NOT** Apple M1 Pro / arm64 measurements and are **NOT** extrapolated to claim Apple Silicon or Logic Pro 11 real-time thread performance. Apple Silicon profiling with Xcode Instruments must be executed directly on the target Mac in a later hardware verification step.

---

## 2. Isolated DSP Benchmark Results (`10.0 s` Streams, `5` Iterations Each)

All runs pre-generate audio outside the timed region, isolate initial `prepare()` allocation time, measure bare `while`-loop chunking overhead (`harness = 0.00 ns/frame`), and assign DSP output to a `volatile` sink.

| Sample Rate | Ch | Block Size | Format | `prepare()` Time | Mean DSP Time (`ns/frame`) | Per-Channel (`ns/ch-sample`) | Best (`ns/frame`) | Host 1-Core CPU | Throughput (`x RT`) |
|:---|---:|---:|:---|---:|---:|---:|---:|---:|---:|
| `48,000 Hz` | 2 | 512 | `float32` | `818.00 us` *(cold)* | **14.19** | 7.09 | 13.78 | **0.07%** | `1468.26x` |
| `96,000 Hz` | 2 | 512 | `float32` | `703.72 us` *(cold)* | **14.97** | 7.49 | 13.14 | **0.14%** | `695.82x` |
| `192,000 Hz` | 2 | 512 | `float32` | `60.45 us` *(warm)* | **13.68** | 6.84 | 13.07 | **0.26%** | `380.75x` |
| `192,000 Hz` | 1 | 512 | `float32` | `853.01 us` | **8.93** | 8.93 | 8.51 | **0.17%** | `583.55x` |
| `192,000 Hz` | 2 | 512 | `float32` | `874.69 us` | **13.61** | 6.81 | 12.90 | **0.26%** | `382.66x` |
| `48,000 Hz` | 2 | 64 | `float32` | `66.60 us` | **12.99** | 6.50 | 12.62 | **0.06%** | `1603.78x` |
| `192,000 Hz` | 2 | 64 | `float32` | `61.42 us` | **13.15** | 6.58 | 12.76 | **0.25%** | `395.96x` |
| `48,000 Hz` | 2 | 4096 | `float32` | `54.30 us` | **14.74** | 7.37 | 13.74 | **0.07%** | `1413.64x` |
| `192,000 Hz` | 2 | 4096 | `float32` | `54.83 us` | **13.03** | 6.52 | 12.64 | **0.25%** | `399.60x` |
| `192,000 Hz` | 2 | 512 | `float64` | `62.00 us` | **13.24** | 6.62 | 13.06 | **0.25%** | `393.51x` |

### Observations
- Processing cost scales linearly with sample rate and stays invariant (`~13–15 ns/stereo-frame`, `~6.5–7.5 ns/channel-sample`) across `64`, `512`, and `4096`-sample callbacks, both `float32` and `float64`.
- Even at `192 kHz` Stereo on this container CPU, a single `IntegratedLoudness` instance consumes `~0.26%` of one logical core (`~380x` faster than real time).

---

## 3. Exact Quantified Memory Footprint

Measured via `IntegratedLoudness::memoryFootprintBytes()`: **`768,432 B` (`~750.4 KiB` / `0.733 MiB`)** per instance with default `maxExactBlocks = 72,000`:

| Component | Sizing | Exact Bytes | Lifetime / Allocation Timing |
|:---|---:|---:|:---|
| `exactBlocks_` (`72,000` `double`s, `2.0 h` exact storage) | `72,000 * 8 B` | `576,000 B` | Preallocated once in `prepare()` |
| `histEnergySum_` (`12,000` `double` bins @ `0.01 LU`) | `12,000 * 8 B` | `96,000 B` | Preallocated once in `prepare()` |
| `histCount_` (`12,000` `uint64_t` bins) | `12,000 * 8 B` | `96,000 B` | Preallocated once in `prepare()` |
| `sizeof(IntegratedLoudness)` (DF2T states, 4-slot ring, scalars) | fixed struct | `432 B` | Inline class storage |
| **Total per instance** | — | **`768,432 B`** | **`0 B` allocated in `processBlock()`** |

- **Multi-Instance Scaling (`65 = 64 TRACK + 1 MASTER`):** `65 * 768,432 B = 49,948,080 B` (`47.63 MiB`) when configured with `2`-hour exact storage (`72,000` blocks), or configurable down via `prepare(sr, ch, maxExactBlocks)` (e.g., `maxExactBlocks = 1` reduces footprint to `192,440 B` / `187.9 KiB` per instance = `11.93 MiB` for 65 instances using the `0.01 LU` histogram).
- **Audio Callback Footprint Added:** **`0 B`** (engine executes solely on the worker thread).
