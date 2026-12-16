#define MD_ENABLE_ALLOC_HOOK
#include "dsp/TruePeak.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

namespace {

// Independent naive direct 48-tap prototype convolution oracle (4x zero-stuffed).
double naiveBs1770TruePeakMono(const std::vector<double>& input) {
    const auto& coeffs = md::dsp::TruePeak::polyphaseCoeffs();
    std::array<double, 48> h{};
    for (std::size_t m = 0; m < 12; ++m) {
        for (std::size_t p = 0; p < 4; ++p) {
            h[4 * m + p] = coeffs[p][m];
        }
    }

    // Zero-stuff by 4x: upsampled[4*n] = input[n], others 0.
    std::vector<double> upsampled(input.size() * 4, 0.0);
    for (std::size_t n = 0; n < input.size(); ++n) {
        upsampled[4 * n] = input[n];
    }

    double peak = 0.0;
    for (double x : input) {
        peak = std::max(peak, std::abs(x));
    }
    for (std::size_t k = 0; k < upsampled.size(); ++k) {
        double acc = 0.0;
        for (std::size_t j = 0; j < 48; ++j) {
            if (k >= j) {
                acc += h[j] * upsampled[k - j];
            }
        }
        peak = std::max(peak, std::abs(acc));
    }
    return peak;
}

void feedMonoDouble(md::dsp::TruePeak& tp, const std::vector<double>& ch0, std::size_t blockSize) {
    std::size_t pos = 0;
    while (pos < ch0.size()) {
        const std::size_t n = std::min(blockSize, ch0.size() - pos);
        const double* ptrs[1] = {ch0.data() + pos};
        tp.processBlock(ptrs, n, 1);
        pos += n;
    }
}

void feedStereoFloat(md::dsp::TruePeak& tp,
                     const std::vector<float>& ch0,
                     const std::vector<float>& ch1,
                     std::size_t blockSize) {
    std::size_t pos = 0;
    while (pos < ch0.size()) {
        const std::size_t n = std::min(blockSize, ch0.size() - pos);
        const float* ptrs[2] = {ch0.data() + pos, ch1.data() + pos};
        tp.processBlock(ptrs, n, 2);
        pos += n;
    }
}

void testInvalidConfigsAndInitialStates() {
    md::dsp::TruePeak tp;
    MD_EXPECT_TRUE(!tp.isPrepared());
    MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::InvalidConfiguration);
    MD_EXPECT_TRUE(std::isinf(tp.getMaxTruePeakDbtp()) && tp.getMaxTruePeakDbtp() < 0.0);

    // Unsupported sample rates & channel counts
    MD_EXPECT_TRUE(!tp.prepare(22050.0, 2));
    MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::InvalidConfiguration);
    MD_EXPECT_TRUE(!tp.prepare(44099.0, 2));
    MD_EXPECT_TRUE(!tp.prepare(0.0, 2));
    MD_EXPECT_TRUE(!tp.prepare(std::numeric_limits<double>::quiet_NaN(), 2));
    MD_EXPECT_TRUE(!tp.prepare(48000.0, 0));
    MD_EXPECT_TRUE(!tp.prepare(48000.0, 3));

    // Runtime null pointers or mismatched channel count transition to InvalidConfiguration
    MD_EXPECT_TRUE(tp.prepare(48000.0, 2));
    MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::NoMeasurementYet);
    const std::array<float, 8> z{};
    const float* onePtr[2] = {z.data(), nullptr};
    tp.processBlock(onePtr, 8, 1); // wrong channel count
    MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::InvalidConfiguration);

    MD_EXPECT_TRUE(tp.prepare(48000.0, 2));
    tp.processBlock(onePtr, 8, 2); // null channel 1 pointer
    MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::InvalidConfiguration);

    MD_EXPECT_TRUE(tp.prepare(48000.0, 2));
    tp.processBlock(static_cast<const float* const*>(nullptr), 8, 2);
    MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::InvalidConfiguration);
}

