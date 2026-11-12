#include <Spectrum/Analysis.h>
#include "MotionAnalyser.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

void require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

int main()
{
    try {
        constexpr int rate = 44100;
        spectrum::SpectrumAnalyzer analyser(rate, 2);
        MotionControls controls;
        controls.rhythmStudy = true; controls.fftSize = 2048; controls.bandCount = 64;
        controls.lowFrequency = 40; controls.highFrequency = 12000; controls.logFrequency = true;
        controls.peakWidth = 1.5; controls.contrast = 1.2; controls.coupling = .85; controls.releaseMs = 180;
        MotionAnalyser reference(rate, controls.fftSize); reference.setControls(controls);
        std::vector<float> block(256 * 2);
        double difference = 0;
        for (int hop = 0; hop < 345; ++hop) {
            for (int i = 0; i < 256; ++i) {
                const auto index = std::uint64_t(hop) * 256 + i;
                block[i * 2] = motionSample(MotionSource::Rock, index, rate);
                block[i * 2 + 1] = motionSample(MotionSource::Sparse, index, rate);
            }
            analyser.push(block.data(), 256);
            reference.push(block.data(), 256, 2);
            const auto actual = analyser.snapshot(); const auto expected = reference.frame();
            if (!expected.samples) continue;
            require(actual.samples == expected.samples, "Sample clock changed");
            require(actual.heights.size() == 64, "Band count changed");
            for (int i = 0; i < 64; ++i)
                difference = std::max(difference, std::abs(actual.heights[i] - expected.bars[20][i]));
        }
        require(difference <= 1e-12, "Confirmed spectrum output changed");
        std::cout << "Confirmed spectrum maximum difference: " << difference << '\n';

        std::vector<float> pcm(rate * 2 * 2);
        for (int i = 0; i < rate * 2; ++i) {
            pcm[i * 2] = motionSample(MotionSource::Rock, i, rate);
            pcm[i * 2 + 1] = -pcm[i * 2];
        }
        spectrum::SpectrumAnalyzer whole(rate, 2), fragmented(rate, 2), mono(rate, 1);
        whole.push(pcm.data(), pcm.size() / 2);
        for (std::size_t offset = 0; offset < pcm.size() / 2;) {
            const auto length = std::min<std::size_t>(137, pcm.size() / 2 - offset);
            fragmented.push(pcm.data() + offset * 2, length); offset += length;
        }
        std::vector<float> single(rate * 2);
        for (int i = 0; i < rate * 2; ++i) single[i] = pcm[i * 2];
        mono.push(single.data(), single.size());
        require(whole.snapshot().heights == fragmented.snapshot().heights, "PCM chunk boundaries changed the spectrum");
        double phaseDifference = 0;
        for (int i = 0; i < 64; ++i)
            phaseDifference = std::max(phaseDifference, std::abs(whole.snapshot().heights[i] - mono.snapshot().heights[i]));
        require(phaseDifference < 1e-12, "Opposite-polarity stereo cancelled the spectrum");
        const auto beforeReset = whole.snapshot();
        whole.reset();
        require(whole.snapshot().samples == 0, "Reset retained the old audio clock");
        whole.push(pcm.data(), pcm.size() / 2);
        require(whole.snapshot().heights == beforeReset.heights, "Reset retained prior analysis history");
        std::vector<float> silence(rate * 3 * 2);
        whole.push(silence.data(), silence.size() / 2);
        const auto quiet = whole.snapshot();
        require(*std::max_element(quiet.heights.begin(), quiet.heights.end()) < 1e-5, "Spectrum did not converge after silence");
        spectrum::SpectrumAnalyzer nonFinite(rate, 1);
        std::vector<float> invalid(4096, std::numeric_limits<float>::quiet_NaN());
        nonFinite.push(invalid.data(), invalid.size());
        require(nonFinite.snapshot().rmsDb == -120, "Non-finite PCM was not treated as silence");
        bool rejected = false;
        try { spectrum::SpectrumAnalyzer invalidFormat(0, 2); } catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Invalid input format was accepted");
        rejected = false;
        try { spectrum::SpectrumAnalyzer invalidChannels(rate, 9); } catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Unsupported channel count was accepted");
        rejected = false;
        try { whole.push(nullptr, 256); } catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Null PCM was accepted");
        rejected = false;
        try {
            spectrum::AnalysisConfig config; config.lowFrequency = 1e-320;
            spectrum::SpectrumAnalyzer invalidFrequency(rate, 2, config);
        } catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "An unstable frequency range was accepted");
        std::cout << "Chunk independence, opposite-polarity stereo, reset, silence and input validation: OK\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
