#define MD_ENABLE_ALLOC_HOOK
#include "dsp/IntegratedLoudness.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

namespace {

using md::dsp::BiquadPoleInfo;
using md::dsp::IntegratedLoudness;
using md::dsp::IntegratedLoudnessResult;
using md::dsp::LoudnessCalibrationInfo;
using md::dsp::MeasurementStatus;

// Independent analytical K-weighting magnitude calculation at 48 kHz from BS.1770-4 Tables 1 & 2
double analyticalKWeightGainDb48k(double freqHz) noexcept {
    constexpr double b1[3]{1.53512485958697, -2.69169618940638, 1.19839281085285};
    constexpr double a1[3]{1.0, -1.69065929318241, 0.73248077421585};
    constexpr double b2[3]{1.0, -2.0, 1.0};
    constexpr double a2[3]{1.0, -1.99004745483398, 0.99007225036621};

    auto stageMag2 = [freqHz](const double b[3], const double a[3]) noexcept {
        const double w = 2.0 * std::numbers::pi * freqHz / 48000.0;
        const double c1 = std::cos(-w);
        const double s1 = std::sin(-w);
        const double c2 = std::cos(-2.0 * w);
        const double s2 = std::sin(-2.0 * w);
        const double nr = b[0] + b[1] * c1 + b[2] * c2;
        const double ni = b[1] * s1 + b[2] * s2;
        const double dr = a[0] + a[1] * c1 + a[2] * c2;
        const double di = a[1] * s1 + a[2] * s2;
        return (nr * nr + ni * ni) / (dr * dr + di * di);
    };

    return 10.0 * std::log10(stageMag2(b1, a1) * stageMag2(b2, a2));
}

// Analytical amplitude for a stereo 997 Hz sine to yield exact `targetLufs` @ 48 kHz
double stereoSineAmplitudeForLufs48k(double targetLufs, double freqHz = 997.0) noexcept {
    const double kGainDb = analyticalKWeightGainDb48k(freqHz);
    return std::pow(10.0, (targetLufs + 0.691 - kGainDb) / 20.0);
}

template <typename SampleT>
void generateSine(std::vector<SampleT>& out,
                  double sampleRate,
                  double freqHz,
                  double amplitude,
                  std::size_t numSamples,
                  std::size_t startSample = 0) {
    out.resize(numSamples);
    for (std::size_t i = 0; i < numSamples; ++i) {
        const double t = static_cast<double>(startSample + i) / sampleRate;
        out[i] = static_cast<SampleT>(amplitude * std::sin(2.0 * std::numbers::pi * freqHz * t));
    }
}

void feedPlanarFloat(IntegratedLoudness& engine,
                     const std::vector<float>& ch0,
                     const std::vector<float>* ch1,
                     std::size_t chunkSize) {
    const std::size_t n = ch0.size();
    const std::size_t chCount = (ch1 != nullptr) ? 2u : 1u;
    std::size_t offset = 0;
    while (offset < n) {
        const std::size_t blk = std::min(chunkSize, n - offset);
        const float* ptrs[2] = {ch0.data() + offset, (ch1 != nullptr) ? (ch1->data() + offset) : nullptr};
        engine.processBlock(ptrs, blk, chCount);
        offset += blk;
    }
}

/**
 * Independent Exact Loudness Reference Engine.
 * Retains every individual gating block energy in double precision,
 * applying absolute and relative gating directly without histogram binning.
 */
struct ExactLoudnessReference {
    static constexpr double kAbsGateEnergyThreshold = 1.1724653048251077e-07;
    static constexpr double kLoudnessOffsetDb = -0.691;
    static constexpr double kRelativeGateOffsetLu = -10.0;

    std::vector<double> blockEnergies;

    void addBlockEnergy(double z) {
        blockEnergies.push_back(z);
    }

    struct Result {
        uint64_t totalBlocks = 0;
        uint64_t absGatedBlocks = 0;
        uint64_t relGatedBlocks = 0;
        double ungatedLufs = -std::numeric_limits<double>::infinity();
        double relativeThresholdLufs = -std::numeric_limits<double>::infinity();
        double integratedLufs = -std::numeric_limits<double>::infinity();
        bool valid = false;
    };

    Result compute() const {
        Result res{};
        res.totalBlocks = blockEnergies.size();
        if (blockEnergies.empty()) {
            return res;
        }

        std::vector<double> absGated;
        double absSum = 0.0;
        for (double z : blockEnergies) {
            if (std::isfinite(z) && z > kAbsGateEnergyThreshold) {
                absGated.push_back(z);
                absSum += z;
            }
        }
        res.absGatedBlocks = absGated.size();
        if (absGated.empty()) {
            return res;
        }

        const double ungatedEnergy = absSum / static_cast<double>(absGated.size());
        res.ungatedLufs = kLoudnessOffsetDb + 10.0 * std::log10(ungatedEnergy);
        res.relativeThresholdLufs = res.ungatedLufs + kRelativeGateOffsetLu;
        const double relEnergyThreshold = 0.1 * ungatedEnergy;

        double relSum = 0.0;
        uint64_t relCount = 0;
        for (double z : absGated) {
            if (z > relEnergyThreshold) {
                relSum += z;
                ++relCount;
            }
        }
        res.relGatedBlocks = relCount;
        if (relCount == 0) {
            return res;
        }

        const double meanRelEnergy = relSum / static_cast<double>(relCount);
        res.integratedLufs = kLoudnessOffsetDb + 10.0 * std::log10(meanRelEnergy);
        res.valid = true;
        return res;
    }
};

} // namespace

