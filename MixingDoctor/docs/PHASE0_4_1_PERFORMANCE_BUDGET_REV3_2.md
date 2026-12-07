# MIXING DOCTOR — PHASE 0.4.1 PERFORMANCE & MEMORY BUDGET (REV 3.2)

- **Document ID:** `MD-PHASE-0.4.1-PERF-REV3_2`
- **Repository:** `https://github.com/marc79music/MIXING_DOCTOR` (`branch: main`)
- **Baseline Commit:** `c0a9423a8ff6865d288861754572b57a58e9fdea` (`Phase 0 Step 0.3.3 FINAL`)
- **Authorization Status:** **SPECIFICATION ONLY — ZERO IMPLEMENTATION OR BENCHMARKS EXECUTED**

### Classification Legend
- **(A) Mathematically Calculated** — Exact byte counts, operation counts, and analytical ratios.
- **(B) Theoretical Estimate** — Projected core utilization range (excluding OS/DAW overhead).
- **(C) Empirically Measured** — **NONE YET FOR PHASE 0.4.1** (All native macOS / Logic Pro 11 benchmarks await post-implementation measurement).

---

## 1. Audio Thread Budget & Real-Time Safety Check **(Verified by Baseline Source Inspection)**

Inspected baseline files: `TrackPluginProcessor.cpp`, `MasterPluginProcessor.cpp`, `MixingDoctorPluginUtils.hpp`, `TrackRuntime.cpp`, `MasterRuntime.cpp`, `SpscAudioRingBuffer.hpp`.

- **Baseline Audio-Thread Latency:** `0` samples (`setLatencySamples(0)` in both processors).
- **Proposed Phase 0.4.1 Audio-Thread Delta (`BlockDescriptor` SPSC + `pubGen`):**
  - Per `pushBlock()`: `+1` `BlockDescriptor` `40 B` sequential store + `+1` `uint64_t` `metaWriteIdx_.store(..., release)` (`< 5 ns` uncontended L1 hit).
  - Wait-free bounded producer execution (`0` retries, `0` locks, `0` heap allocs).
- **8-Item Audio-Thread Prohibition Check (Baseline Source + REV 3.2 Spec):**
  1. Heap allocations (`new`/`malloc`/`vector::resize`): **NONE**.
  2. Mutex locks (`std::mutex`/`lock_guard`): **NONE** (lock-free `audioGate_` bitmask + SPSC indices).
  3. IPC (`sendPacket`/sockets): **NONE** (worker thread only).
  4. Filesystem I/O: **NONE**.
  5. Logging (`std::cout`/file): **NONE**.
  6. Network I/O: **NONE**.
  7. AI inference: **NONE**.
  8. Unbounded loops: **NONE** (`tapAudioDouble` iterates strictly in fixed `<= 512`-frame chunks, `O(numSamples)`).

---

## 2. Preallocated Worker RAM per Stereo Instance **(A) Mathematically Calculated**

| Component | @ 44.1 / 48 kHz | @ 88.2 / 96 kHz | @ 176.4 / 192 kHz |
|---|---|---|---|
| Existing SPSC PCM Ring (`pow2`, `2 ch × 4 B`) | `1,048,576 B` (`1.0 MiB`) | `2,097,152 B` (`2.0 MiB`) | `4,194,304 B` (`4.0 MiB`) |
| **NEW SPSC `BlockDescriptor` Queue (`40 B/slot`, `4096/8192/16384` slots)** | `163,840 B` (`160 KiB`) | `327,680 B` (`320 KiB`) | `655,360 B` (`640 KiB`) |
| **NEW Playhead Callback Freshness State (`lastValidPlayhead_` + `pubGen` + `lastAudioCallbackSteadyNs_`)** | `48 B` | `48 B` | `48 B` |
| **NEW Uniform 4x True Peak (`2 ch × 24 × 8 B` `double` delay lines)** | `384 B` | `384 B` | `384 B` |
| **NEW K-Weighting (`4` biquads × `2` `double`) + `30 × 100 ms` slots** | `~1 KiB` | `~1 KiB` | `~1 KiB` |
| **NEW `I` & `LRA` `0.05 LU` Histograms (`2 × 1800 × 16 B`)** | `57,600 B` (`56.3 KiB`) | `57,600 B` (`56.3 KiB`) | `57,600 B` (`56.3 KiB`) |
| **NEW Main STFT (`2×N×4 + N×4 + N×8 + (N/2)×4` + bin maps)** | `~57,344 B` (`56 KiB`, `N=2048`) | `~114,688 B` (`112 KiB`, `N=4096`) | `~229,376 B` (`224 KiB`, `N=8192`) |
| **NEW S3 Decimated LF Bank (`2 ch × (4 LPF + 9×3 BPF)` `double` states)** | `992 B` | `992 B` | `992 B` |
| **Total NEW Phase 0.4.1 RAM / Stereo Instance** | **`~277 KiB`** | **`~493 KiB`** | **`~925 KiB`** |
| **Total NEW Phase 0.4.1 RAM Across 64 Tracks** | **`~17.3 MiB`** | **`~30.8 MiB`** | **`~57.8 MiB`** |

*(Note: Pure DSP RAM excluding the `BlockDescriptor` queue remains `~117 / ~173 / ~285 KiB` per instance; `4096`-slot static descriptor cap at all rates with identical-state coalescing is a documented alternative reducing descriptor RAM to `160 KiB` across all rates.)*

---

## 3. Exact Arithmetic Operations per Second **(A) Mathematically Calculated**

