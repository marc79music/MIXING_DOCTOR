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
#include <string>
#include <type_traits>
#include <vector>

namespace {

using md::dsp::BiquadPoleInfo;
using md::dsp::IntegratedLoudness;
using md::dsp::IntegratedLoudnessResult;
using md::dsp::LoudnessCalibrationInfo;
using md::dsp::MeasurementStatus;

// Analytical K-weighting magnitude response at 48 kHz directly from ITU-R BS.1770-4 Tables 1 & 2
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

// Analytical amplitude for a stereo sine to yield steady-state `targetLufs` @ 48 kHz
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

/**
 * Truly independent end-to-end ITU-R BS.1770-4 Exact Loudness Reference Engine.
 *
 * Architectural differences from production IntegratedLoudness:
 *  - Uses Direct Form I biquad filters (explicit x[n-1], x[n-2], y[n-1], y[n-2] history)
 *    instead of production Direct Form II Transposed.
 *  - Retains every individual 400 ms gating block in an unbounded std::vector<double>
 *    (no fixed-capacity limit) and uses long double two-pass exact summations.
 *  - Processes the exact same raw PCM audio streams and callback chunk sizes as the DUT.
 */
class IndependentExactReference {
public:
    struct RefResult {
        uint64_t totalBlocks400ms = 0;
        uint64_t absGatedBlocks = 0;
        uint64_t relGatedBlocks = 0;
        double ungatedLufs = -std::numeric_limits<double>::infinity();
        double relativeThresholdLufs = -std::numeric_limits<double>::infinity();
        double integratedLufs = -std::numeric_limits<double>::infinity();
        bool valid = false;
    };

    void prepare(double sampleRate, std::size_t channelCount) {
        sampleRate_ = sampleRate;
        channelCount_ = channelCount;
        hopSamples_ = static_cast<std::size_t>(std::llround(0.1 * sampleRate_));
        initCoeffs(sampleRate_);
        reset();
    }

    void reset() {
        for (auto& ch : df1_) {
            ch = ChannelFilterDF1{};
        }
        for (auto& s : partialSq_) s = 0.0L;
        partialCount_ = 0;
        window_.clear();
        allBlocks_.clear();
        totalBlocks400ms_ = 0;
    }

    template <typename SampleT>
    void processChunk(const SampleT* const* audioData, std::size_t numSamples, std::size_t channels) {
        for (std::size_t i = 0; i < numSamples; ++i) {
            for (std::size_t c = 0; c < channels; ++c) {
                double x = static_cast<double>(audioData[c][i]);
                if (!std::isfinite(x)) {
                    x = 0.0;
                }
                const double y1 = df1_[c].s1.step(x, c1_);
                const double y2 = df1_[c].s2.step(y1, c2_);
                partialSq_[c] += static_cast<long double>(y2) * static_cast<long double>(y2);
            }
            ++partialCount_;
            if (partialCount_ == hopSamples_) {
                std::array<double, 2> hopMean{0.0, 0.0};
                for (std::size_t c = 0; c < channelCount_; ++c) {
                    hopMean[c] = static_cast<double>(partialSq_[c] / static_cast<long double>(hopSamples_));
                    partialSq_[c] = 0.0L;
                }
                partialCount_ = 0;
                window_.push_back(hopMean);
                if (window_.size() > 4) {
                    window_.erase(window_.begin());
                }
                if (window_.size() == 4) {
                    long double z = 0.0L;
                    for (std::size_t c = 0; c < channelCount_; ++c) {
                        long double chMean = 0.0L;
                        for (std::size_t k = 0; k < 4; ++k) {
                            chMean += static_cast<long double>(window_[k][c]);
                        }
                        z += chMean * 0.25L;
                    }
                    ++totalBlocks400ms_;
                    allBlocks_.push_back(static_cast<double>(z));
                }
            }
        }
    }

    RefResult compute() const {
        RefResult r{};
        r.totalBlocks400ms = totalBlocks400ms_;
        if (allBlocks_.empty()) {
            return r;
        }

        const double absThreshEnergy = std::pow(10.0, (-70.0 + 0.691) / 10.0);
        std::vector<double> absGated;
        absGated.reserve(allBlocks_.size());
        long double absSum = 0.0L;

        for (double z : allBlocks_) {
            if (std::isfinite(z) && z > absThreshEnergy) {
                absGated.push_back(z);
                absSum += static_cast<long double>(z);
            }
        }

        r.absGatedBlocks = absGated.size();
        if (absGated.empty()) {
            return r;
        }

        const long double ungatedEnergy = absSum / static_cast<long double>(absGated.size());
        r.ungatedLufs = -0.691 + 10.0 * std::log10(static_cast<double>(ungatedEnergy));
        r.relativeThresholdLufs = r.ungatedLufs - 10.0;
        const long double relThreshEnergy = 0.1L * ungatedEnergy;

        long double relSum = 0.0L;
        uint64_t relCount = 0;
        for (double z : absGated) {
            if (static_cast<long double>(z) > relThreshEnergy) {
                relSum += static_cast<long double>(z);
                ++relCount;
            }
        }

        r.relGatedBlocks = relCount;
        if (relCount == 0) {
            return r;
        }

        const long double meanRelEnergy = relSum / static_cast<long double>(relCount);
        r.integratedLufs = -0.691 + 10.0 * std::log10(static_cast<double>(meanRelEnergy));
        r.valid = true;
        return r;
    }

private:
    struct Coeffs {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    };

    struct DF1Section {
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        double step(double x0, const Coeffs& c) noexcept {
            const double y0 = c.b0 * x0 + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
            x2 = x1;
            x1 = x0;
            y2 = y1;
            y1 = y0;
            return y0;
        }
    };