void testAllSupportedRatesAndZeroAllocations() {
    for (double sr : md::dsp::TruePeak::kSupportedSampleRates) {
        for (std::size_t ch = 1; ch <= 2; ++ch) {
            md::dsp::TruePeak tp;
            MD_EXPECT_TRUE(tp.prepare(sr, ch));
            MD_EXPECT_TRUE(tp.getMeasurementStatus() == md::dsp::MeasurementStatus::NoMeasurementYet);

            std::vector<float> a(512, 0.0f);
            std::vector<float> b(512, 0.0f);
            for (std::size_t i = 0; i < 512; ++i) {
                a[i] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 1000.0 *
                                                          static_cast<double>(i) / sr));
                b[i] = -a[i];
            }
            const float* ptrs[2] = {a.data(), b.data()};

            {
                md::test::AllocationGuard guard;
                tp.processBlock(ptrs, 512, ch);
                const auto res = tp.getResult();
                (void)tp.getMaxTruePeakDbtp();
                tp.resetDiscontinuity();
                tp.reset();
                MD_EXPECT_EQ(guard.count(), static_cast<std::size_t>(0));
                MD_EXPECT_TRUE(res.status == md::dsp::MeasurementStatus::Valid);
            }
        }
    }
}

void testCanonicalSignalsAndOracle() {
    // 1. Digital silence -> SilenceOrBelowGate (-inf dBTP)
    {
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 2));
        std::vector<float> zero(2048, 0.0f);
        feedStereoFloat(tp, zero, zero, 512);
        const auto res = tp.getResult();
        MD_EXPECT_TRUE(res.status == md::dsp::MeasurementStatus::SilenceOrBelowGate);
        MD_EXPECT_EQ(res.maxTruePeakLinear, 0.0);
        MD_EXPECT_TRUE(std::isinf(res.maxTruePeakDbtp) && res.maxTruePeakDbtp < 0.0);
    }

    // 2. Unit impulses (+1.0 and -1.0), exact match against direct 48-tap oracle
    for (double val : {1.0, -1.0, 0.5, -0.25}) {
        std::vector<double> sig(64, 0.0);
        sig[20] = val;
        const double expectedLin = naiveBs1770TruePeakMono(sig);
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 1));
        feedMonoDouble(tp, sig, 64);
        const auto res = tp.getResult();
        MD_EXPECT_TRUE(res.status == md::dsp::MeasurementStatus::Valid);
        MD_EXPECT_NEAR(res.maxTruePeakLinear, expectedLin, 1e-12);
        MD_EXPECT_NEAR(res.maxTruePeakLinear, std::abs(val), 1e-12);
    }

    // 3. Fs/4 sine at +pi/4 phase: sample peak = -3.0103 dBFS (0.707107), True Peak ~ +0.0826 dBTP (> +3.0 dB overshoot!)
    {
        const std::size_t N = 2048;
        std::vector<double> sig(N, 0.0);
        double samplePeak = 0.0;
        for (std::size_t n = 0; n < N - 32; ++n) {
            sig[n] = std::sin(2.0 * std::numbers::pi * 0.25 * static_cast<double>(n) +
                              std::numbers::pi / 4.0);
            samplePeak = std::max(samplePeak, std::abs(sig[n]));
        }
        const double expectedLin = naiveBs1770TruePeakMono(sig);
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 1));
        feedMonoDouble(tp, sig, 128);
        const auto res = tp.getResult();
        MD_EXPECT_NEAR(samplePeak, std::sqrt(0.5), 1e-12);
        MD_EXPECT_NEAR(res.maxTruePeakLinear, expectedLin, 1e-12);
        MD_EXPECT_TRUE(res.maxTruePeakDbtp > 0.0 && res.maxTruePeakDbtp < 0.15);
        MD_EXPECT_TRUE(res.overshootSampleCount > 0u);
    }

    // 4. Normalized {+1, +1, -1, -1} Fs/4 square wave: sample peak 0.0 dBFS, True Peak ~ +3.0929 dBTP
    {
        std::vector<double> sig(1024, 0.0);
        const std::array<double, 4> pat{1.0, 1.0, -1.0, -1.0};
        for (std::size_t n = 0; n < 960; ++n) {
            sig[n] = pat[n % 4];
        }
        const double expectedLin = naiveBs1770TruePeakMono(sig);
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 1));
        feedMonoDouble(tp, sig, 64);
        const auto res = tp.getResult();
        MD_EXPECT_NEAR(res.maxTruePeakLinear, expectedLin, 1e-12);
        MD_EXPECT_NEAR(res.maxTruePeakDbtp, 20.0 * std::log10(1.427734375), 1e-6);
    }

    // 5. Negative overshoot {-1, -1, +1, +1} -> identical positive magnitude
    {
        std::vector<double> sig(512, 0.0);
        const std::array<double, 4> pat{-1.0, -1.0, 1.0, 1.0};
        for (std::size_t n = 0; n < 480; ++n) {
            sig[n] = pat[n % 4];
        }
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 1));
        feedMonoDouble(tp, sig, 32);
        MD_EXPECT_NEAR(tp.getMaxTruePeakDbtp(), 20.0 * std::log10(1.427734375), 1e-6);
    }

    // 6. Steady-state DC (+0.5 ramped gently over 256 samples to avoid step overshoot) -> +0.5 * 1.0015869140625
    {
        std::vector<double> sig(512, 0.5);
        for (std::size_t i = 0; i < 256; ++i) {
            sig[i] = 0.5 * 0.5 * (1.0 - std::cos(std::numbers::pi * static_cast<double>(i) / 256.0));
        }
        const double expectedLin = naiveBs1770TruePeakMono(sig);
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 1));
        feedMonoDouble(tp, sig, 64);
        MD_EXPECT_NEAR(tp.getResult().maxTruePeakLinear, expectedLin, 1e-12);
        MD_EXPECT_NEAR(tp.getResult().maxTruePeakLinear, 0.5 * 1.0015869140625, 1e-5);
    }

    // 7. Arbitrary multi-frequency stereo signal invariance against naive oracle
    {
        std::mt19937 rng(42);
        std::uniform_real_distribution<double> dist(-0.6, 0.6);
        std::vector<double> chL(2000), chR(2000);
        for (std::size_t i = 0; i < chL.size(); ++i) {
            chL[i] = dist(rng);
            chR[i] = 0.35 * dist(rng);
        }
        const double oracleL = naiveBs1770TruePeakMono(chL);
        const double oracleR = naiveBs1770TruePeakMono(chR);

        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(96000.0, 2));
        std::size_t pos = 0;
        const std::array<std::size_t, 5> segs{1, 7, 63, 255, 513};
        std::size_t k = 0;
        while (pos < chL.size()) {
            const std::size_t n = std::min(segs[k % segs.size()], chL.size() - pos);
            const double* ptrs[2] = {chL.data() + pos, chR.data() + pos};
            tp.processBlock(ptrs, n, 2);
            pos += n;
            ++k;
        }
        const auto res = tp.getResult();
        MD_EXPECT_NEAR(res.channelMaxTruePeakLinear[0], oracleL, 1e-12);
        MD_EXPECT_NEAR(res.channelMaxTruePeakLinear[1], oracleR, 1e-12);
        MD_EXPECT_NEAR(res.maxTruePeakLinear, std::max(oracleL, oracleR), 1e-12);
    }
}

