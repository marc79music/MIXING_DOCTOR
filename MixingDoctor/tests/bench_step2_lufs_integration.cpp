#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numbers>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

std::size_t readCurrentRssKb() {
    std::ifstream ifs("/proc/self/status");
    std::string key;
    while (ifs >> key) {
        if (key == "VmRSS:") {
            std::size_t kb = 0;
            ifs >> kb;
            return kb;
        }
    }
    return 0;
}

void generateTone(double sampleRate,
                  std::size_t totalFrames,
                  std::vector<float>& fL,
                  std::vector<float>& fR,
                  std::vector<double>& dL,
                  std::vector<double>& dR) {
    fL.resize(totalFrames);
    fR.resize(totalFrames);
    dL.resize(totalFrames);
    dR.resize(totalFrames);
    for (std::size_t i = 0; i < totalFrames; ++i) {
        const double s = 0.25 * std::sin(2.0 * std::numbers::pi * 997.0 * static_cast<double>(i) / sampleRate);
        fL[i] = static_cast<float>(s);
        fR[i] = static_cast<float>(s * 0.9);
        dL[i] = s;
        dR[i] = s * 0.9;
    }
}

void benchCallbackOverhead(double sampleRate, std::size_t blockSize) {
    const double streamSec = 4.0;
    const std::size_t totalFrames = static_cast<std::size_t>(std::llround(sampleRate * streamSec));
    const std::size_t numBlocks = totalFrames / blockSize;

    std::vector<float> fL, fR;
    std::vector<double> dL, dR;
    generateTone(sampleRate, blockSize, fL, fR, dL, dR);

    const float* fPtrs[2] = {fL.data(), fR.data()};
    const double* dPtrs[2] = {dL.data(), dR.data()};
    md::PlayheadSnapshot ph{};
    ph.isPlaying = true;
    ph.dawTimeValid = true;
    ph.bpm = 120.0;

    // 1. Unprepared baseline
    md::TrackRuntime baselineRt;
    const auto tB0 = Clock::now();
    for (std::size_t b = 0; b < numBlocks; ++b) {
        ph.dawTimeSec = static_cast<double>(b * blockSize) / sampleRate;
        baselineRt.tapAudioFloat(fPtrs, 2, blockSize, ph, false);
    }
    const auto tB1 = Clock::now();
    const double baselineNsPerCall =
        std::chrono::duration<double, std::nano>(tB1 - tB0).count() / static_cast<double>(numBlocks);

    // 2. Prepared float callback (with draining between passes to avoid artificial saturation)
    md::TrackRuntime activeRt;
    activeRt.prepare(sampleRate, 2, blockSize);
    const std::size_t drainInterval =
        std::max<std::size_t>(1u, static_cast<std::size_t>(sampleRate / static_cast<double>(blockSize)));
    double activeFloatNs = 0.0;
    std::size_t floatCalls = 0;
    for (std::size_t b = 0; b < numBlocks; ++b) {
        ph.dawTimeSec = static_cast<double>(b * blockSize) / sampleRate;
        const auto t0 = Clock::now();
        activeRt.tapAudioFloat(fPtrs, 2, blockSize, ph, false);
        const auto t1 = Clock::now();
        activeFloatNs += std::chrono::duration<double, std::nano>(t1 - t0).count();
        ++floatCalls;
        if ((b + 1) % drainInterval == 0) {
            (void)activeRt.snapshot();
        }
    }
    const double meanFloatNsPerCall = activeFloatNs / static_cast<double>(floatCalls);

    // 3. Prepared double callback
    activeRt.resetLoudnessMeasurement();
    double activeDoubleNs = 0.0;
    std::size_t doubleCalls = 0;
    for (std::size_t b = 0; b < numBlocks; ++b) {
        ph.dawTimeSec = static_cast<double>(b * blockSize) / sampleRate;
        const auto t0 = Clock::now();
        activeRt.tapAudioDouble(dPtrs, 2, blockSize, ph, false);
        const auto t1 = Clock::now();
        activeDoubleNs += std::chrono::duration<double, std::nano>(t1 - t0).count();
        ++doubleCalls;
        if ((b + 1) % drainInterval == 0) {
            (void)activeRt.snapshot();
        }
    }
    const double meanDoubleNsPerCall = activeDoubleNs / static_cast<double>(doubleCalls);
    activeRt.release();

    const double budgetUs = (static_cast<double>(blockSize) / sampleRate) * 1e6;
    std::cout << std::fixed << std::setprecision(2)
              << "CB | SR=" << static_cast<int>(sampleRate) << " blk=" << std::setw(4) << blockSize
              << " (budget=" << std::setw(6) << budgetUs << " us)"
              << " | baseline=" << std::setw(6) << baselineNsPerCall << " ns"
              << " | float=" << std::setw(7) << meanFloatNsPerCall << " ns/call"
              << " (" << std::setw(4) << (meanFloatNsPerCall / 1000.0) / budgetUs * 100.0 << "% blk)"
              << " | double=" << std::setw(7) << meanDoubleNsPerCall << " ns/call\n";
}