    struct ChannelFilterDF1 {
        DF1Section s1;
        DF1Section s2;
    };

    void initCoeffs(double sr) noexcept {
        if (std::abs(sr - 48000.0) <= 1e-6) {
            c1_ = {1.53512485958697, -2.69169618940638, 1.19839281085285,
                   -1.69065929318241, 0.73248077421585};
            c2_ = {1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621};
            return;
        }
        const double f1 = 1681.974450955533, g1 = 3.999843853973347, q1 = 0.7071752369554196;
        const double k1 = std::tan(std::numbers::pi * f1 / sr);
        const double vh = std::pow(10.0, g1 / 20.0);
        const double vb = std::pow(vh, 0.4996667741545416);
        const double d1 = 1.0 + k1 / q1 + k1 * k1;
        c1_ = {(vh + vb * k1 / q1 + k1 * k1) / d1,
               2.0 * (k1 * k1 - vh) / d1,
               (vh - vb * k1 / q1 + k1 * k1) / d1,
               2.0 * (k1 * k1 - 1.0) / d1,
               (1.0 - k1 / q1 + k1 * k1) / d1};

        const double f2 = 38.13547087602444, q2 = 0.5003270373238773;
        const double k2ref = std::tan(std::numbers::pi * f2 / 48000.0);
        const double d2ref = 1.0 + k2ref / q2 + k2ref * k2ref;
        const double k2 = std::tan(std::numbers::pi * f2 / sr);
        const double d2 = 1.0 + k2 / q2 + k2 * k2;
        const double s = d2ref / d2;
        c2_ = {s, -2.0 * s, s, 2.0 * (k2 * k2 - 1.0) / d2, (1.0 - k2 / q2 + k2 * k2) / d2};
    }

    double sampleRate_ = 48000.0;
    std::size_t channelCount_ = 2;
    std::size_t hopSamples_ = 4800;
    Coeffs c1_{}, c2_{};
    std::array<ChannelFilterDF1, 2> df1_{};
    std::array<long double, 2> partialSq_{0.0L, 0.0L};
    std::size_t partialCount_ = 0;
    std::vector<std::array<double, 2>> window_;
    std::vector<double> allBlocks_;
    uint64_t totalBlocks400ms_ = 0;
};

struct DeltaTracker {
    double maxObservedDeltaLu = 0.0;
    std::string maxDeltaCaseName = "none";
    std::size_t totalComparisons = 0;

    void recordComparison(const std::string& caseName,
                          const IntegratedLoudnessResult& dut,
                          const IndependentExactReference::RefResult& ref,
                          double toleranceLu = 1e-10) {
        ++totalComparisons;
        MD_EXPECT_EQ(dut.totalBlocks400ms, ref.totalBlocks400ms);
        MD_EXPECT_EQ(dut.absGatedBlockCount, ref.absGatedBlocks);
        MD_EXPECT_EQ(dut.relGatedBlockCount, ref.relGatedBlocks);
        if (!ref.valid) {
            MD_EXPECT_TRUE(dut.status == MeasurementStatus::SilenceOrBelowGate ||
                           dut.status == MeasurementStatus::NoMeasurementYet);
            return;
        }
        MD_EXPECT_TRUE(dut.status == MeasurementStatus::Valid);
        const double delta = std::abs(dut.integratedLufs - ref.integratedLufs);
        if (delta > maxObservedDeltaLu) {
            maxObservedDeltaLu = delta;
            maxDeltaCaseName = caseName;
        }
        if (delta > toleranceLu) {
            std::cerr << "[DELTA EXCEEDED] Case '" << caseName << "': DUT=" << std::setprecision(15)
                      << dut.integratedLufs << ", Ref=" << ref.integratedLufs
                      << ", Delta=" << delta << " LU\n";
        }
        MD_EXPECT_TRUE(delta <= toleranceLu);
    }
};

template <typename SampleT>
void feedBothSegmented(IntegratedLoudness& engine,
                       IndependentExactReference& ref,
                       const std::vector<SampleT>& ch0,
                       std::type_identity_t<const std::vector<SampleT>*> ch1,
                       std::size_t chunkSize) {
    const std::size_t n = ch0.size();
    const std::size_t chCount = (ch1 != nullptr) ? 2u : 1u;
    std::size_t offset = 0;
    while (offset < n) {
        const std::size_t blk = std::min(chunkSize, n - offset);
        const SampleT* ptrs[2] = {ch0.data() + offset, (ch1 != nullptr) ? (ch1->data() + offset) : nullptr};
        engine.processBlock(ptrs, blk, chCount);
        ref.processChunk(ptrs, blk, chCount);
        offset += blk;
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

// Feed precomputed single-hop chunks at randomized target LUFS values into BOTH DUT and Reference
struct RandomDistributionSummary {
    double dutLufs = 0.0;
    double refLufs = 0.0;
    double deltaLu = 0.0;
    uint64_t absCount = 0;
    uint64_t relCount = 0;
};

RandomDistributionSummary runHopLevelSequence(const std::string& label,
                                              const std::vector<double>& hopLevelsLufs,
                                              double sampleRate,
                                              std::size_t chunkSize,
                                              DeltaTracker& tracker) {
    constexpr std::size_t kHopSamples = 4800; // 100 ms @ 48 kHz
    std::vector<double> unitSine(kHopSamples);
    for (std::size_t i = 0; i < kHopSamples; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        unitSine[i] = std::sin(2.0 * std::numbers::pi * 1000.0 * t); // exact integer 100 cycles per 100 ms
    }

    IntegratedLoudness dut;
    MD_EXPECT_TRUE(dut.prepare(sampleRate, 2));
    IndependentExactReference ref;
    ref.prepare(sampleRate, 2);

    std::vector<double> buf(kHopSamples);
    for (const double lufs : hopLevelsLufs) {
        const double amp = std::isfinite(lufs) ? stereoSineAmplitudeForLufs48k(lufs, 1000.0) : 0.0;
        for (std::size_t i = 0; i < kHopSamples; ++i) {
            buf[i] = amp * unitSine[i];
        }
        feedBothSegmented(dut, ref, buf, &buf, chunkSize);
    }

    const auto dutRes = dut.getResult();
    const auto refRes = ref.compute();
    tracker.recordComparison(label, dutRes, refRes);

    return {
        dutRes.integratedLufs,
        refRes.integratedLufs,
        std::abs(dutRes.integratedLufs - refRes.integratedLufs),
        dutRes.absGatedBlockCount,
        dutRes.relGatedBlockCount
    };
}

} // namespace

int main() {
    DeltaTracker tracker;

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
        MD_EXPECT_TRUE(!res.capacityExceeded);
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

        std::vector<float> shortSig;
        generateSine(shortSig, 48000.0, 997.0, 0.1, 19152);
        feedPlanarFloat(engine, shortSig, &shortSig, 512);
        auto res = engine.getResult();
        MD_EXPECT_TRUE(res.status == MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_EQ(res.totalSubBlocks100ms, 3u);
        MD_EXPECT_EQ(res.totalBlocks400ms, 0u);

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
        IndependentExactReference ref;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        ref.prepare(48000.0, 2);

        std::vector<float> sig;
        generateSine(sig, 48000.0, 997.0, 1.0, 48000 * 4);
        feedBothSegmented(engine, ref, sig, &sig, 512);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), 0.000014, 0.005);
        tracker.recordComparison("Suite3_997Hz_0dBFS", engine.getResult(), ref.compute());

        engine.reset();
        ref.reset();
        const double amp1k = stereoSineAmplitudeForLufs48k(-23.0, 1000.0);
        generateSine(sig, 48000.0, 1000.0, amp1k, 48000 * 4);
        feedBothSegmented(engine, ref, sig, &sig, 1024);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -23.0, 0.005);
        tracker.recordComparison("Suite3_1kHz_-23LUFS", engine.getResult(), ref.compute());

