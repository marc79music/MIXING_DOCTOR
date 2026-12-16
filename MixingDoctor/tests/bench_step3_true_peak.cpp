#include "dsp/TruePeak.hpp"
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

void generateStereoTone(double sampleRate,
                        std::size_t frames,
                        std::vector<float>& fL,
                        std::vector<float>& fR) {
    fL.resize(frames);
    fR.resize(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const double s =
            0.5 * std::sin(2.0 * std::numbers::pi * 12000.0 * static_cast<double>(i) / sampleRate);
        fL[i] = static_cast<float>(s);
        fR[i] = static_cast<float>(0.8 * s);
    }
}

void benchStandaloneTruePeak(double sampleRate) {
    const double streamSec = 5.0;
    const std::size_t blockSize = 512;
    const std::size_t totalFrames = static_cast<std::size_t>(std::llround(sampleRate * streamSec));
    std::vector<float> fL, fR;
    generateStereoTone(sampleRate, blockSize, fL, fR);
    const float* ptrs[2] = {fL.data(), fR.data()};

    md::dsp::TruePeak tp;
    tp.prepare(sampleRate, 2);

    const std::size_t numBlocks = totalFrames / blockSize;
    const auto t0 = Clock::now();
    for (std::size_t b = 0; b < numBlocks; ++b) {
        tp.processBlock(ptrs, blockSize, 2);
    }
    const auto t1 = Clock::now();
    const double elapsedSec = std::chrono::duration<double>(t1 - t0).count();
    const double xRt = streamSec / elapsedSec;
    const double cpuPct = (elapsedSec / streamSec) * 100.0;

    std::cout << std::fixed << std::setprecision(2)
              << "TP_ONLY | SR=" << std::setw(6) << static_cast<int>(sampleRate)
              << " | elapsed=" << (elapsedSec * 1000.0) << " ms for 5s stereo"
              << " | speed=" << xRt << "x RT (" << cpuPct << "% 1-core)"
              << " | footprint=" << tp.memoryFootprintBytes() << " B"
              << " | dBTP=" << tp.getMaxTruePeakDbtp() << "\n";
}

void benchRuntimeWorkerWithLufsAndTruePeak(double sampleRate) {
    const double streamSec = 5.0;
    const std::size_t blockSize = 512;
    const std::size_t totalFrames = static_cast<std::size_t>(std::llround(sampleRate * streamSec));

    std::vector<float> fL, fR;
    generateStereoTone(sampleRate, blockSize, fL, fR);
    const float* fPtrs[2] = {fL.data(), fR.data()};

    md::MasterRuntime rt;
    rt.prepare(sampleRate, 2, blockSize);

    double totalWorkerSec = 0.0;
    std::size_t peakOcc = 0;
    std::size_t framesFed = 0;
    const std::size_t chunkBlocks = 16;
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
        peakOcc = std::max(peakOcc, snap.truePeak.queueMaxOccupancyFrames);
    }
    const auto finalSnap = rt.snapshot();
    const double cpuPct = (totalWorkerSec / streamSec) * 100.0;
    const double xRt = streamSec / totalWorkerSec;
    rt.release();

    std::cout << std::fixed << std::setprecision(2)
              << "WORKER  | SR=" << std::setw(6) << static_cast<int>(sampleRate)
              << " | LUFS=" << finalSnap.loudness.integratedLufs
              << " | dBTP=" << finalSnap.truePeak.maxTruePeakDbtp
              << " | workerCpu=" << cpuPct << "% (" << xRt << "x RT)"
              << " | peakQ=" << peakOcc
              << " | drops=" << finalSnap.truePeak.queueDroppedSamples << "\n";
}

void benchScalingInstances(std::size_t numTracks) {
    const std::string sockDir =
        "/tmp/md_bench3_" + std::to_string(static_cast<unsigned long>(::getpid())) +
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
    generateStereoTone(48000.0, 512, fL, fR);
    const float* fPtrs[2] = {fL.data(), fR.data()};

    const std::size_t blocksPerSec = 48000u / 512u;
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

    for (int waitMs = 0; waitMs < 600; waitMs += 20) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (master.snapshot().truePeak.status == md::dsp::MeasurementStatus::Valid) {
            break;
        }
    }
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
              << "SCALE   | tracks=" << std::setw(2) << numTracks << " + 1 MASTER"
              << " | 1s-tap=" << (cbSec * 1000.0) << " ms"
              << " | deltaRSS=" << (static_cast<double>(rssDelta) / 1024.0) << " MiB"
              << " | peakRSS=" << (static_cast<double>(rssPeak) / 1024.0) << " MiB"
              << " | master_dBTP=" << masterSnap.truePeak.maxTruePeakDbtp << "\n";
}

} // namespace

int main() {
    std::cout << "=== MixingDoctor Step 3 True Peak Benchmarks ===\n";
    for (double sr : {44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0}) {
        benchStandaloneTruePeak(sr);
    }
    std::cout << "\n";
    for (double sr : {48000.0, 96000.0, 192000.0}) {
        benchRuntimeWorkerWithLufsAndTruePeak(sr);
    }
    std::cout << "\n";
    benchScalingInstances(1);
    benchScalingInstances(16);
    benchScalingInstances(32);
    benchScalingInstances(64);
    return 0;
}
