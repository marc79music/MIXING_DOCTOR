#define MD_ENABLE_ALLOC_HOOK
#include "md/MasterRuntime.hpp"
#include "md/TrackRuntime.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <numbers>
#include <random>
#include <vector>

namespace {

enum class SignalKind {
    Impulse,
    Sine,
    WhiteNoise,
    StereoUncorrelated,
    StereoOppositePolarity,
    Silence
};

template <typename SampleT>
void fillSignal(SignalKind kind,
                double sampleRate,
                std::size_t numChannels,
                std::size_t numSamples,
                std::vector<SampleT>& ch0,
                std::vector<SampleT>& ch1,
                std::mt19937& rng) {
    ch0.resize(numSamples);
    ch1.resize(numSamples);
    std::uniform_real_distribution<double> noiseDist(-1.0, 1.0);

    for (std::size_t i = 0; i < numSamples; ++i) {
        double s0 = 0.0;
        double s1 = 0.0;
        switch (kind) {
            case SignalKind::Impulse:
                s0 = (i == 0) ? 1.0 : 0.0;
                s1 = (i == 0) ? 1.0 : 0.0;
                break;
            case SignalKind::Sine: {
                const double ph = 2.0 * std::numbers::pi * 997.0 * static_cast<double>(i) / sampleRate;
                s0 = 0.75 * std::sin(ph);
                s1 = 0.75 * std::sin(ph);
                break;
            }
            case SignalKind::WhiteNoise:
                s0 = noiseDist(rng);
                s1 = noiseDist(rng);
                break;
            case SignalKind::StereoUncorrelated: {
                const double ph0 = 2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) / sampleRate;
                const double ph1 = 2.0 * std::numbers::pi * 1320.0 * static_cast<double>(i) / sampleRate;
                s0 = 0.6 * std::sin(ph0);
                s1 = 0.4 * std::cos(ph1);
                break;
            }
            case SignalKind::StereoOppositePolarity: {
                const double ph = 2.0 * std::numbers::pi * 523.25 * static_cast<double>(i) / sampleRate;
                s0 = 0.8 * std::sin(ph);
                s1 = -s0;
                break;
            }
            case SignalKind::Silence:
                s0 = 0.0;
                // Include IEEE negative zero to confirm bit-exact preservation
                s1 = (i % 2 == 0) ? 0.0 : -0.0;
                break;
        }
        ch0[i] = static_cast<SampleT>(s0);
        ch1[i] = static_cast<SampleT>(numChannels > 1 ? s1 : s0);
    }
}

template <typename SampleT>
bool buffersBitIdentical(const std::vector<SampleT>& ref, const std::vector<SampleT>& actual) noexcept {
    if (ref.size() != actual.size()) {
        return false;
    }
    if (ref.empty()) {
        return true;
    }
    return std::memcmp(ref.data(), actual.data(), ref.size() * sizeof(SampleT)) == 0;
}

template <typename RuntimeT>
void verifyRuntimePassThrough(RuntimeT& rt, const char* label) {
    const std::array<double, 5> sampleRates{44100.0, 48000.0, 88200.0, 96000.0, 192000.0};
    const std::array<std::size_t, 12> bufferSizes{1, 16, 32, 37, 64, 128, 193, 256, 512, 1024, 2048, 4096};
    const std::array<SignalKind, 6> signals{
        SignalKind::Impulse,
        SignalKind::Sine,
        SignalKind::WhiteNoise,
        SignalKind::StereoUncorrelated,
        SignalKind::StereoOppositePolarity,
        SignalKind::Silence};

    std::mt19937 rng(0x5A17C0DEu);
    std::size_t totalCases = 0;

    // Also test unprepared call safety (zero allocs, bit-identical)
    {
        std::vector<float> buf0{0.25f, -0.5f, 1.0f, -0.0f};
        std::vector<float> ref0 = buf0;
        const float* ptrs[1] = {buf0.data()};
        md::PlayheadSnapshot ph{};
        {
            md::test::AllocationGuard guard;
            rt.tapAudioFloat(ptrs, 1, buf0.size(), ph, false);
            MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
        }
        MD_EXPECT_TRUE(buffersBitIdentical(ref0, buf0));
    }

    for (const double sr : sampleRates) {
        for (const std::size_t numCh : {std::size_t{1}, std::size_t{2}}) {
            rt.prepare(sr, numCh, 4096);

            for (const std::size_t blk : bufferSizes) {
                for (const SignalKind sig : signals) {
                    if (numCh == 1 && (sig == SignalKind::StereoUncorrelated ||
                                       sig == SignalKind::StereoOppositePolarity)) {
                        continue;
                    }

                    // 32-bit float verification (active & bypassed)
                    {
                        std::vector<float> ch0, ch1;
                        fillSignal(sig, sr, numCh, blk, ch0, ch1, rng);
                        const std::vector<float> ref0 = ch0;
                        const std::vector<float> ref1 = ch1;

                        const float* ptrs[2] = {ch0.data(), (numCh > 1) ? ch1.data() : nullptr};
                        md::PlayheadSnapshot ph{};
                        ph.dawTimeSec = 1.25;
                        ph.bpm = 120.0;
                        ph.isPlaying = true;
                        ph.dawTimeValid = true;

                        {
                            md::test::AllocationGuard guard;
                            rt.tapAudioFloat(ptrs, numCh, blk, ph, false);
                            rt.tapAudioFloat(ptrs, numCh, blk, ph, true);
                            MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
                        }

                        MD_EXPECT_TRUE(buffersBitIdentical(ref0, ch0));
                        if (numCh > 1) {
                            MD_EXPECT_TRUE(buffersBitIdentical(ref1, ch1));
                        }
                    }

                    // 64-bit double verification (active & bypassed)
                    {
                        std::vector<double> ch0, ch1;
                        fillSignal(sig, sr, numCh, blk, ch0, ch1, rng);
                        const std::vector<double> ref0 = ch0;
                        const std::vector<double> ref1 = ch1;

                        const double* ptrs[2] = {ch0.data(), (numCh > 1) ? ch1.data() : nullptr};
                        md::PlayheadSnapshot ph{};
                        ph.dawTimeSec = 2.5;
                        ph.bpm = 128.0;
                        ph.isPlaying = true;
                        ph.dawTimeValid = true;

                        {
                            md::test::AllocationGuard guard;
                            rt.tapAudioDouble(ptrs, numCh, blk, ph, false);
                            rt.tapAudioDouble(ptrs, numCh, blk, ph, true);
                            MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
                        }

                        MD_EXPECT_TRUE(buffersBitIdentical(ref0, ch0));
                        if (numCh > 1) {
                            MD_EXPECT_TRUE(buffersBitIdentical(ref1, ch1));
                        }
                    }

                    ++totalCases;
                }
            }

            rt.release();
        }
    }

    std::cout << "[PASS] " << label << " bit-transparent pass-through verified across "
              << totalCases << " (SR x Ch x BufferSize x Signal x Float/Double) combinations (0 allocs)\n";
}

} // namespace

int main() {
    md::TrackRuntime track;
    verifyRuntimePassThrough(track, "TrackRuntime");

    md::MasterRuntime master;
    verifyRuntimePassThrough(master, "MasterRuntime");

    return (md::test::gFailures == 0) ? 0 : 1;
}