        for (const double testFreq : {50.0, 100.0, 5000.0, 10000.0}) {
            engine.reset();
            ref.reset();
            const double amp = 0.25;
            generateSine(sig, 48000.0, testFreq, amp, 48000 * 4);
            feedBothSegmented(engine, ref, sig, &sig, 512);
            const double expectedLufs =
                -0.691 + 10.0 * std::log10(amp * amp) + analyticalKWeightGainDb48k(testFreq);
            MD_EXPECT_NEAR(engine.getIntegratedLoudness(), expectedLufs, 0.03);
            tracker.recordComparison("Suite3_Curve_" + std::to_string(static_cast<int>(testFreq)) + "Hz",
                                     engine.getResult(), ref.compute());
        }
    }

    // 4. Deterministic white noise (seed invariance + -6 dB amplitude scaling check)
    {
        auto runNoise = [&](uint64_t seed, double scale, const std::string& label) {
            IntegratedLoudness engine;
            IndependentExactReference ref;
            engine.prepare(48000.0, 2);
            ref.prepare(48000.0, 2);
            std::mt19937_64 rng(seed);
            std::uniform_real_distribution<double> dist(-1.0, 1.0);
            std::vector<float> ch0(48000 * 5);
            std::vector<float> ch1(48000 * 5);
            for (std::size_t i = 0; i < ch0.size(); ++i) {
                ch0[i] = static_cast<float>(scale * dist(rng));
                ch1[i] = static_cast<float>(scale * dist(rng));
            }
            feedBothSegmented(engine, ref, ch0, &ch1, 512);
            tracker.recordComparison(label, engine.getResult(), ref.compute());
            return engine.getIntegratedLoudness();
        };

        const double fullScaleNoise = runNoise(0x4D44303431ULL, 0.5, "Suite4_Noise_0.5");
        const double fullScaleNoiseRepeat = runNoise(0x4D44303431ULL, 0.5, "Suite4_Noise_0.5_Repeat");
        const double halfScaleNoise = runNoise(0x4D44303431ULL, 0.25, "Suite4_Noise_0.25");
        MD_EXPECT_EQ(fullScaleNoise, fullScaleNoiseRepeat);
        MD_EXPECT_NEAR(fullScaleNoise - halfScaleNoise, 20.0 * std::log10(2.0), 1e-4);
    }

    // 5. Mono vs Stereo vs Asymmetric Stereo channel weighting (G_L = G_R = 1.0, Mono C = 1)
    {
        const double amp = stereoSineAmplitudeForLufs48k(-20.0, 997.0);
        std::vector<float> sine;
        generateSine(sine, 48000.0, 997.0, amp, 48000 * 4);

        IntegratedLoudness stereoEngine;
        IndependentExactReference stereoRef;
        MD_EXPECT_TRUE(stereoEngine.prepare(48000.0, 2));
        stereoRef.prepare(48000.0, 2);
        feedBothSegmented(stereoEngine, stereoRef, sine, &sine, 512);
        const double lufsStereo = stereoEngine.getIntegratedLoudness();
        tracker.recordComparison("Suite5_Stereo", stereoEngine.getResult(), stereoRef.compute());

        IntegratedLoudness monoEngine;
        IndependentExactReference monoRef;
        MD_EXPECT_TRUE(monoEngine.prepare(48000.0, 1));
        monoRef.prepare(48000.0, 1);
        feedBothSegmented(monoEngine, monoRef, sine, nullptr, 512);
        const double lufsMono = monoEngine.getIntegratedLoudness();
        tracker.recordComparison("Suite5_Mono", monoEngine.getResult(), monoRef.compute());

        MD_EXPECT_NEAR(lufsStereo - lufsMono, 10.0 * std::log10(2.0), 1e-4);

        std::vector<float> sineR(sine.size());
        for (std::size_t i = 0; i < sine.size(); ++i) {
            sineR[i] = 0.25f * sine[i];
        }
        stereoEngine.reset();
        stereoRef.reset();
        feedBothSegmented(stereoEngine, stereoRef, sine, &sineR, 512);
        const double expectedAsym = lufsStereo + 10.0 * std::log10(17.0 / 32.0);
        MD_EXPECT_NEAR(stereoEngine.getIntegratedLoudness(), expectedAsym, 1e-4);
        tracker.recordComparison("Suite5_AsymStereo", stereoEngine.getResult(), stereoRef.compute());
    }

    // 6. Absolute gate (-70 LUFS) boundary & below-gate silence
    {
        IntegratedLoudness engine;
        IndependentExactReference ref;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        ref.prepare(48000.0, 2);
        std::vector<float> sig;

        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-72.0), 48000 * 3);
        feedBothSegmented(engine, ref, sig, &sig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::SilenceOrBelowGate);
        tracker.recordComparison("Suite6_BelowGate_-72", engine.getResult(), ref.compute());

        engine.reset();
        ref.reset();
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-70.2), 48000 * 3);
        feedBothSegmented(engine, ref, sig, &sig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::SilenceOrBelowGate);
        tracker.recordComparison("Suite6_BelowGate_-70.2", engine.getResult(), ref.compute());

        engine.reset();
        ref.reset();
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-69.5), 48000 * 3);
        feedBothSegmented(engine, ref, sig, &sig, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -69.5, 0.02);
        tracker.recordComparison("Suite6_AboveGate_-69.5", engine.getResult(), ref.compute());
    }

    // 7. Relative gate & REV 3.10 LUFS-01 verification (10s @ -23 + 20s @ -40 -> -23.0643 LUFS)
    {
        IntegratedLoudness engine;
        IndependentExactReference ref;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        ref.prepare(48000.0, 2);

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

        feedBothSegmented(engine, ref, sig, &sig, 1024);
        const auto res = engine.getResult();
        MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
        MD_EXPECT_EQ(res.totalBlocks400ms, 297u);
        MD_EXPECT_EQ(res.absGatedBlockCount, 297u);
        MD_EXPECT_EQ(res.relGatedBlockCount, 100u);
        MD_EXPECT_NEAR(res.ungatedLufs, -27.6220, 0.01);
        MD_EXPECT_NEAR(res.relativeThresholdLufs, -37.6220, 0.01);
        MD_EXPECT_NEAR(res.integratedLufs, -23.0643, 0.01);
        tracker.recordComparison("Suite7_LUFS01_10s23_20s40", res, ref.compute());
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
            IndependentExactReference ref;
            MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
            ref.prepare(48000.0, 2);
            std::size_t allocs = 0;
            {
                md::test::AllocationGuard guard;
                feedPlanarFloat(engine, ch0, &ch1, kBlockSizes[idx]);
                allocs = guard.count();
            }
            MD_EXPECT_EQ(allocs, 0u);
            // Feed independent reference with same chunking
            std::size_t off = 0;
            while (off < ch0.size()) {
                const std::size_t blk = std::min(kBlockSizes[idx], ch0.size() - off);
                const float* p[2] = {ch0.data() + off, ch1.data() + off};
                ref.processChunk(p, blk, 2);
                off += blk;
            }
            const double val = engine.getIntegratedLoudness();
            tracker.recordComparison("Suite8_Chunk_" + std::to_string(kBlockSizes[idx]),
                                     engine.getResult(), ref.compute());
            if (idx == 0) {
                referenceLufs = val;
            } else {
                MD_EXPECT_EQ(val, referenceLufs);
            }
        }
    }

    // 9. All 6 supported sample rates + CalibrationInfo verification (no histogram fields)
    {
        constexpr std::array<double, 6> kRates{44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0};
        const double amp23 = stereoSineAmplitudeForLufs48k(-23.0, 997.0);
        for (const double sr : kRates) {
            IntegratedLoudness engine;
            IndependentExactReference ref;
            MD_EXPECT_TRUE(engine.prepare(sr, 2));
            ref.prepare(sr, 2);
            const LoudnessCalibrationInfo cal = engine.getCalibrationInfo();
            MD_EXPECT_EQ(cal.sampleRate, sr);
            MD_EXPECT_EQ(cal.channelCount, 2u);
            MD_EXPECT_EQ(cal.validatedBandMaxHz, 20000.0);
            MD_EXPECT_TRUE(!cal.highFrequencyExtendedCalibrated);
            MD_EXPECT_TRUE(cal.hasExtendedHighFrequencyRange == (sr > 48000.0));
            MD_EXPECT_EQ(cal.maxExactBlocks, IntegratedLoudness::kDefaultMaxExactBlocks);
            MD_EXPECT_NEAR(cal.maxSupportedDurationSeconds, 7200.0, 0.01);

            const std::size_t frames = static_cast<std::size_t>(std::llround(sr * 3.0));
            std::vector<double> sig;
            generateSine(sig, sr, 997.0, amp23, frames);
            feedBothSegmented(engine, ref, sig, &sig, 512);
            const auto res = engine.getResult();
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            MD_EXPECT_EQ(res.totalBlocks400ms, 27u);
            MD_EXPECT_NEAR(res.integratedLufs, -23.0, 0.01);
            tracker.recordComparison("Suite9_SR_" + std::to_string(static_cast<int>(sr)),
                                     res, ref.compute());
        }
    }

    // 10. Non-finite samples, denormals, extreme finite levels (> +130 LUFS valid!), double overflow -> NumericalError
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));

        std::vector<float> denL(48000, std::numeric_limits<float>::denorm_min());
        std::vector<float> denR(48000, -std::numeric_limits<float>::denorm_min());
        const float* dPtrs[2] = {denL.data(), denR.data()};
        engine.processBlock(dPtrs, denL.size(), 2);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::SilenceOrBelowGate);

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

        // Large finite values (+120 LUFS and +200 LUFS) remain exact and Valid (no artificial 130 LUFS cap)
        for (const double highLufs : {120.0, 150.0, 200.0}) {
            engine.reset();
            IndependentExactReference refHigh;
            refHigh.prepare(48000.0, 2);
            std::vector<double> hiSig;
            generateSine(hiSig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(highLufs), 48000 * 2);
            feedBothSegmented(engine, refHigh, hiSig, &hiSig, 512);
            MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
            MD_EXPECT_NEAR(engine.getIntegratedLoudness(), highLufs, 0.02);
            tracker.recordComparison("Suite10_ExtremeValid_" + std::to_string(static_cast<int>(highLufs)),
                                     engine.getResult(), refHigh.compute());
        }

        // True IEEE-754 double overflow (1e160^2 = +inf) -> NumericalError cleanly
        engine.reset();
        std::vector<double> extreme(4800, 1e160);
        const double* exPtrs[2] = {extreme.data(), extreme.data()};
        engine.processBlock(exPtrs, extreme.size(), 2);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::NumericalError);
        MD_EXPECT_TRUE(std::isinf(engine.getIntegratedLoudness()) && engine.getIntegratedLoudness() < 0.0);
        engine.reset();
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::NoMeasurementYet);
    }

    // 11. Configuration, Reconfiguration, Discontinuity & Explicit CapacityExceeded Policy
    {
        IntegratedLoudness engine;
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::InvalidConfiguration);
        MD_EXPECT_TRUE(!engine.prepare(22050.0, 2));
        MD_EXPECT_TRUE(!engine.prepare(48000.0, 0));
        MD_EXPECT_TRUE(!engine.prepare(48000.0, 6));
        MD_EXPECT_TRUE(!engine.prepare(48000.0, 2, 0));
        MD_EXPECT_TRUE(!engine.prepare(std::numeric_limits<double>::quiet_NaN(), 2));

        MD_EXPECT_TRUE(engine.prepare(48000.0, 2));
        std::vector<float> sig;
        generateSine(sig, 48000.0, 997.0, stereoSineAmplitudeForLufs48k(-23.0), 48000 * 2);
        const float* monoPtrs[1] = {sig.data()};
        engine.processBlock(monoPtrs, 512, 1);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::InvalidConfiguration);

        MD_EXPECT_TRUE(engine.prepare(96000.0, 1));
        generateSine(sig, 96000.0, 997.0, stereoSineAmplitudeForLufs48k(-23.0), 96000 * 2);
        feedPlanarFloat(engine, sig, nullptr, 512);
        MD_EXPECT_TRUE(engine.getMeasurementStatus() == MeasurementStatus::Valid);
        MD_EXPECT_NEAR(engine.getIntegratedLoudness(), -26.0103, 0.01);

        // 47 active hops = 44 active blocks; then 100 silent hops flush 3 overlap blocks + filter tail (<= 50) + >90 silent blocks (<= -70 LUFS excluded!)
        IntegratedLoudness capEngine;
        MD_EXPECT_TRUE(capEngine.prepare(48000.0, 2, 50));
        std::vector<double> activeHop(4800);
        generateSine(activeHop, 48000.0, 1000.0, stereoSineAmplitudeForLufs48k(-18.5, 1000.0), 4800);
        const double* hopPtrs[2] = {activeHop.data(), activeHop.data()};
        std::vector<double> silentHop(4800, 0.0);
        const double* silPtrs[2] = {silentHop.data(), silentHop.data()};

        for (int i = 0; i < 47; ++i) {
            capEngine.processBlock(hopPtrs, 4800, 2);
        }
        MD_EXPECT_EQ(capEngine.getResult().absGatedBlockCount, 44u);

        // 100 silent hops: transition blocks (3 overlap + filter decay) take <= 6 slots, remaining >90 silent blocks do NOT consume exact capacity
        for (int i = 0; i < 100; ++i) {
            capEngine.processBlock(silPtrs, 4800, 2);
        }
        auto resPreCap = capEngine.getResult();
        MD_EXPECT_TRUE(resPreCap.status == MeasurementStatus::Valid);
        MD_EXPECT_TRUE(!resPreCap.capacityExceeded);
        MD_EXPECT_TRUE(resPreCap.absGatedBlockCount <= 50u);

        // Top up cleanly to exact maxExactBlocks (50)
        capEngine.resetDiscontinuity();
        while (capEngine.getResult().absGatedBlockCount < 50u) {
            capEngine.processBlock(hopPtrs, 4800, 2);
        }
        auto res50 = capEngine.getResult();
        MD_EXPECT_TRUE(res50.status == MeasurementStatus::Valid);
        MD_EXPECT_TRUE(!res50.capacityExceeded);
        MD_EXPECT_EQ(res50.absGatedBlockCount, 50u);

        // Feeding 1 more hop produces block #51 -> CapacityExceeded with 0 heap allocations!
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            capEngine.processBlock(hopPtrs, 4800, 2);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        const auto capRes = capEngine.getResult();
        MD_EXPECT_TRUE(capRes.status == MeasurementStatus::CapacityExceeded);
        MD_EXPECT_TRUE(capRes.capacityExceeded);
        MD_EXPECT_TRUE(capEngine.isCapacityExceeded());
        MD_EXPECT_TRUE(std::isinf(capRes.integratedLufs) && capRes.integratedLufs < 0.0);
        MD_EXPECT_TRUE(std::isinf(capRes.ungatedLufs) && capRes.ungatedLufs < 0.0);
        MD_EXPECT_TRUE(std::isinf(capRes.relativeThresholdLufs) && capRes.relativeThresholdLufs < 0.0);
        MD_EXPECT_EQ(capRes.relGatedBlockCount, 0u);

        // reset() recovers cleanly with zero allocations
        {
            md::test::AllocationGuard guard;
            capEngine.reset();
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        MD_EXPECT_TRUE(capEngine.getMeasurementStatus() == MeasurementStatus::NoMeasurementYet);
        MD_EXPECT_TRUE(!capEngine.isCapacityExceeded());

        // resetDiscontinuity() preserves committed gating history while resetting active window
        for (int i = 0; i < 20; ++i) {
            capEngine.processBlock(hopPtrs, 4800, 2);
        }
        const uint64_t blocksBefore = capEngine.getResult().absGatedBlockCount;
        MD_EXPECT_EQ(blocksBefore, 17u);
        capEngine.resetDiscontinuity();
        MD_EXPECT_EQ(capEngine.getResult().absGatedBlockCount, blocksBefore);
        MD_EXPECT_NEAR(capEngine.getIntegratedLoudness(), -18.5, 0.02);
        capEngine.processBlock(hopPtrs, 4800, 2);
        capEngine.processBlock(hopPtrs, 4800, 2); // 200 ms < 400 ms after discontinuity
        MD_EXPECT_EQ(capEngine.getResult().absGatedBlockCount, blocksBefore);
    }

    // 12. Dense Frequency Sweep & Pole Stability Verification Across All 6 Sample Rates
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
                      << " | Stage 2 Margin: " << std::setw(6) << p2.stabilityMargin << "\n";

            MD_EXPECT_TRUE(maxDevDb <= 0.010);
        }
    }

    // 13. Adversarial Threshold-Straddling & Tight-Clustering Tests (Independent Reference Match)
    {
        std::cout << "\n--- Adversarial Exact Relative Gating Tests ---\n";

        // 13a. Tight separation around relative threshold (-25.006 vs -25.004 LUFS)
        {
            std::vector<double> seq;
            seq.reserve(2534);
            seq.insert(seq.end(), 1534, -13.0);
            seq.insert(seq.end(), 500, -25.006);
            seq.insert(seq.end(), 500, -25.004);
            const auto summary = runHopLevelSequence("13a_TightSeparation", seq, 48000.0, 512, tracker);
            std::cout << "  13a Tight Separation: DUT=" << std::setprecision(10) << summary.dutLufs
                      << ", Ref=" << summary.refLufs << ", Delta=" << std::scientific << summary.deltaLu
                      << " LU (abs=" << summary.absCount << ", rel=" << summary.relCount << ")\n";
        }

        // 13b. Thousands of blocks tightly clustered right across the relative threshold
        {
            std::vector<double> seq;
            seq.reserve(4534);
            seq.insert(seq.end(), 1534, -13.0);
            // 3000 blocks spanning [-27.450, -27.350] LUFS (~0.000033 LU spacing) cut by threshold near ~-27.41 LUFS
            for (int i = 0; i < 3000; ++i) {
                const double frac = static_cast<double>(i) / 2999.0;
                seq.push_back(-27.450 + frac * 0.100);
            }
            const auto summary = runHopLevelSequence("13b_DenseThresholdCluster_4534", seq, 48000.0, 256, tracker);
            MD_EXPECT_TRUE(summary.relCount > 1534u && summary.relCount < summary.absCount);
            std::cout << "  13b Dense Cluster (4534 hops, 0.10 LU / 0.000033 LU-step cut): Delta=" << std::scientific
                      << summary.deltaLu << " LU (abs=" << summary.absCount << ", rel=" << summary.relCount << ")\n";
        }

        // 13c. Single block surviving / single block excluded / nearly all below / nearly all above
        {
            std::vector<double> nearlyAllBelow(1000, -35.0);
            nearlyAllBelow[500] = -5.0; // 1 dominant peak sets high relative threshold, excluding ~995 quiet blocks
            const auto s1 = runHopLevelSequence("13c_SingleDominantBlock", nearlyAllBelow, 48000.0, 512, tracker);

            std::vector<double> nearlyAllAbove(1000, -18.0);
            nearlyAllAbove[500] = -60.0; // single quiet dip excluded by relative gate
            const auto s2 = runHopLevelSequence("13c_SingleExcludedDip", nearlyAllAbove, 48000.0, 512, tracker);

            // Large population just below (-24.0001) vs large population just above (-23.9999) driven by loud blocks
            std::vector<double> balancedSplit;
            balancedSplit.insert(balancedSplit.end(), 1000, -12.0);
            balancedSplit.insert(balancedSplit.end(), 1000, -24.0001);
            balancedSplit.insert(balancedSplit.end(), 1000, -23.9999);
            const auto s3 = runHopLevelSequence("13c_BalancedSplit", balancedSplit, 48000.0, 512, tracker);

            std::cout << "  13c Edge Populations: SinglePeak Delta=" << std::scientific << s1.deltaLu
                      << ", SingleDip Delta=" << s2.deltaLu
                      << ", BalancedSplit Delta=" << s3.deltaLu << "\n";
        }

        // 13d. Bimodal disparate energies (+120 LUFS burst + -65 LUFS quiet bed -> tests Neumaier summation!)
        {
            std::vector<double> bimodal(5000, -65.0);
            bimodal[100] = 120.0; // interior burst early in stream
            const auto s1 = runHopLevelSequence("13d_ExtremeDynamicRange_120_vs_-65", bimodal, 48000.0, 512, tracker);

            // Reversed order (tiny blocks first, huge burst at hop 4899) -> identical 4-block overlap & exact match
            std::vector<double> bimodalRev(bimodal.rbegin(), bimodal.rend());
            const auto s2 = runHopLevelSequence("13d_ExtremeDynamicRange_Reversed", bimodalRev, 48000.0, 512, tracker);
            MD_EXPECT_NEAR(s1.dutLufs, s2.dutLufs, 1e-9);
            std::cout << "  13d Extreme Bimodal (+120 vs -65 LUFS): Delta=" << std::scientific << s1.deltaLu
                      << " LU (Order invariance delta=" << std::abs(s1.dutLufs - s2.dutLufs) << ")\n";
        }

        // 13e. High-level (> +80 LUFS & > +130 LUFS) multi-population gating without any overflow approximation
        {
            std::vector<double> seq1;
            seq1.insert(seq1.end(), 1024, 85.0);
            seq1.insert(seq1.end(), 1024, 95.0);
            const auto s1 = runHopLevelSequence("13e_HighLevel_2048", seq1, 48000.0, 512, tracker);

            std::vector<double> seq2;
            seq2.insert(seq2.end(), 5000, 82.0);
            seq2.insert(seq2.end(), 5001, 105.0);
            const auto s2 = runHopLevelSequence("13e_HighLevel_10001", seq2, 48000.0, 512, tracker);

            std::vector<double> seq3;
            seq3.insert(seq3.end(), 500, 140.0);
            seq3.insert(seq3.end(), 500, 165.0);
            const auto s3 = runHopLevelSequence("13e_SuperDomain_140_165", seq3, 48000.0, 512, tracker);

            std::cout << "  13e High-Level Exact Gating: 2048blk Delta=" << std::scientific << s1.deltaLu
                      << ", 10001blk Delta=" << s2.deltaLu
                      << ", 140/165LUFS Delta=" << s3.deltaLu << "\n";
        }
    }

    // 14. Reproducible Randomized Distribution Tests (Fixed Seed Printed)
    {
        constexpr uint64_t kFixedSeed = 0x5EED20260401ULL;
        std::cout << "\n--- Reproducible Randomized Distributions (Seed=0x" << std::hex << kFixedSeed << std::dec << ") ---\n";
        std::mt19937_64 rng(kFixedSeed);

        // 14a. Uniform [-65.0, 0.0] LUFS (2,000 hops)
        {
            std::uniform_real_distribution<double> u(-65.0, 0.0);
            std::vector<double> seq(2000);
            for (double& v : seq) v = u(rng);
            const auto s = runHopLevelSequence("14a_RandomUniform_2000", seq, 48000.0, 333, tracker);
            std::cout << "  14a Uniform [-65, 0] (2,000 hops): Delta=" << std::scientific << s.deltaLu << " LU\n";
        }

        // 14b. Gaussian-like N(-24.0, 8.0) LUFS (3,000 hops)
        {
            std::normal_distribution<double> g(-24.0, 8.0);
            std::vector<double> seq(3000);
            for (double& v : seq) v = std::clamp(g(rng), -75.0, 3.0);
            const auto s = runHopLevelSequence("14b_RandomGaussian_3000", seq, 48000.0, 777, tracker);
            std::cout << "  14b Gaussian N(-24, 8) (3,000 hops): Delta=" << std::scientific << s.deltaLu << " LU\n";
        }

        // 14c. Bimodal + Silence Gaps + Tight Relative Threshold Cluster (4,000 hops)
        {
            std::uniform_real_distribution<double> p(0.0, 1.0);
            std::uniform_real_distribution<double> tight(-24.502, -24.498);
            std::vector<double> seq(4000);
            for (double& v : seq) {
                const double r = p(rng);
                if (r < 0.15) v = -std::numeric_limits<double>::infinity(); // digital silence
                else if (r < 0.45) v = tight(rng); // dense cluster straddling ~-24.5 LUFS
                else if (r < 0.85) v = -14.5;
                else v = -42.0;
            }
            const auto s = runHopLevelSequence("14c_RandomBimodalCluster_4000", seq, 48000.0, 128, tracker);
            std::cout << "  14c Bimodal + Silence + Tight Cluster (4,000 hops): Delta=" << std::scientific << s.deltaLu << " LU\n";
        }

        // 14d. Highly Skewed Exponential-like + Extreme Valid Levels (2,500 hops)
        {
            std::exponential_distribution<double> ex(0.25);
            std::vector<double> seq(2500);
            for (double& v : seq) {
                v = std::clamp(10.0 - ex(rng) * 3.0, -75.0, 10.0);
            }
            const auto s = runHopLevelSequence("14d_RandomSkewed_2500", seq, 48000.0, 64, tracker);
            std::cout << "  14d Skewed Distribution (2,500 hops): Delta=" << std::scientific << s.deltaLu << " LU\n";
        }
    }

    // 15. Scale Verification: 1,000 / 10,000 / 50,000 / 72,000 (Exact Full Capacity) / 72,001 (CapacityExceeded)
    {
        std::cout << "\n--- Scale & Full-Capacity Boundary Tests (1k, 10k, 50k, 72k Exact, 72k+1 Exceeded) ---\n";
        constexpr std::size_t kHop = 4800; // 100 ms @ 48 kHz
        std::vector<double> hopA(kHop), hopB(kHop);
        for (std::size_t i = 0; i < kHop; ++i) {
            const double t = static_cast<double>(i) / 48000.0;
            const double s = std::sin(2.0 * std::numbers::pi * 1000.0 * t);
            hopA[i] = stereoSineAmplitudeForLufs48k(-14.0, 1000.0) * s;
            hopB[i] = stereoSineAmplitudeForLufs48k(-30.0, 1000.0) * s;
        }
        const double* ptrA[2] = {hopA.data(), hopA.data()};
        const double* ptrB[2] = {hopB.data(), hopB.data()};

        auto testScale = [&](uint64_t targetBlocks, const std::string& label) {
            IntegratedLoudness dut;
            IndependentExactReference ref;
            MD_EXPECT_TRUE(dut.prepare(48000.0, 2)); // default maxExactBlocks = 72000
            ref.prepare(48000.0, 2);

            // Need targetBlocks + 3 hops to yield exact targetBlocks 400ms blocks
            const uint64_t totalHops = targetBlocks + 3u;
            const uint64_t loudHops = totalHops / 2u;
            for (uint64_t h = 0; h < totalHops; ++h) {
                const double* const* p = (h < loudHops) ? ptrA : ptrB;
                dut.processBlock(p, kHop, 2);
                ref.processChunk(p, kHop, 2);
            }
            const auto res = dut.getResult();
            const auto refRes = ref.compute();
            MD_EXPECT_EQ(res.absGatedBlockCount, targetBlocks);
            MD_EXPECT_TRUE(!res.capacityExceeded);
            MD_EXPECT_TRUE(res.status == MeasurementStatus::Valid);
            tracker.recordComparison(label, res, refRes);
            std::cout << "  Scale " << std::setw(5) << targetBlocks << " blocks: LUTS=" << std::fixed
                      << std::setprecision(6) << res.integratedLufs << " | Delta=" << std::scientific
                      << std::abs(res.integratedLufs - refRes.integratedLufs) << " LU\n";
            return dut;
        };

        testScale(1000u, "15_Scale_1000");
        testScale(10000u, "15_Scale_10000");
        testScale(50000u, "15_Scale_50000");
        IntegratedLoudness fullCap = testScale(72000u, "15_Scale_72000_ExactCap");

        // Now feed exactly 1 more active hop (block 72,001 > maxExactBlocks = 72,000) -> CapacityExceeded!
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            fullCap.processBlock(ptrA, kHop, 2);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        const auto overRes = fullCap.getResult();
        MD_EXPECT_TRUE(overRes.status == MeasurementStatus::CapacityExceeded);
        MD_EXPECT_TRUE(overRes.capacityExceeded);
        MD_EXPECT_EQ(overRes.absGatedBlockCount, 72001u);
        MD_EXPECT_TRUE(std::isinf(overRes.integratedLufs) && overRes.integratedLufs < 0.0);
        std::cout << "  Scale 72001 blocks: CapacityExceeded latched cleanly (0 allocations, -inf LUFS)\n";
    }

    // 16. Boundary Precision & Exact Gate Inequality Tests
    {
        // Exact -70 LUFS energy threshold check
        const double absThresh = IntegratedLoudness::lufsToEnergy(-70.0);
        const double justBelow = std::nextafter(absThresh, 0.0);
        const double justAbove = std::nextafter(absThresh, 1.0);
        MD_EXPECT_NEAR(IntegratedLoudness::energyToLufs(absThresh), -70.0, 1e-13);
        MD_EXPECT_TRUE(justBelow < absThresh);
        MD_EXPECT_TRUE(justAbove > absThresh);

        // Steady-state sine calibrated very close to -70.00000 LUFS and relative gate
        IntegratedLoudness dut;
        IndependentExactReference ref;
        MD_EXPECT_TRUE(dut.prepare(48000.0, 2));
        ref.prepare(48000.0, 2);

        std::vector<double> sig;
        generateSine(sig, 48000.0, 1000.0, stereoSineAmplitudeForLufs48k(-69.9999, 1000.0), 48000 * 2);
        feedBothSegmented(dut, ref, sig, &sig, 512);
        MD_EXPECT_TRUE(dut.getMeasurementStatus() == MeasurementStatus::Valid);
        tracker.recordComparison("16_JustAbove_-70LUFS", dut.getResult(), ref.compute());
    }

    std::cout << "\n================================================================================\n";
    std::cout << "Independent Reference Verification Summary:\n";
    std::cout << "  Total exact-reference comparisons : " << tracker.totalComparisons << "\n";
    std::cout << "  Max observed delta                : " << std::scientific << std::setprecision(6)
              << tracker.maxObservedDeltaLu << " LU (Case: " << tracker.maxDeltaCaseName << ")\n";
    std::cout << "================================================================================\n";

    if (md::test::gFailures == 0) {
        std::cout << "\n[PASS] test_integrated_loudness (All 16 test suites passed successfully)\n";
        return 0;
    }
    std::cerr << "\n[FAIL] test_integrated_loudness had " << md::test::gFailures << " failures\n";
    return 1;
}
