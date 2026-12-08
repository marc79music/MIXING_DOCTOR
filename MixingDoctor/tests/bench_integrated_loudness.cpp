#include "dsp/IntegratedLoudness.hpp"

#include <algorithm>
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
    double sinkLufs = 0.0;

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
    const SampleT* harnessSink = nullptr;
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

struct LatencyStats {
    double meanUs = 0.0;
    double medianUs = 0.0;
    double p95Us = 0.0;
    double maxUs = 0.0;
};

LatencyStats benchmarkGetResultGroup(std::vector<md::dsp::IntegratedLoudness>& instances, int trials) {
    std::vector<double> samples(static_cast<std::size_t>(trials));
    double sink = 0.0;

    for (int t = 0; t < trials; ++t) {
        const auto t0 = Clock::now();
        for (auto& inst : instances) {
            const auto res = inst.getResult();
            sink += res.integratedLufs;
        }
        const auto t1 = Clock::now();
        samples[static_cast<std::size_t>(t)] =
            std::chrono::duration<double, std::micro>(t1 - t0).count();
    }
    (void)sink;

    std::sort(samples.begin(), samples.end());
    double sum = 0.0;
    for (const double d : samples) {
        sum += d;
    }

    LatencyStats s;
    s.meanUs = sum / static_cast<double>(trials);
    s.medianUs = samples[static_cast<std::size_t>(trials / 2)];
    const std::size_t p95Idx = std::min(samples.size() - 1u, static_cast<std::size_t>(std::llround(trials * 0.95)));
    s.p95Us = samples[p95Idx];
    s.maxUs = samples.back();
    return s;
}

void runGetResultBenchmarks() {
    using md::dsp::IntegratedLoudness;

    std::cout << "\n================================================================================\n";
    std::cout << "=== DEDICATED getResult() LATENCY & MULTI-INSTANCE BENCHMARKS                ===\n";
    std::cout << "================================================================================\n";
    std::cout << "Evaluates getResult() computation across program durations and instance scaling.\n";
    std::cout << "Note: Executed on host Linux container (NOT Apple Silicon M1 Pro).\n";
    std::cout << "All calls execute on background worker threads under dspMutex; 0 audio callback cost.\n\n";

    // Pre-generate 1-second audio buffer of 997 Hz stereo sine (10 hops @ 48 kHz)
    constexpr double kSr = 48000.0;
    std::vector<double> block1s(48000);
    for (std::size_t i = 0; i < block1s.size(); ++i) {
        const double t = static_cast<double>(i) / kSr;
        block1s[i] = 0.1 * std::sin(2.0 * std::numbers::pi * 997.0 * t);
    }
    const double* ptrs[2] = {block1s.data(), block1s.data()};

    struct TestCase {
        const char* label;
        int secondsOfAudio;
        std::size_t maxExactBlocks;
        const char* modeLabel;
    };

    const std::vector<TestCase> testCases = {
        {"0.5 seconds", 1, 72000, "Exact (2 blocks)"},
        {"1 minute    ", 60, 72000, "Exact (597 blocks)"},
        {"10 minutes  ", 600, 72000, "Exact (5,997 blocks)"},
        {"2 hours     ", 7200, 72000, "Exact (71,997 blocks)"},
        {"Continuous  ", 7200, 1000, "Fallback (15k bins + overflow)"}
    };

    std::cout << std::left
              << std::setw(15) << "Program Length"
              << std::setw(32) << "Gating Mode & Blocks"
              << std::setw(12) << "Instances"
              << std::setw(13) << "Mean (us)"
              << std::setw(13) << "Median (us)"
              << std::setw(13) << "95th % (us)"
              << std::setw(13) << "Max (us)"
              << "\n"
              << std::string(111, '-') << "\n";

    for (const auto& tc : testCases) {
        IntegratedLoudness templateEngine;
        templateEngine.prepare(kSr, 2, tc.maxExactBlocks);

        if (tc.secondsOfAudio == 1) {
            // Exactly 0.5s = 24000 samples -> 2 blocks
            templateEngine.processBlock(ptrs, 24000, 2);
        } else {
            for (int sec = 0; sec < tc.secondsOfAudio; ++sec) {
                templateEngine.processBlock(ptrs, 48000, 2);
            }
        }

        for (const int numInstances : {1, 16, 65}) {
            std::vector<IntegratedLoudness> instanceGroup(static_cast<std::size_t>(numInstances), templateEngine);
            const LatencyStats stats = benchmarkGetResultGroup(instanceGroup, 100);

            std::cout << std::left
                      << std::setw(15) << tc.label
                      << std::setw(32) << tc.modeLabel
                      << std::setw(12) << numInstances
                      << std::fixed << std::setprecision(2)
                      << std::setw(13) << stats.meanUs
                      << std::setw(13) << stats.medianUs
                      << std::setw(13) << stats.p95Us
                      << std::setw(13) << stats.maxUs
                      << "\n";
        }
    }
}

} // namespace

int main() {
    std::cout << "=== MIXING DOCTOR IntegratedLoudness Benchmark (Step 1 Corrected) ===\n";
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

    // Dedicated getResult() benchmark
    runGetResultBenchmarks();

    return 0;
}