void benchWorkerDrainAndQueue(double sampleRate) {
    const double streamSec = 5.0;
    const std::size_t blockSize = 512;
    const std::size_t totalFrames = static_cast<std::size_t>(std::llround(sampleRate * streamSec));

    std::vector<float> fL, fR;
    std::vector<double> dL, dR;
    generateTone(sampleRate, blockSize, fL, fR, dL, dR);
    const float* fPtrs[2] = {fL.data(), fR.data()};

    md::MasterRuntime rt;
    rt.prepare(sampleRate, 2, blockSize);

    double totalWorkerSec = 0.0;
    std::size_t peakOcc = 0;
    std::size_t framesFed = 0;
    const std::size_t chunkBlocks = 16; // ~8192 frames per drain tick (~85-170 ms batch)
    md::PlayheadSnapshot ph{};
    ph.isPlaying = true;
    ph.dawTimeValid = true;
    while (framesFed < totalFrames) {
        for (std::size_t c = 0; c < chunkBlocks && framesFed < totalFrames; ++c) {
            ph.dawTimeSec = static_cast<double>(framesFed) / sampleRate;
            rt.tapAudioFloat(fPtrs, 2, blockSize, ph, false);
            framesFed += blockSize;
        }
        const auto t0 = Clock::now();
        const auto snap = rt.snapshot();
        const auto t1 = Clock::now();
        totalWorkerSec += std::chrono::duration<double>(t1 - t0).count();
        peakOcc = std::max(peakOcc, snap.loudness.queueMaxOccupancyFrames);
    }
    const auto finalSnap = rt.snapshot();
    const double cpuPct = (totalWorkerSec / streamSec) * 100.0;
    const double xRt = streamSec / totalWorkerSec;
    rt.release();

    std::cout << std::fixed << std::setprecision(2)
              << "WORKER | SR=" << static_cast<int>(sampleRate)
              << " | LUFS=" << finalSnap.loudness.integratedLufs
              << " | workerCpu=" << cpuPct << "% (" << xRt << "x RT)"
              << " | peakQueue=" << peakOcc << " frames"
              << " | drops=" << finalSnap.loudness.queueDroppedSamples << "\n";
}

void benchScalingInstances(std::size_t numTracks) {
    const std::string sockDir =
        "/tmp/md_bench_" + std::to_string(static_cast<unsigned long>(::getpid())) +
        "_" + std::to_string(numTracks);
    std::error_code ec;
    std::filesystem::remove_all(sockDir, ec);
    std::filesystem::create_directories(sockDir, ec);

    const std::size_t rssBefore = readCurrentRssKb();

    md::MasterRuntime master;
    (void)master.start(1, sockDir);
    master.prepare(48000.0, 2, 512);

    std::vector<std::unique_ptr<md::TrackRuntime>> tracks;
    tracks.reserve(numTracks);
    for (std::size_t i = 0; i < numTracks; ++i) {
        auto tr = std::make_unique<md::TrackRuntime>();
        tr->prepare(48000.0, 2, 512);
        tr->start(1, sockDir);
        tracks.push_back(std::move(tr));
    }

    const std::size_t rssAfterAlloc = readCurrentRssKb();

    std::vector<float> fL, fR;
    std::vector<double> dL, dR;
    generateTone(48000.0, 512, fL, fR, dL, dR);
    const float* fPtrs[2] = {fL.data(), fR.data()};

    // Simulate 1.0 second of 48 kHz audio pushed sequentially across all tracks + master
    const std::size_t blocksPerSec = 48000u / 512u; // ~93 callbacks
    md::PlayheadSnapshot ph{};
    ph.isPlaying = true;
    ph.dawTimeValid = true;

    const auto t0 = Clock::now();
    for (std::size_t b = 0; b < blocksPerSec; ++b) {
        ph.dawTimeSec = static_cast<double>(b * 512u) / 48000.0;
        for (auto& tr : tracks) {
            tr->tapAudioFloat(fPtrs, 2, 512, ph, false);
        }
        master.tapAudioFloat(fPtrs, 2, 512, ph, false);
    }
    const auto t1 = Clock::now();
    const double cbSec = std::chrono::duration<double>(t1 - t0).count();

    // Poll until workers finish draining
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const std::size_t rssPeak = readCurrentRssKb();
    const auto masterSnap = master.snapshot();

    for (auto& tr : tracks) {
        tr->release();
        tr->stop();
    }
    master.release();
    master.stop();
    std::filesystem::remove_all(sockDir, ec);

    const std::size_t rssDelta = (rssAfterAlloc >= rssBefore) ? (rssAfterAlloc - rssBefore) : 0;
    std::cout << std::fixed << std::setprecision(2)
              << "SCALE | tracks=" << std::setw(2) << numTracks << " + 1 MASTER"
              << " | 1s-audio tap time=" << (cbSec * 1000.0) << " ms (" << (cbSec * 100.0) << "% 1-core)"
              << " | deltaRSS=" << (static_cast<double>(rssDelta) / 1024.0) << " MiB"
              << " | peakRSS=" << (static_cast<double>(rssPeak) / 1024.0) << " MiB"
              << " | masterLUFS=" << masterSnap.loudness.integratedLufs << "\n";
}

} // namespace

int main() {
    std::cout << "=== MixingDoctor Step 2 LUFS-I Runtime Benchmarks ===\n";
    benchCallbackOverhead(48000.0, 64);
    benchCallbackOverhead(48000.0, 512);
    benchCallbackOverhead(96000.0, 128);
    benchCallbackOverhead(96000.0, 512);

    std::cout << "\n";
    benchWorkerDrainAndQueue(48000.0);
    benchWorkerDrainAndQueue(96000.0);

    std::cout << "\n";
    benchScalingInstances(1);
    benchScalingInstances(16);
    benchScalingInstances(32);
    benchScalingInstances(64);
    return 0;
}
