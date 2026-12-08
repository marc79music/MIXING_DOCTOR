#define MD_ENABLE_ALLOC_HOOK
#include "dsp/IntegratedLoudness.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

namespace {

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
    // 2 channels each with mean-square = A^2 / 2 => sum(G_c * z_c) = A^2 * 10^(kGainDb/10)
    // L = -0.691 + 10*log10(A^2) + kGainDb => A = 10^((L + 0.691 - kGainDb) / 20)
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
        // Unit amplitude 0 dBFS stereo 997 Hz sine @ 48 kHz -> ~0.000 LUFS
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
            // Skip first 1.0 s transient in separate warm-up? Here full 4 s matches steady-state within < 0.02 LU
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
        // Energy sum ratio = (1 + 1/16) / 2 = 17/32 relative to equal stereo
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
        // Energy-domain average != arithmetic average (-23.0)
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
        // Almost all 97 blocks (47 @ -20, 47 @ -26, 3 transition blocks) -> energy mean ~ -22.02 LUFS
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

            const std::size_t frames = static_cast<std::size_t>(std::llround(sr * 3.0));
            std::vector<double> sig;
            generateSine(sig, sr, 997.0, amp23, frames);
            const double* ptrs[2] = {sig.data(), sig.data()};
            engine.processBlock(ptrs, frames, 2);
            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_EQ(res.totalBlocks400ms, 27u);
            // Within 0.01 LU of 48 kHz calibration across all 6 sample rates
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
        // Verify input buffers were bit-for-bit untouched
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

    // 11. Invalid configuration, reconfiguration, resetDiscontinuity, long-stream histogram fallback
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
        // Mismatched channel count -> InvalidConfiguration
        const float* monoPtrs[1] = {sig.data()};
        engine.processBlock(monoPtrs, 512, 1);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::InvalidConfiguration);

        // Recover via prepare() -> Valid
        MD_EXPECT_TRUE(engine.prepare(96000.0, 1));
        generateSine(sig, 96000.0, 997.0, stereoSineAmplitudeForLufs48k(-23.0), 96000 * 2);
        feedPlanarFloat(engine, sig, nullptr, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -26.0103, 0.01);

        // Test long continuous stream exceeding maxExactBlocks (maxExactBlocks = 50 -> 15 s stream = 147 blocks)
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

        // Test resetDiscontinuity(): preserves committed programme loudness while resetting sliding window
        const uint64_t blocksBefore = histEngine.getResult().absGatedBlockCount;
        histEngine.resetDiscontinuity();
        MD_EXPECT_EQ(histEngine.getResult().absGatedBlockCount, blocksBefore);
        MD_EXPECT_NEAR(histEngine.getIntegratedLoudness(), -18.5, 0.01);
        // Feeding 200 ms (< 400 ms) after resetDiscontinuity adds 0 new 400 ms blocks
        const double* shortLongPtrs[2] = {longSig.data(), longSig.data()};
        histEngine.processBlock(shortLongPtrs, 9600, 2);
        MD_EXPECT_EQ(histEngine.getResult().absGatedBlockCount, blocksBefore);
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_integrated_loudness\n";
        return 0;
    }
    return 1;
}