- **Uniform 4x True Peak (`OD-5`):** `48` taps × `2` ch = `96 MACs/frame`.
- **K-Weighting (`OD-6`):** `2` biquads × `5` MACs × `2` ch = `20 MACs/frame`.
- **S3 Decimated LF Bank (`OD-3`):**
  - 8th-order Anti-Aliasing LPF (`4` biquads × `5` MACs × `2` ch) = `40 MACs/frame` at full $F_s$.
  - 9 × 6th-order BPFs (`9 × 3 × 5 × 2 = 270 MACs/frame`) at $F_{s,\text{lf}} = F_s / D \in \{2756.25, 3000.0\}\text{ Hz}$.
  - **Exact Undecimated vs Decimated LF Subsystem Breakdown (`5`-MAC standard DF-II-T):**
    - `44.1 kHz (D=16)`: Undecimated `11.91M` vs Decimated `1.76M + 0.74M = 2.51M MAC/s` (**`4.75x`** reduction).
    - `48.0 kHz (D=16)`: Undecimated `12.96M` vs Decimated `1.92M + 0.81M = 2.73M MAC/s` (**`4.75x`** reduction).
    - `88.2 kHz (D=32)`: Undecimated `23.81M` vs Decimated `3.53M + 0.74M = 4.27M MAC/s` (**`5.57x`** reduction).
    - `96.0 kHz (D=32)`: Undecimated `25.92M` vs Decimated `3.84M + 0.81M = 4.65M MAC/s` (**`5.57x`** reduction).
    - `176.4 kHz (D=64)`: Undecimated `47.63M` vs Decimated `7.06M + 0.74M = 7.80M MAC/s` (**`6.11x`** reduction).
    - `192.0 kHz (D=64)`: Undecimated `51.84M` vs Decimated `7.68M + 0.81M = 8.49M MAC/s` (**`6.11x`** reduction — saving `43.35M MAC/s` per stereo track; total track DSP reduced `99.07M -> 55.72M MAC/s`, **`1.78x`** overall).
    - *(Note: Using `b1 = 0` 4-MAC BPF optimization gives `41.47M -> 8.33M MAC/s` = `4.98x` at `192 kHz`.)*
- **Main STFT (`hop = N/4`, packed real $L + iR$):** `Fs / (N/4)` FFTs/sec.

| Sample Rate (`Hz`) | Main `N_fft` | True Peak (`4x`) | K-Weight | S3 LF (`LPF + 9×BPF`) | Main STFT (Packed) | Total (1 Stereo Track) | **64 Tracks Aggregate** |
|---|---|---|---|---|---|---|---|
| `44,100` | `2048` | `4.23M` | `0.88M` | `1.76M + 0.74M = 2.50M` | `4.85M` | **`12.46M MAC/s`** | **`0.80 GMAC/s`** |
| `48,000` | `2048` | `4.61M` | `0.96M` | `1.92M + 0.81M = 2.73M` | `5.28M` | **`13.58M MAC/s`** | **`0.87 GMAC/s`** |
| `88,200` | `4096` | `8.47M` | `1.76M` | `3.53M + 0.74M = 4.27M` | `10.58M` | **`25.08M MAC/s`** | **`1.61 GMAC/s`** |
| `96,000` | `4096` | `9.22M` | `1.92M` | `3.84M + 0.81M = 4.65M` | `11.52M` | **`27.31M MAC/s`** | **`1.75 GMAC/s`** |
| `176,400` | `8192` | `16.93M` | `3.53M` | `7.06M + 0.74M = 7.80M` | `22.93M` | **`51.19M MAC/s`** | **`3.28 GMAC/s`** |
| `192,000` | `8192` | `18.43M` | `3.84M` | `7.68M + 0.81M = 8.49M` | `24.96M` | **`55.72M MAC/s`** | **`3.57 GMAC/s`** |

---

## 4. Theoretical Load **(B)** & Mandatory Native M1 Pro / Logic Pro 11 Benchmark Protocol **(C — NOT EXECUTED)**

- **Theoretical Scalar Throughput `(B)`:** On Apple Silicon M1 Pro (`~3–5 GMAC/s` scalar per P-core), 64 stereo tracks require `~18%–29%` of 1 core @ `48 kHz` (`0.87 GMAC/s`) and `~75%–120%` of 1 core equivalent (`~10%–18%` multi-core CPU) @ `192 kHz` (`3.57 GMAC/s`). Cache traffic, `log10`/`ln`, worker wakeups, and Logic Pro host overhead are NOT included.
- **Explicit Disclaimer:** **Neither 64 TRACK instances nor `192 kHz` Phase 0.4.1 DSP performance has been empirically measured yet.**
- **Mandatory Post-Implementation Native Benchmark Protocol (`NOT YET EXECUTED`):**
  1. Hardware/DAW: Apple Silicon **M1 Pro**, macOS, **Logic Pro 11**, Release `arm64` AUv2 (`aufx Mdtr MxDr` + `aufx Mdms MxDr`).
  2. Sample rates: all 6 (`44.1, 48, 88.2, 96, 176.4, 192 kHz`) at `128`, `64`, and `32`-sample host buffers.
  3. Scaling: `1`, `16`, `32`, and `64` `TRACK` instances + `1` `MASTER` instance over 60 s continuous multi-track playback with automation transitions (bypass toggles + loop wraps).
  4. Captured Telemetry: Logic Pro CPU/HD meters, `powermetrics`/Activity Monitor CPU% & RSS RAM, `droppedAudioSamples == 0`, UI responsiveness, and seqlock retry saturation counters.