void testBlockSegmentationAndDelayBoundaryInvariance() {
    // Signal with overshoot impulse right at sample boundaries 1, 63, 64, 511, 512, 1024
    const std::size_t N = 2048;
    std::vector<double> l(N, 0.0), r(N, 0.0);
    for (std::size_t n = 0; n < N; ++n) {
        l[n] = 0.2 * std::sin(2.0 * std::numbers::pi * 1200.0 * static_cast<double>(n) / 48000.0);
        r[n] = 0.4 * std::cos(2.0 * std::numbers::pi * 11997.0 * static_cast<double>(n) / 48000.0);
    }
    // Split {+0.8, +0.8, -0.8, -0.8} right across index 63/64 and 511/512
    l[62] = 0.8; l[63] = 0.8; l[64] = -0.8; l[65] = -0.8;
    r[510] = -0.85; r[511] = -0.85; r[512] = 0.85; r[513] = 0.85;

    md::dsp::TruePeak refTp;
    MD_EXPECT_TRUE(refTp.prepare(48000.0, 2));
    {
        const double* ptrs[2] = {l.data(), r.data()};
        refTp.processBlock(ptrs, N, 2);
    }
    const auto refRes = refTp.getResult();

    for (std::size_t blk : {std::size_t{1}, std::size_t{13}, std::size_t{64}, std::size_t{512}, std::size_t{1024}}) {
        md::dsp::TruePeak tp;
        MD_EXPECT_TRUE(tp.prepare(48000.0, 2));
        std::size_t pos = 0;
        while (pos < N) {
            const std::size_t n = std::min(blk, N - pos);
            const double* ptrs[2] = {l.data() + pos, r.data() + pos};
            tp.processBlock(ptrs, n, 2);
            pos += n;
        }
        const auto res = tp.getResult();
        MD_EXPECT_NEAR(res.maxTruePeakDbtp, refRes.maxTruePeakDbtp, 1e-12);
        MD_EXPECT_NEAR(res.channelMaxTruePeakLinear[0], refRes.channelMaxTruePeakLinear[0], 1e-12);
        MD_EXPECT_NEAR(res.channelMaxTruePeakLinear[1], refRes.channelMaxTruePeakLinear[1], 1e-12);
    }
}