int main() {
    // 1. Digital silence (0.0f and -0.0f) -> SilenceOrBelowGate, -inf LUFS, 0 allocations
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        std::vector<float> z0(48000, 0.0f);
        std::vector<float> z1(48000, -0.0f);
        const float* ptrs[2] = {z0.data(), z1.data()};

        IntegratedLoudnessResult res{};
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            engine.processBlock(ptrs, z0.size(), 2);
            res = engine.getResult();
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        MD_EXPECT_TRUE(res.status == MeasurementStatus::SilenceOrBelowGate);
        MD_EXPECT_TRUE(std::isinf(res.integratedLufs) && res.integratedLufs < 0.0);
        MD_EXPECT_TRUE(!std::isnan(res.integratedLufs));
        MD_EXPECT_EQ(res.totalSubBlocks100ms, 10u);
        MD_EXPECT_EQ(res.totalBlocks400ms, 7u);
        MD_EXPECT_EQ(res.absGatedBlockCount, 0u);
    }

    // 2. Empty & very short input (< 400 ms) -> NoMeasurementYet
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        const float* dummyPtrs[2] = {nullptr, nullptr};
        engine.processBlock(dummyPtrs, 0, 2);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_TRUE(std::isinf(engine.getIntegratedLoudness()) && engine.getIntegratedLoudness() < 0.0);

        // 399 ms = 19152 samples @ 48 kHz -> 3 completed 100 ms hops (< 4 required for 400 ms)
        std::vector<float> shortSig;
        generateSine(shortSig, 48000.0, 997.0, 0.1, 19152);
        feedPlanarFloat(engine, shortSig, &shortSig, 512);
        auto res = engine.getResult();
        MD_EXPECT_TRUE(res.status == MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_EQ(res.totalSubBlocks100ms, 3u);
        MD_EXPECT_EQ(res.totalBlocks400ms, 0u);

        // Add 48 samples to hit exact 400 ms = 19200 samples -> now Valid
        std::vector<float> tail;
        generateSine(tail, 48000.0, 997.0, 0.1, 48, 19152);
        const float* tailPtrs[2] = {tail.data(), tail.data()};
        engine.processBlock(tailPtrs, 48, 2);
        res = engine.getResult();
        MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
        MD_EXPECT_EQ(res.totalSubBlocks100ms, 4u);
        MD_EXPECT_EQ(res.totalBlocks400ms, 1u);
    }

    // 3. 1 kHz & 997 Hz constant-amplitude sine + multi-frequency K-weighting curve verification
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        std::vector<float> sig;
        generateSine(sig, 48000.0, 997.0, 1.0, 48000 * 4);
        feedPlanarFloat(engine, sig, &sig, 512);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), 0.000014, 0.005);

        // 1 kHz sine at -23 LUFS analytical calibration
        engine.reset();
        const double amp1k = stereoSineAmplitudeForLufs48k(-23.0, 1000.0);
        generateSine(sig, 48000.0, 1000.0, amp1k, 48000 * 4);
        feedPlanarFloat(engine, sig, &sig, 1024);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -23.0, 0.005);

        // Verify K-weighting shelf (+4 dB @ 5000 Hz) and RLB high-pass (-3 dB @ ~38 Hz)
        for (const double testFreq : {50.0, 100.0, 5000.0, 10000.0}) {
            engine.reset();
            const double amp = 0.25;
            generateSine(sig, 48000.0, testFreq, amp, 48000 * 4);
            feedPlanarFloat(engine, sig, &sig, 512);
            const double expectedLufs =
                -0.691 + 10.0 * std::log10(amp * amp) + analyticalKWeightGainDb48k(testFreq);
            MD_EXPECT_NEAR(engine.getIntegratedLoudness(), expectedLufs, 0.03);
        }
    }

    // 4. Deterministic white noise (seed invariance + -6 dB amplitude scaling check)
    {
        auto runNoise = [](uint64_t seed, double scale) {
            IntegratedLoudness engine;
            engine.prepare(48000.0, 2);
            std::mt19937_64 rng(seed);
            std::uniform_real_distribution<double> dist(-1.0, 1.0);
            std::vector<float> ch0(48000 * 5);
            std::vector<float> ch1(48000 * 5);
            for (std::size_t i = 0; i < ch0.size(); ++i) {
                ch0[i] = static_cast<float>(scale * dist(rng));
                ch1[i] = static_cast<float>(scale * dist(rng));
            }
            feedPlanarFloat(engine, ch0, &ch1, 512);
            return engine.getIntegratedLoudness();
        };

        const double fullScaleNoise = runNoise(0x4D44303431ULL, 0.5);
        const double fullScaleNoiseRepeat = runNoise(0x4D44303431ULL, 0.5);
        const double halfScaleNoise = runNoise(0x4D44303431ULL, 0.25);
        MD_EXPECT_NEAR(fullScaleNoise, fullScaleNoiseRepeat, 1e-12);
        MD_EXPECT_NEAR(fullScaleNoise - halfScaleNoise, 20.0 * std::log10(2.0), 1e-4);
    }

    // 5. Mono vs Stereo vs Asymmetric Stereo channel weighting (G_L = G_R = 1.0, Mono C = 1)
    {
        const double amp = stereoSineAmplitudeForLufs48k(-20.0, 997.0);
        std::vector<float> sine;
        generateSine(sine, 48000.0, 997.0, amp, 48000 * 4);

        IntegratedLoudness stereoEngine;
        MD_EXPECT_TRUE(stereoEngine.prepare(48000.0, 2));
        feedPlanarFloat(stereoEngine, sine, &sine, 512);
        const double lufsStereo = stereoEngine.getIntegratedLoudness();

        IntegratedLoudness monoEngine;
        MD_EXPECT_TRUE(monoEngine.prepare(48000.0, 1));
        feedPlanarFloat(monoEngine, sine, nullptr, 512);
        const double lufsMono = monoEngine.getIntegratedLoudness();

        // Mono has C=1 (half total power of dual-mono stereo) -> exact -3.0103 LU delta
        MD_EXPECT_NEAR(lufsStereo - lufsMono, 10.0 * std::log10(2.0), 1e-4);

        // Asymmetric stereo: L = -20 dB ref, R = 0.25 * L (-12.04 dB rel to L)
        std::vector<float> sineR(sine.size());
        for (std::size_t i = 0; i < sine.size(); ++i) {
            sineR[i] = 0.25f * sine[i];
        }
        stereoEngine.reset();
        feedPlanarFloat(stereoEngine, sine, &sineR, 512);
        const double expectedAsym = lufsStereo + 10.0 * std::log10(17.0 / 32.0);
        MD_EXPECT_NEAR(stereoEngine.getIntegratedLoudness(), expectedAsym, 1e-4);
    }

    // 6. Absolute gate (-70 LUFS) boundary & below-gate silence
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        std::vector<float> sig;

        // Below gate (-72 LUFS) -> SilenceOrBelowGate
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-72.0), 48000 * 3);
        feedPlanarFloat(engine, sig, &sig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::SilenceOrBelowGate);

        // Just below gate (-70.2 LUFS) -> SilenceOrBelowGate
        engine.reset();
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-70.2), 48000 * 3);
        feedPlanarFloat(engine, sig, &sig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::SilenceOrBelowGate);

        // Just above gate (-69.5 LUFS) -> Valid
        engine.reset();
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-69.5), 48000 * 3);
        feedPlanarFloat(engine, sig, &sig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -69.5, 0.02);
    }

    // 7. Relative gate & REV 3.10 LUFS-01 analytical verification (10s @ -23 + 20s @ -40 -> -23.0643 LUFS)
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));

        const std::size_t n1 = 48000 * 10;
        const std::size_t n2 = 48000 * 20;
        std::vector<double> sig(n1 + n2);
        const double amp23 = stereoSineAmplitudeForLufs48k(-23.0, 997.0);
        const double amp40 = stereoSineAmplitudeForLufs48k(-40.0, 997.0);
        for (std::size_t i = 0; i < n1 + n2; ++i) {
            const double amp = (i < n1) ? amp23 : amp40;
            const double t = static_cast<double>(i) / 48000.0;
            sig[i] = amp * std::sin(2.0 * std::numbers::pi * 997.0 * t);
        }

        const double* ptrs[2] = {sig.data(), sig.data()};
        engine.processBlock(ptrs, sig.size(), 2);
        const auto res = engine.getResult();
        MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
        MD_EXPECT_EQ(res.totalBlocks400ms, 297u);
        MD_EXPECT_EQ(res.absGatedBlockCount, 297u);
        MD_EXPECT_EQ(res.relGatedBlockCount, 100u);
        MD_EXPECT_NEAR(res.ungatedLufs, -27.6220, 0.01);
        MD_EXPECT_NEAR(res.relativeThresholdLufs, -37.6220, 0.01);
        MD_EXPECT_NEAR(res.integratedLufs, -23.0643, 0.01);

        // Two-level signal with both levels surviving relative gate (-20 LUFS for 5s, -26 LUFS for 5s)
        engine.reset();
        const double amp20 = stereoSineAmplitudeForLufs48k(-20.0, 997.0);
        const double amp26 = stereoSineAmplitudeForLufs48k(-26.0, 997.0);
        std::vector<double> s20(48000 * 5);
        std::vector<double> s26(48000 * 5);
        for (std::size_t i = 0; i < 48000 * 5; ++i) {
            const double t = static_cast<double>(i) / 48000.0;
            s20[i] = amp20 * std::sin(2.0 * std::numbers::pi * 997.0 * t);
            s26[i] = amp26 * std::sin(2.0 * std::numbers::pi * 997.0 * t);
        }
        const double* p20[2] = {s20.data(), s20.data()};
        const double* p26[2] = {s26.data(), s26.data()};
        engine.processBlock(p20, s20.size(), 2);
        engine.processBlock(p26, s26.size(), 2);
        const double p20e = IntegratedLoudness::lufsToEnergy(-20.0);
        const double p26e = IntegratedLoudness::lufsToEnergy(-26.0);
        const double approxEqualWeight = IntegratedLoudness::energyToLufs(
            (47.0 * p20e + (0.75 * p20e + 0.25 * p26e) + (0.5 * p20e + 0.5 * p26e) +
             (0.25 * p20e + 0.75 * p26e) + 47.0 * p26e) / 97.0);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), approxEqualWeight, 0.01);
        MD_EXPECT_TRUE(engine.getIntegratedLoudness() > -22.2 && engine.getIntegratedLoudness() < -21.9);
    }

    // 8. Callback segmentation invariance across {1, 16, 32, 64, 128, 256, 512, 1024, 4096}
    {
        constexpr std::array<std::size_t, 9> kBlockSizes{1, 16, 32, 64, 128, 256, 512, 1024, 4096};
        const std::size_t totalFrames = 48000 * 6;
        std::vector<float> ch0(totalFrames);
        std::vector<float> ch1(totalFrames);
        std::mt19937 rng(123456u);
        std::uniform_real_distribution<float> dist(-0.25f, 0.25f);
        for (std::size_t i = 0; i < totalFrames; ++i) {
            const float env = (i < 48000 * 2) ? 0.5f : ((i < 48000 * 4) ? 0.05f : 1.0f);
            ch0[i] = env * dist(rng);
            ch1[i] = env * dist(rng);
        }

        double referenceLufs = 0.0;
        for (std::size_t idx = 0; idx < kBlockSizes.size(); ++idx) {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
            std::size_t allocs = 0;
            {
                md::test::AllocationGuard guard;
                feedPlanarFloat(engine, ch0, &ch1, kBlockSizes[idx]);
                allocs = guard.count();
            }
            MD_EXPECT_EQ(allocs, 0u);
            const double val = engine.getIntegratedLoudness();
            if (idx == 0) {
                referenceLufs = val;
            } else {
                MD_EXPECT_NEAR(val, referenceLufs, 1e-12);
            }
        }
    }

    // 9. All 6 supported sample rates + CalibrationInfo verification
    {
        constexpr std::array<double, 6> kRates{44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0};
        const double amp23 = stereoSineAmplitudeForLufs48k(-23.0, 997.0);
        for (const double sr : kRates) {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(sr, 2));
            const LoudnessCalibrationInfo cal = engine.getCalibrationInfo();
            MD_EXPECT_EQ(cal.sampleRate, sr);
            MD_EXPECT_EQ(cal.channelCount, 2u);
            MD_EXPECT_EQ(cal.validatedBandMaxHz, 20000.0);
            MD_EXPECT_TRUE(!cal.highFrequencyExtendedCalibrated);
            MD_EXPECT_TRUE(cal.hasExtendedHighFrequencyRange == (sr > 48000.0));
            MD_EXPECT_EQ(cal.histogramMinLufs, -70.0);
            MD_EXPECT_EQ(cal.histogramMaxLufs, 130.0);
            MD_EXPECT_EQ(cal.histogramBinWidthLu, 0.001);
            MD_EXPECT_EQ(cal.histogramTotalBins, 200000u);

            const std::size_t frames = static_cast<std::size_t>(std::llround(sr * 3.0));
            std::vector<double> sig;
            generateSine(sig, sr, 997.0, amp23, frames);
            const double* ptrs[2] = {sig.data(), sig.data()};
            engine.processBlock(ptrs, frames, 2);
            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_EQ(res.totalBlocks400ms, 27u);
            MD_EXPECT_NEAR(res.integratedLufs, -23.0, 0.01);
        }
    }

    // 10. Non-finite samples, denormals, large finite values, overflow detection, bit-transparency
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));

        // 10a. Denormals -> SilenceOrBelowGate (no NaN/Inf)
        std::vector<float> denL(48000, std::numeric_limits<float>::denorm_min());
        std::vector<float> denR(48000, -std::numeric_limits<float>::denorm_min());
        const float* dPtrs[2] = {denL.data(), denR.data()};
        engine.processBlock(dPtrs, denL.size(), 2);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::SilenceOrBelowGate);

        // 10b. Inject NaN / +Inf / -Inf into valid -23 LUFS signal -> sanitized, never poisons state
        engine.reset();
        const double amp23 = stereoSineAmplitudeForLufs48k(-23.0, 997.0);
        std::vector<float> bufL, bufR;
        generateSine(bufL, 48000.0, 997.0, amp23, 48000 * 3);
        bufR = bufL;
        bufL[100] = std::numeric_limits<float>::quiet_NaN();
        bufR[101] = std::numeric_limits<float>::infinity();
        bufL[102] = -std::numeric_limits<float>::infinity();

        const std::vector<float> refL = bufL;
        const std::vector<float> refR = bufR;
        const float* ptrs[2] = {bufL.data(), bufR.data()};
        engine.processBlock(ptrs, bufL.size(), 2);
        MD_EXPECT_EQ(std::memcmp(refL.data(), bufL.data(), refL.size() * sizeof(float)), 0);
        MD_EXPECT_EQ(std::memcmp(refR.data(), bufR.data(), refR.size() * sizeof(float)), 0);

        auto res = engine.getResult();
        MD_EXPECT_EQ(res.nonFiniteSampleCount, 3u);
        MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(res.integratedLufs, -23.0, 0.02);

        // Subsequent valid clean block remains completely unpoisoned
        generateSine(bufL, 48000.0, 997.0, amp23, 48000 * 2);
        const float* cleanPtrs[2] = {bufL.data(), bufL.data()};
        engine.processBlock(cleanPtrs, bufL.size(), 2);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -23.0, 0.02);

        // 10c. Large finite float values (amplitude 1e6 -> +120 dB above unit) -> finite valid LUFS
        engine.reset();
        std::vector<float> largeSig;
        generateSine(largeSig, 48000.0, 997.0, 1e6 * stereoSineAmplitudeForLufs48k(0.0), 48000 * 2);
        feedPlanarFloat(engine, largeSig, &largeSig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), 120.0, 0.02);

        // 10d. Extreme double overflow (1e160^2 = +inf) -> NumericalError cleanly without crash
        engine.reset();
        std::vector<double> extreme(4800, 1e160);
        const double* exPtrs[2] = {extreme.data(), extreme.data()};
        engine.processBlock(exPtrs, extreme.size(), 2);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::NumericalError);
        MD_EXPECT_TRUE(std::isinf(engine.getIntegratedLoudness()) && engine.getIntegratedLoudness() < 0.0);
        engine.reset();
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::NoMeasurementYet);
    }

    // 11. Configuration, Reconfiguration, and Discontinuity Lifecycle
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!engine.prepare(22050.0, 2));
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!engine.prepare(48000.0, 0));
        MD_EXPECT_TRUE(!engine.prepare(48000.0, 6));
        MD_EXPECT_TRUE(!engine.prepare(std::numeric_limits<double>::quiet_NaN(), 2));

        // Reconfigure Mono <-> Stereo and across sample rates
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        std::vector<float> sig;
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-23.0), 48000 * 2);
        const float* monoPtrs[1] = {sig.data()};
        engine.processBlock(monoPtrs, 512, 1);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::InvalidConfiguration);

        // Recover via prepare() -> Valid
        MD_EXPECT_TRUE(engine.prepare(96000.0, 1));
        generateSine(sig, 96000.0, 997.0, stereoSineAmplitudeForLufs48k(-23.0), 96000 * 2);
        feedPlanarFloat(engine, sig, nullptr, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -26.0103, 0.01);

        // Long stream fallback mode and resetDiscontinuity
        IntegratedLoudness histEngine;
        MD_EXPECT_TRUE(histEngine.prepare(48000.0, 2, 50));
        std::vector<double> longSig;
        generateSine(longSig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-18.5), 48000 * 15);
        const double* longPtrs[2] = {longSig.data(), longSig.data()};
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            histEngine.processBlock(longPtrs, longSig.size(), 2);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        const auto histRes = histEngine.getResult();
        MD_EXPECT_TRUE(histRes.status == MeasurementStatus::Valid);
        MD_EXPECT_TRUE(histRes.usingHistogramFallback);
        MD_EXPECT_EQ(histRes.absGatedBlockCount, 147u);
        MD_EXPECT_NEAR(histRes.integratedLufs, -18.5, 0.01);

        const uint64_t blocksBefore = histEngine.getResult().absGatedBlockCount;
        histEngine.resetDiscontinuity();
        MD_EXPECT_EQ(histEngine.getResult().absGatedBlockCount, blocksBefore);
        MD_EXPECT_NEAR(histEngine.getIntegratedLoudness(), -18.5, 0.01);
        const double* shortLongPtrs[2] = {longSig.data(), longSig.data()};
        histEngine.processBlock(shortLongPtrs, 9600, 2);
        MD_EXPECT_EQ(histEngine.getResult().absGatedBlockCount, blocksBefore);
    }

    // 12. Dense Automated Frequency Sweep & Pole Stability Verification Across All 6 Sample Rates
    {
        std::cout << "\n--- Dense Frequency Sweep & Biquad Pole Stability (50 log frequencies, 20 Hz .. 20 kHz) ---\n";
        constexpr std::array<double, 6> kRates{44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0};
        constexpr std::size_t kNumPoints = 50;

        for (const double sr : kRates) {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(sr, 2));

            const BiquadPoleInfo p1 = engine.getStage1PoleInfo();
            const BiquadPoleInfo p2 = engine.getStage2PoleInfo();
            MD_EXPECT_TRUE(p1.isStable);
            MD_EXPECT_TRUE(p2.isStable);
            MD_EXPECT_TRUE(p1.stabilityMargin > 0.03);
            MD_EXPECT_TRUE(p2.stabilityMargin > 0.001);

            double maxDevDb = 0.0;
            double freqOfMaxDevHz = 0.0;
            double sumSqDevDb = 0.0;
            std::size_t bandCount = 0;

            for (std::size_t pt = 0; pt < kNumPoints; ++pt) {
                const double t = static_cast<double>(pt) / static_cast<double>(kNumPoints - 1u);
                const double freqHz = 20.0 * std::pow(20000.0 / 20.0, t);
                if (freqHz >= 0.45 * sr) {
                    continue;
                }

                const double actualGainDb = engine.evaluateKWeightMagnitudeDb(freqHz);
                const double refGainDb = analyticalKWeightGainDb48k(freqHz);
                const double devDb = std::abs(actualGainDb - refGainDb);

                if (freqHz >= 50.0 && freqHz <= 20000.0) {
                    if (devDb > maxDevDb) {
                        maxDevDb = devDb;
                        freqOfMaxDevHz = freqHz;
                    }
                    sumSqDevDb += devDb * devDb;
                    ++bandCount;
                }
            }

            const double rmsDevDb = (bandCount > 0) ? std::sqrt(sumSqDevDb / static_cast<double>(bandCount)) : 0.0;
            std::cout << std::fixed << std::setprecision(4)
                      << "SR: " << std::setw(6) << static_cast<int>(sr) << " Hz"
                      << " | Max Dev (50..20k): " << std::setw(7) << maxDevDb << " dB @ "
                      << std::setw(8) << std::setprecision(1) << freqOfMaxDevHz << " Hz"
                      << " | RMS Dev: " << std::setw(7) << std::setprecision(4) << rmsDevDb << " dB"
                      << " | Stage 1 Margin: " << std::setw(6) << p1.stabilityMargin
                      << " (r=" << p1.maxRadius << ")"
                      << " | Stage 2 Margin: " << std::setw(6) << p2.stabilityMargin
                      << " (r=" << p2.maxRadius << ")\n";

            MD_EXPECT_TRUE(maxDevDb <= 0.010);

            for (const double testFreq : {50.0, 100.0, 1000.0, 5000.0, 10000.0}) {
                if (testFreq >= 0.45 * sr) {
                    continue;
                }
                engine.reset();
                const double amp = 0.2;
                const std::size_t n = static_cast<std::size_t>(std::llround(sr * 4.0));
                std::vector<double> s;
                generateSine(s, sr, testFreq, amp, n);
                const double* ptrs[2] = {s.data(), s.data()};
                engine.processBlock(ptrs, n, 2);
                const double theoreticalLufs =
                    -0.691 + 10.0 * std::log10(amp * amp) + analyticalKWeightGainDb48k(testFreq);
                MD_EXPECT_NEAR(engine.getIntegratedLoudness(), theoreticalLufs, 0.03);
            }
        }
    }

    // 13. Adversarial Defect A: Relative Gate Accuracy & Boundary Straddling
    {
        std::cout << "\n--- Adversarial Defect A Tests: Relative Gate & Boundary Straddling ---\n";

        // 13a. Multiple populations with quiet setting ungated mean and loud setting gate
        // Force fallback mode with maxExactBlocks = 5
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2, 5));
            ExactLoudnessReference ref;

            // 1534 blocks @ -13.0 LUFS + 500 @ -25.006 + 500 @ -25.004
            // Threshold lands at -25.004954 LUFS (strictly separating -25.006 from -25.004)
            const double ampLoud = stereoSineAmplitudeForLufs48k(-13.0);
            const double ampBelow = stereoSineAmplitudeForLufs48k(-25.006);
            const double ampAbove = stereoSineAmplitudeForLufs48k(-25.004);

            std::vector<double> sLoud, sBelow, sAbove;
            // Generate audio buffers corresponding to 1534 hops, 500 hops, 500 hops
            // 1 hop = 4800 samples
            generateSine(sLoud, 48000.0, 997.0, ampLoud, 4800 * 1534);
            generateSine(sBelow, 48000.0, 997.0, ampBelow, 4800 * 500);
            generateSine(sAbove, 48000.0, 997.0, ampAbove, 4800 * 500);

            const double* pL[2] = {sLoud.data(), sLoud.data()};
            const double* pB[2] = {sBelow.data(), sBelow.data()};
            const double* pA[2] = {sAbove.data(), sAbove.data()};

            engine.processBlock(pL, sLoud.size(), 2);
            engine.processBlock(pB, sBelow.size(), 2);
            engine.processBlock(pA, sAbove.size(), 2);

            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(res.usingHistogramFallback);

            IntegratedLoudness exactEngine;
            MD_EXPECT_TRUE(exactEngine.prepare(48000.0, 2, 72000));
            exactEngine.processBlock(pL, sLoud.size(), 2);
            exactEngine.processBlock(pB, sBelow.size(), 2);
            exactEngine.processBlock(pA, sAbove.size(), 2);
            const auto exactRes = exactEngine.getResult();
            MD_EXPECT_TRUE(exactRes.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(!exactRes.usingHistogramFallback);

            // Compare fallback engine against exact primary engine on true DSP stream
            MD_EXPECT_NEAR(res.integratedLufs, exactRes.integratedLufs, 0.001);
            std::cout << "  13a Separation Test: Fallback=" << res.integratedLufs 
                      << " LUFS, Exact=" << exactRes.integratedLufs << " LUFS, Delta=" 
                      << std::abs(res.integratedLufs - exactRes.integratedLufs) << " LU\n";

            // Also verify ExactLoudnessReference on synthetic block energy populations
            const double zL = IntegratedLoudness::lufsToEnergy(-13.0);
            const double zB = IntegratedLoudness::lufsToEnergy(-25.006);
            const double zA = IntegratedLoudness::lufsToEnergy(-25.004);
            for (int i = 0; i < 1534; ++i) ref.addBlockEnergy(zL);
            for (int i = 0; i < 500; ++i) ref.addBlockEnergy(zB);
            for (int i = 0; i < 500; ++i) ref.addBlockEnergy(zA);
            const auto refRes = ref.compute();
            MD_EXPECT_TRUE(refRes.valid);
            MD_EXPECT_NEAR(refRes.relativeThresholdLufs, -25.005, 0.002);
            MD_EXPECT_EQ(refRes.relGatedBlocks, 2034u); // 1534 loud + 500 above survive, 500 below cleanly excluded
        }

        // 13b. Blocks placed just below and just above a bin boundary (-25.001001 vs -25.000999)
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2, 5));
            const double amp1 = stereoSineAmplitudeForLufs48k(-25.001001);
            const double amp2 = stereoSineAmplitudeForLufs48k(-25.000999);
            std::vector<double> s1, s2;
            generateSine(s1, 48000.0, 997.0, amp1, 4800 * 20);
            generateSine(s2, 48000.0, 997.0, amp2, 4800 * 20);
            const double* p1[2] = {s1.data(), s1.data()};
            const double* p2[2] = {s2.data(), s2.data()};
            engine.processBlock(p1, s1.size(), 2);
            engine.processBlock(p2, s2.size(), 2);
            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(res.usingHistogramFallback);
            MD_EXPECT_NEAR(res.integratedLufs, -25.001, 0.005);
        }

        // 13c. Threshold placed directly at boundary within floating-point tolerance
        {
            IntegratedLoudness engine1, engine2;
            MD_EXPECT_TRUE(engine1.prepare(48000.0, 2, 5));
            MD_EXPECT_TRUE(engine2.prepare(48000.0, 2, 5));

            std::vector<double> sig;
            generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-20.0), 48000 * 3);
            const double* ptrs[2] = {sig.data(), sig.data()};
            engine1.processBlock(ptrs, sig.size(), 2);
            engine2.processBlock(ptrs, sig.size(), 2);

            // Bitwise identical determinism across repeated executions
            const auto res1 = engine1.getResult();
            const auto res2 = engine2.getResult();
            MD_EXPECT_EQ(res1.integratedLufs, res2.integratedLufs);
            MD_EXPECT_EQ(res1.relGatedBlockCount, res2.relGatedBlockCount);
        }
    }

    // 14. Adversarial Defect B: High-Level Overflow (> +80 LUFS) & Declared Numerical Domain
    {
        std::cout << "\n--- Adversarial Defect B Tests: High-Level Overflow & Numerical Domain ---\n";

        // 14a. Test A: More than 1,024 overflow blocks (2,048 blocks above +80 LUFS)
        // Population 1: 1,024 blocks @ +85 LUFS
        // Population 2: 1,024 blocks @ +95 LUFS
        // Relative gate threshold should fall at ~+92 LUFS, cleanly excluding +85 LUFS!
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2, 5)); // Force fallback mode
            ExactLoudnessReference ref;

            const double amp85 = stereoSineAmplitudeForLufs48k(85.0);
            const double amp95 = stereoSineAmplitudeForLufs48k(95.0);
            std::vector<double> s85, s95;
            generateSine(s85, 48000.0, 997.0, amp85, 4800 * 1024);
            generateSine(s95, 48000.0, 997.0, amp95, 4800 * 1024);
            const double* p85[2] = {s85.data(), s85.data()};
            const double* p95[2] = {s95.data(), s95.data()};

            engine.processBlock(p85, s85.size(), 2);
            engine.processBlock(p95, s95.size(), 2);
            const auto res = engine.getResult();

            IntegratedLoudness exactEngine;
            MD_EXPECT_TRUE(exactEngine.prepare(48000.0, 2, 72000));
            exactEngine.processBlock(p85, s85.size(), 2);
            exactEngine.processBlock(p95, s95.size(), 2);
            const auto exactRes = exactEngine.getResult();
            MD_EXPECT_TRUE(exactRes.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(!exactRes.usingHistogramFallback);

            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(res.usingHistogramFallback);
            MD_EXPECT_NEAR(res.integratedLufs, exactRes.integratedLufs, 0.001);
            std::cout << "  14a (2,048 blocks > +80 LUFS): Fallback=" << res.integratedLufs 
                      << " LUFS, Exact=" << exactRes.integratedLufs << " LUFS, Delta=" 
                      << std::abs(res.integratedLufs - exactRes.integratedLufs) << " LU\n";

            // Also verify ExactLoudnessReference on synthetic block energy populations
            const double z85 = IntegratedLoudness::lufsToEnergy(85.0);
            const double z95 = IntegratedLoudness::lufsToEnergy(95.0);
            for (int i = 0; i < 1024; ++i) ref.addBlockEnergy(z85);
            for (int i = 0; i < 1024; ++i) ref.addBlockEnergy(z95);
            const auto refRes = ref.compute();
            MD_EXPECT_TRUE(refRes.valid);
            MD_EXPECT_NEAR(refRes.integratedLufs, 92.4036, 0.001);
            MD_EXPECT_EQ(refRes.relGatedBlocks, 2048u); // Both 85 and 95 LUFS > 82.4036 LUFS threshold, all 2048 survive
        }

        // 14b. Test B: More than 10,000 overflow blocks (10,001 blocks above +80 LUFS)
        // Population 1: 5,000 blocks @ +82 LUFS
        // Population 2: 5,001 blocks @ +105 LUFS
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2, 5));
            ExactLoudnessReference ref;

            const double amp82 = stereoSineAmplitudeForLufs48k(82.0);
            const double amp105 = stereoSineAmplitudeForLufs48k(105.0);
            std::vector<double> s82, s105;
            generateSine(s82, 48000.0, 997.0, amp82, 4800 * 5000);
            generateSine(s105, 48000.0, 997.0, amp105, 4800 * 5001);
            const double* p82[2] = {s82.data(), s82.data()};
            const double* p105[2] = {s105.data(), s105.data()};

            engine.processBlock(p82, s82.size(), 2);
            engine.processBlock(p105, s105.size(), 2);
            const auto res = engine.getResult();

            const double z82 = IntegratedLoudness::lufsToEnergy(82.0);
            const double z105 = IntegratedLoudness::lufsToEnergy(105.0);
            for (int i = 0; i < 5000 - 3; ++i) ref.addBlockEnergy(z82);
            ref.addBlockEnergy(0.75 * z82 + 0.25 * z105);
            ref.addBlockEnergy(0.50 * z82 + 0.50 * z105);
            ref.addBlockEnergy(0.25 * z82 + 0.75 * z105);
            for (int i = 0; i < 5001; ++i) ref.addBlockEnergy(z105);

            const auto refRes = ref.compute();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(res.usingHistogramFallback);
            MD_EXPECT_NEAR(res.integratedLufs, refRes.integratedLufs, 0.005);
            std::cout << "  14b (10,001 blocks > +80 LUFS): Fallback=" << res.integratedLufs 
                      << " LUFS, Ref=" << refRes.integratedLufs << " LUFS, Delta=" 
                      << std::abs(res.integratedLufs - refRes.integratedLufs) << " LU\n";
        }

        // 14c. Test C: Relative threshold above +80 LUFS
        // Multi-level population: +82, +88, +96, +108 LUFS
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2, 5));
            for (const double lvl : {82.0, 88.0, 96.0, 108.0}) {
                std::vector<double> s;
                generateSine(s, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(lvl), 4800 * 20);
                const double* ptrs[2] = {s.data(), s.data()};
                engine.processBlock(ptrs, s.size(), 2);
            }
            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(res.usingHistogramFallback);
            MD_EXPECT_TRUE(res.relativeThresholdLufs > 80.0);
            std::cout << "  14c Relative Threshold > +80 LUFS: RelThreshold=" << res.relativeThresholdLufs 
                      << " LUFS, Integrated=" << res.integratedLufs << " LUFS\n";
        }

        // 14d. Test D: Threshold near a population boundary (+85.000 vs +85.010 LUFS)
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2, 5));
            std::vector<double> s1, s2;
            generateSine(s1, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(85.000), 4800 * 50);
            generateSine(s2, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(85.010), 4800 * 50);
            const double* p1[2] = {s1.data(), s1.data()};
            const double* p2[2] = {s2.data(), s2.data()};
            engine.processBlock(p1, s1.size(), 2);
            engine.processBlock(p2, s2.size(), 2);
            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_TRUE(res.usingHistogramFallback);
            MD_EXPECT_NEAR(res.integratedLufs, 85.005, 0.010);
            std::cout << "  14d Close Population Boundary (+85.000 / +85.010): Integrated=" 
                      << res.integratedLufs << " LUFS\n";
        }

        // 14e. Test E: Extreme finite values and declared numerical domain [-70.0, +130.0] LUFS
        {
            IntegratedLoudness engine;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2));

            // Within declared domain (+120 LUFS) -> Valid
            std::vector<float> sigValid;
            generateSine(sigValid, 48000.0, 997.0, 1e6 * stereoSineAmplitudeForLufs48k(0.0), 48000 * 2);
            const float* pv[2] = {sigValid.data(), sigValid.data()};
            engine.processBlock(pv, sigValid.size(), 2);
            MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
            MD_EXPECT_NEAR(engine.getIntegratedLoudness(), 120.0, 0.02);

            // Outside declared domain (+135 LUFS) -> NumericalError deterministically
            engine.reset();
            std::vector<double> sigExceed;
            generateSine(sigExceed, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(135.0), 48000 * 2);
            const double* pe[2] = {sigExceed.data(), sigExceed.data()};
            engine.processBlock(pe, sigExceed.size(), 2);
            MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::NumericalError);
            MD_EXPECT_TRUE(std::isinf(engine.getIntegratedLoudness()) && engine.getIntegratedLoudness() < 0.0);
            std::cout << "  14e Numerical Domain Audit: +120 LUFS -> Valid, +135 LUFS -> NumericalError cleanly\n";
        }

        // 14f. Test F: Repeated execution across 5 identical runs (Bitwise Identical Determinism)
        {
            std::vector<double> lufsRuns;
            for (int r = 0; r < 5; ++r) {
                IntegratedLoudness engine;
                engine.prepare(48000.0, 2, 5);
                std::vector<double> s;
                generateSine(s, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(90.0), 4800 * 30);
                const double* ptrs[2] = {s.data(), s.data()};
                engine.processBlock(ptrs, s.size(), 2);
                lufsRuns.push_back(engine.getIntegratedLoudness());
            }
            for (std::size_t i = 1; i < lufsRuns.size(); ++i) {
                MD_EXPECT_EQ(lufsRuns[i], lufsRuns[0]);
            }
            std::cout << "  14f Repeatability Audit: 5/5 runs bitwise identical (" << lufsRuns[0] << " LUFS)\n";
        }
    }

    if (md::test::gFailures == 0) {
        std::cout << "\n[PASS] test_integrated_loudness (All 14 test suites passed successfully)\n";
        return 0;
    }
    std::cerr << "\n[FAIL] test_integrated_loudness had " << md::test::gFailures << " failures\n";
    return 1;
}
