#include "dsp/IntegratedLoudness.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

template <typename SampleT>
void runBenchmarkCase(double sampleRate,
                      std::size_t channels,
                      std::size_t blockSize,
                      double streamSeconds,
                      int iterations) {
    using md::dsp::IntegratedLoudness;

    const std::size_t totalFrames = static_cast<std::size_t>(std::llround(sampleRate * streamSeconds));
    std::vector<SampleT> ch0(totalFrames);
    std::vector<SampleT> ch1(channels > 1 ? totalFrames : 1);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const double s = 0.25 * std::sin(2.0 * std::numbers::pi * 997.0 * t);
        ch0[i] = static_cast<SampleT>(s);
        if (channels > 1) {
            ch1[i] = static_cast<SampleT>(s * 0.9);
        }
    }

    IntegratedLoudness engine;
    const auto tAllocStart = Clock::now();
    const bool ok = engine.prepare(sampleRate, channels);
    const auto tAllocEnd = Clock::now();
    if (!ok) {
        std::cerr << "prepare() failed\n";
        return;
    }
    const double prepareUs =
        std::chrono::duration<double, std::micro>(tAllocEnd - tAllocStart).count();

    // Warm-up pass
    {
        std::size_t pos = 0;
        while (pos < totalFrames) {
            const std::size_t n = std::min(blockSize, totalFrames - pos);
            const SampleT* ptrs[2] = {ch0.data() + pos, (channels > 1) ? (ch1.data() + pos) : nullptr};
            engine.processBlock(ptrs, n, channels);
            pos += n;
        }
    }

    double bestNsPerSample = 1e18;
    double sumDspSec = 0.0;
    volatile double sinkLufs = 0.0;

    for (int it = 0; it < iterations; ++it) {
        engine.reset();
        const auto t0 = Clock::now();
        std::size_t pos = 0;
        while (pos < totalFrames) {
            const std::size_t n = std::min(blockSize, totalFrames - pos);
            const SampleT* ptrs[2] = {ch0.data() + pos, (channels > 1) ? (ch1.data() + pos) : nullptr};
            engine.processBlock(ptrs, n, channels);
            pos += n;
        }
        const auto t1 = Clock::now();
        sinkLufs = engine.getIntegratedLoudness();

        const double sec = std::chrono::duration<double>(t1 - t0).count();
        sumDspSec += sec;
        const double nsPerFrame = (sec * 1e9) / static_cast<double>(totalFrames);
        if (nsPerFrame < bestNsPerSample) {
            bestNsPerSample = nsPerFrame;
        }
    }
    (void)sinkLufs;

    const double meanSec = sumDspSec / static_cast<double>(iterations);
    const double meanNsPerFrame = (meanSec * 1e9) / static_cast<double>(totalFrames);
    const double nsPerChannelSample = meanNsPerFrame / static_cast<double>(channels);

    // Measure bare while-loop chunking harness overhead without DSP work
    volatile const SampleT* harnessSink = nullptr;
    const auto tH0 = Clock::now();
    for (int it = 0; it < iterations; ++it) {
        std::size_t pos = 0;
        while (pos < totalFrames) {
            const std::size_t n = std::min(blockSize, totalFrames - pos);
            harnessSink = ch0.data() + pos;
            pos += n;
        }
    }
    const auto tH1 = Clock::now();
    (void)harnessSink;
    const double harnessMeanSec =
        std::chrono::duration<double>(tH1 - tH0).count() / static_cast<double>(iterations);
    const double harnessNsPerFrame = (harnessMeanSec * 1e9) / static_cast<double>(totalFrames);

    const double cpuPctSingleCore = (meanSec / streamSeconds) * 100.0;
    const double xRealtime = streamSeconds / meanSec;
    const std::size_t footprintBytes = engine.memoryFootprintBytes();

    const char* typeLabel = (sizeof(SampleT) == 4) ? "float32" : "float64";
    std::cout << std::fixed << std::setprecision(2)
              << "SR=" << std::setw(6) << static_cast<int>(sampleRate) << " Hz"
              << " | ch=" << channels
              << " | blk=" << std::setw(4) << blockSize
              << " | " << typeLabel
              << " | prepare=" << std::setw(7) << prepareUs << " us"
              << " | mean=" << std::setw(6) << meanNsPerFrame << " ns/frame"
              << " (" << std::setw(5) << nsPerChannelSample << " ns/ch-sample"
              << ", best=" << std::setw(5) << bestNsPerSample
              << ", harness=" << std::setw(4) << harnessNsPerFrame << ")"
              << " | 1-core=" << std::setw(5) << cpuPctSingleCore << "%"
              << " (" << std::setw(7) << xRealtime << "x RT)"
              << " | mem=" << footprintBytes << " B\n";
}

} // namespace

int main() {
    std::cout << "=== MIXING DOCTOR IntegratedLoudness Benchmark (Step 1) ===\n";
    std::cout << "Note: Host CPU measurements reflect execution hardware only (NOT Apple M1 Pro).\n\n";

    constexpr double kStreamSec = 10.0;
    constexpr int kIterations = 5;

    for (const double sr : {48000.0, 96000.0, 192000.0}) {
        runBenchmarkCase<float>(sr, 2, 512, kStreamSec, kIterations);
    }
    std::cout << "\n--- Mono vs Stereo @ 192 kHz (512 blk, float32) ---\n";
    runBenchmarkCase<float>(192000.0, 1, 512, kStreamSec, kIterations);
    runBenchmarkCase<float>(192000.0, 2, 512, kStreamSec, kIterations);

    std::cout << "\n--- Callback sizes @ 48 kHz & 192 kHz (Stereo, float32) ---\n";
    for (const std::size_t blk : {std::size_t{64}, std::size_t{512}, std::size_t{4096}}) {
        runBenchmarkCase<float>(48000.0, 2, blk, kStreamSec, kIterations);
        runBenchmarkCase<float>(192000.0, 2, blk, kStreamSec, kIterations);
    }

    std::cout << "\n--- float64 vs float32 @ 192 kHz (Stereo, 512 blk) ---\n";
    runBenchmarkCase<double>(192000.0, 2, 512, kStreamSec, kIterations);

    return 0;
}