void testFloat32VsDoubleQuantizationDelta() {
    for (double amp : {1.0, 0.5, 0.001, 1e-5}) {
        const std::size_t N = 2048;
        std::vector<double> d0(N, 0.0);
        std::vector<float> f0(N, 0.0f);
        for (std::size_t n = 0; n < N - 24; ++n) {
            d0[n] = amp * std::sin(2.0 * std::numbers::pi * 0.249 * static_cast<double>(n) + 0.37);
            f0[n] = static_cast<float>(d0[n]);
        }

        md::dsp::TruePeak tpD, tpF;
        MD_EXPECT_TRUE(tpD.prepare(48000.0, 1));
        MD_EXPECT_TRUE(tpF.prepare(48000.0, 1));
        const double* dp[1] = {d0.data()};
        const float* fp[1] = {f0.data()};
        tpD.processBlock(dp, N, 1);
        tpF.processBlock(fp, N, 1);
        const double delta = std::abs(tpD.getMaxTruePeakDbtp() - tpF.getMaxTruePeakDbtp());
        MD_EXPECT_TRUE(delta < 1e-5);
    }
}

void testDiscontinuityResetAndNonFiniteHandling() {
    // 1. Discontinuity clears delay line so {+1,+1} before gap and {-1,-1} after gap
    // do NOT synthesize a {+1,+1,-1,-1} +3.09 dBTP phantom overshoot!
    md::dsp::TruePeak tp;
    MD_EXPECT_TRUE(tp.prepare(48000.0, 1));
    std::vector<double> pre{0.8, 0.8};
    std::vector<double> post{-0.8, -0.8, -0.8};
    const double* pPre[1] = {pre.data()};
    const double* pPost[1] = {post.data()};
    tp.processBlock(pPre, pre.size(), 1);
    const double peakBeforeDisc = tp.getResult().maxTruePeakLinear;
    MD_EXPECT_TRUE(peakBeforeDisc >= 0.8 && peakBeforeDisc < 1.0);

    tp.resetDiscontinuity();
    tp.processBlock(pPost, post.size(), 1);
    // Session max preserved, and no phantom >1.0 step overshoot formed across discontinuity!
    MD_EXPECT_TRUE(tp.getResult().maxTruePeakLinear >= peakBeforeDisc);
    MD_EXPECT_TRUE(tp.getResult().maxTruePeakLinear < 1.0);

    // 2. Non-finite sample sanitization preserves subsequent valid audio
    tp.reset();
    std::vector<float> dirty(256, 0.25f);
    dirty[10] = std::numeric_limits<float>::quiet_NaN();
    dirty[20] = std::numeric_limits<float>::infinity();
    dirty[30] = -std::numeric_limits<float>::infinity();
    const float* dPtr[1] = {dirty.data()};
    tp.processBlock(dPtr, dirty.size(), 1);
    const auto dirtyRes = tp.getResult();
    MD_EXPECT_TRUE(dirtyRes.status == md::dsp::MeasurementStatus::Valid);
    MD_EXPECT_EQ(dirtyRes.nonFiniteSampleCount, static_cast<uint64_t>(3));
    MD_EXPECT_TRUE(std::isfinite(dirtyRes.maxTruePeakDbtp));
}

} // namespace

int main() {
    testInvalidConfigsAndInitialStates();
    testAllSupportedRatesAndZeroAllocations();
    testCanonicalSignalsAndOracle();
    testBlockSegmentationAndDelayBoundaryInvariance();
    testFloat32VsDoubleQuantizationDelta();
    testDiscontinuityResetAndNonFiniteHandling();
    if (md::test::gFailures != 0) {
        return 1;
    }
    std::cout << "[PASS] test_true_peak\n";
    return 0;
}
