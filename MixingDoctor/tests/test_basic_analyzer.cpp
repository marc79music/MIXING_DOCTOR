#define MD_ENABLE_ALLOC_HOOK
#include "md/BasicAnalyzer.hpp"
#include "TestHarness.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <vector>

int main() {
    using namespace md;

    constexpr double kSampleRate = 48000.0;
    constexpr std::size_t kNumSamples = 4096;

    // 1. Silence test (including -0.0f)
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        std::vector<float> zerosL(2048, 0.0f);
        std::vector<float> zerosR(2048, -0.0f);
        const float* ptrs[2] = {zerosL.data(), zerosR.data()};

        AnalysisResult res{};
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            analyzer.pushSamples(ptrs, 2, 2048);
            analyzer.computeResult(res);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        MD_EXPECT_TRUE(res.isSilent);
        MD_EXPECT_TRUE(res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.hasValidSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Silent);
        MD_EXPECT_NEAR(res.rmsDb[0], -120.0f, 0.01f);
        MD_EXPECT_NEAR(res.rmsDb[1], -120.0f, 0.01f);
        MD_EXPECT_NEAR(res.peakDb[0], -120.0f, 0.01f);
        MD_EXPECT_NEAR(res.peakDb[1], -120.0f, 0.01f);
    }

    // 2. Identical L/R sine waves (-12.0 dBFS @ 1250 Hz, band 5 [1000, 2000) Hz)
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        const float amplitude = std::pow(10.0f, -12.0f / 20.0f);
        std::vector<float> sineL(kNumSamples);
        std::vector<float> sineR(kNumSamples);

        for (std::size_t i = 0; i < kNumSamples; ++i) {
            const double phase = 2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate;
            const float v = amplitude * static_cast<float>(std::sin(phase));
            sineL[i] = v;
            sineR[i] = v;
        }

        const float* ptrs[2] = {sineL.data(), sineR.data()};
        AnalysisResult res{};
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            analyzer.pushSamples(ptrs, 2, kNumSamples);
            analyzer.computeResult(res);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        MD_EXPECT_TRUE(!res.isSilent);
        MD_EXPECT_TRUE(res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Fresh);
        MD_EXPECT_NEAR(res.peakDb[0], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.peakDb[1], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[0], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[1], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -15.01f, 0.35f);
        MD_EXPECT_TRUE(res.bandEnergyDb[5] > res.bandEnergyDb[1] + 40.0f);
        MD_EXPECT_TRUE(res.bandEnergyDb[5] > res.bandEnergyDb[7] + 40.0f);
    }

    // 3. Identical sine waves with opposite polarity (L = +sin, R = -sin) -> no cancellation
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        const float amplitude = std::pow(10.0f, -12.0f / 20.0f);
        std::vector<float> sineL(kNumSamples);
        std::vector<float> sineR(kNumSamples);

        for (std::size_t i = 0; i < kNumSamples; ++i) {
            const double phase = 2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate;
            const float v = amplitude * static_cast<float>(std::sin(phase));
            sineL[i] = v;
            sineR[i] = -v;
        }

        const float* ptrs[2] = {sineL.data(), sineR.data()};
        AnalysisResult res{};
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            analyzer.pushSamples(ptrs, 2, kNumSamples);
            analyzer.computeResult(res);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        MD_EXPECT_TRUE(!res.isSilent);
        MD_EXPECT_TRUE(res.hasNewSpectrum);
        MD_EXPECT_NEAR(res.peakDb[0], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.peakDb[1], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[0], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[1], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -15.01f, 0.35f);
        MD_EXPECT_TRUE(res.bandEnergyDb[5] > res.bandEnergyDb[1] + 40.0f);
    }

    // 4. Different frequencies in L (180 Hz @ -6 dBFS) and R (3000 Hz @ -18 dBFS)
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        const float ampL = std::pow(10.0f, -6.0f / 20.0f);
        const float ampR = std::pow(10.0f, -18.0f / 20.0f);
        std::vector<float> bufL(kNumSamples);
        std::vector<float> bufR(kNumSamples);

        for (std::size_t i = 0; i < kNumSamples; ++i) {
            bufL[i] = ampL * static_cast<float>(std::sin(2.0 * std::numbers::pi * 180.0 * static_cast<double>(i) / kSampleRate));
            bufR[i] = ampR * static_cast<float>(std::sin(2.0 * std::numbers::pi * 3000.0 * static_cast<double>(i) / kSampleRate));
        }

        const float* ptrs[2] = {bufL.data(), bufR.data()};
        AnalysisResult res{};
        analyzer.pushSamples(ptrs, 2, kNumSamples);
        analyzer.computeResult(res);

        MD_EXPECT_NEAR(res.peakDb[0], -6.0f, 0.05f);
        MD_EXPECT_NEAR(res.peakDb[1], -18.0f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[0], -9.01f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[1], -21.01f, 0.05f);

        MD_EXPECT_NEAR(res.bandEnergyDb[2], -12.02f, 0.35f);
        MD_EXPECT_NEAR(res.bandEnergyDb[6], -24.02f, 0.35f);
        MD_EXPECT_TRUE(res.bandEnergyDb[2] > res.bandEnergyDb[4] + 30.0f);
        MD_EXPECT_TRUE(res.bandEnergyDb[6] > res.bandEnergyDb[4] + 20.0f);
    }

    // 5. Mono input test (1 channel @ -12.0 dBFS, 1250 Hz)
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 1, 2048);

        const float amplitude = std::pow(10.0f, -12.0f / 20.0f);
        std::vector<float> mono(kNumSamples);
        for (std::size_t i = 0; i < kNumSamples; ++i) {
            mono[i] = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate));
        }

        const float* ptrs[1] = {mono.data()};
        AnalysisResult res{};
        std::size_t allocs = 0;
        {
            md::test::AllocationGuard guard;
            analyzer.pushSamples(ptrs, 1, kNumSamples);
            analyzer.computeResult(res);
            allocs = guard.count();
        }
        MD_EXPECT_EQ(allocs, 0u);
        MD_EXPECT_TRUE(!res.isSilent);
        MD_EXPECT_NEAR(res.peakDb[0], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.peakDb[1], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[0], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[1], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -15.01f, 0.35f);
    }

    // 6. Invalid prepare() bounds clamping check
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(std::numeric_limits<double>::quiet_NaN(), 8, 0);
        MD_EXPECT_EQ(analyzer.sampleRate(), 48000.0);
        MD_EXPECT_EQ(analyzer.numChannels(), 2u);
        MD_EXPECT_EQ(analyzer.fftSize(), BasicAnalyzer::kMinFftSize);

        analyzer.prepare(-100.0, 0, 1000000000u);
        MD_EXPECT_EQ(analyzer.sampleRate(), 48000.0);
        MD_EXPECT_EQ(analyzer.numChannels(), 1u);
        MD_EXPECT_EQ(analyzer.fftSize(), BasicAnalyzer::kMaxFftSize);
    }

    // 7. Work Package D2: NaN, +Inf, -Inf, and denormals never poison telemetry or future blocks
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        const float amp = std::pow(10.0f, -12.0f / 20.0f);
        std::vector<float> bufL(2048);
        std::vector<float> bufR(2048);
        for (std::size_t i = 0; i < 2048; ++i) {
            const float v = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate));
            bufL[i] = v;
            bufR[i] = v;
        }
        // Inject NaN, +Inf, -Inf into valid signal
        bufL[10] = std::numeric_limits<float>::quiet_NaN();
        bufR[11] = std::numeric_limits<float>::infinity();
        bufL[12] = -std::numeric_limits<float>::infinity();
        bufR[13] = std::numeric_limits<float>::denorm_min();

        const float* ptrs[2] = {bufL.data(), bufR.data()};
        AnalysisResult res{};
        analyzer.pushSamples(ptrs, 2, 2048);
        analyzer.computeResult(res);

        MD_EXPECT_EQ(res.nonFiniteSampleCount, 3u);
        MD_EXPECT_TRUE(std::isfinite(res.rmsDb[0]) && std::isfinite(res.rmsDb[1]));
        MD_EXPECT_TRUE(std::isfinite(res.peakDb[0]) && std::isfinite(res.peakDb[1]));
        MD_EXPECT_TRUE(!res.isSilent); // Rest of block was NOT discarded!
        MD_EXPECT_NEAR(res.peakDb[0], -12.0f, 0.1f);
        for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
            MD_EXPECT_TRUE(std::isfinite(res.bandEnergyDb[b]));
        }

        // Pure denormal block -> finite silence
        std::fill(bufL.begin(), bufL.end(), std::numeric_limits<float>::denorm_min());
        std::fill(bufR.begin(), bufR.end(), -std::numeric_limits<float>::denorm_min());
        analyzer.pushSamples(ptrs, 2, 2048);
        analyzer.computeResult(res);
        MD_EXPECT_EQ(res.nonFiniteSampleCount, 0u);
        MD_EXPECT_TRUE(res.isSilent);
        MD_EXPECT_NEAR(res.rmsDb[0], -120.0f, 0.01f);
        MD_EXPECT_NEAR(res.peakDb[0], -120.0f, 0.01f);
        for (std::size_t b = 0; b < protocol::kNumBasicBands; ++b) {
            MD_EXPECT_TRUE(std::isfinite(res.bandEnergyDb[b]));
        }
    }

    // 8. Work Package D3: Stereo -> Mono -> Stereo -> Mono transitions (no stale ch1 contamination)
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        const float amp0 = std::pow(10.0f, -12.0f / 20.0f);
        const float ampLoudR = std::pow(10.0f, -1.0f / 20.0f);
        std::vector<float> ch0(2048);
        std::vector<float> ch1(2048);
        for (std::size_t i = 0; i < 2048; ++i) {
            ch0[i] = amp0 * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate));
            ch1[i] = ampLoudR * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate));
        }

        // Step A: Stereo block (L = -12 dBFS, R = -1 dBFS)
        const float* stereoPtrs[2] = {ch0.data(), ch1.data()};
        AnalysisResult res{};
        analyzer.pushSamples(stereoPtrs, 2, 2048);
        analyzer.computeResult(res);
        MD_EXPECT_NEAR(res.peakDb[0], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.peakDb[1], -1.0f, 0.05f);

        // Step B: Mono block (numChannels = 1, L = -12 dBFS)
        // Must NOT retain -1 dBFS in R and must NOT suffer -3 dB FFT drop from frameHadCh1_!
        const float* monoPtrs[1] = {ch0.data()};
        analyzer.pushSamples(monoPtrs, 1, 2048);
        analyzer.computeResult(res);
        MD_EXPECT_NEAR(res.peakDb[0], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.peakDb[1], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[0], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.rmsDb[1], -15.01f, 0.05f);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -15.01f, 0.35f);

        // Step C: Stereo block again
        analyzer.pushSamples(stereoPtrs, 2, 2048);
        analyzer.computeResult(res);
        MD_EXPECT_NEAR(res.peakDb[1], -1.0f, 0.05f);

        // Step D: Mono block again
        analyzer.pushSamples(monoPtrs, 1, 2048);
        analyzer.computeResult(res);
        MD_EXPECT_NEAR(res.peakDb[1], -12.0f, 0.05f);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -15.01f, 0.35f);
    }

    // 9. Work Package D4: Spectral freshness states (Unavailable -> Fresh -> Retained -> Silent)
    {
        BasicAnalyzer analyzer;
        analyzer.prepare(kSampleRate, 2, 2048);

        const float amp = std::pow(10.0f, -12.0f / 20.0f);
        std::vector<float> sig(512);
        for (std::size_t i = 0; i < 512; ++i) {
            sig[i] = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1250.0 * static_cast<double>(i) / kSampleRate));
        }
        const float* ptrs[2] = {sig.data(), sig.data()};

        AnalysisResult res{};
        // Partial block before any FFT completes -> Unavailable
        analyzer.pushSamples(ptrs, 2, 512);
        analyzer.computeResult(res);
        MD_EXPECT_TRUE(!res.hasValidSpectrum);
        MD_EXPECT_TRUE(!res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Unavailable);

        // Complete the 2048-sample FFT frame -> Fresh
        analyzer.pushSamples(ptrs, 2, 512);
        analyzer.pushSamples(ptrs, 2, 512);
        analyzer.pushSamples(ptrs, 2, 512);
        analyzer.computeResult(res);
        MD_EXPECT_TRUE(res.hasValidSpectrum);
        MD_EXPECT_TRUE(res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Fresh);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -15.01f, 0.35f);

        // Non-silent partial block (512 samples) without new FFT -> Retained
        analyzer.pushSamples(ptrs, 2, 512);
        analyzer.computeResult(res);
        MD_EXPECT_TRUE(!res.isSilent);
        MD_EXPECT_TRUE(res.hasValidSpectrum);
        MD_EXPECT_TRUE(!res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Retained);

        // Silence after non-silent block -> Silent (hasNewSpectrum false until 2048 silent samples complete)
        std::vector<float> zeros(512, 0.0f);
        const float* zPtrs[2] = {zeros.data(), zeros.data()};
        analyzer.pushSamples(zPtrs, 2, 512);
        analyzer.computeResult(res);
        MD_EXPECT_TRUE(res.isSilent);
        MD_EXPECT_TRUE(!res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Silent);

        // Feed remaining silent samples to wrap mixed frame (1024) + complete a pure 2048-sample silent FFT -> -120 dB
        for (int k = 0; k < 6; ++k) {
            analyzer.pushSamples(zPtrs, 2, 512);
        }
        analyzer.computeResult(res);
        MD_EXPECT_TRUE(res.isSilent);
        MD_EXPECT_TRUE(res.hasNewSpectrum);
        MD_EXPECT_TRUE(res.spectralState == SpectralState::Silent);
        MD_EXPECT_NEAR(res.bandEnergyDb[5], -120.0f, 0.01f);
    }

    if (md::test::gFailures == 0) {
        std::cout << "[PASS] test_basic_analyzer\n";
        return 0;
    }
    return 1;
}
