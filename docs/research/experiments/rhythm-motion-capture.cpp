#include "AudioSession.cpp"
#include <fstream>
#include <iomanip>
#include <iostream>

void exportWave(AudioData& audio, std::size_t frames, const wchar_t* path)
{
    std::ofstream wave(path, std::ios::binary);
    const auto write16 = [&](std::uint16_t value) { wave.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
    const auto write32 = [&](std::uint32_t value) { wave.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
    const auto bytes = std::uint32_t(frames * audio.channels * sizeof(std::int16_t));
    wave.write("RIFF", 4); write32(36 + bytes); wave.write("WAVEfmt ", 8);
    write32(16); write16(1); write16(std::uint16_t(audio.channels));
    write32(std::uint32_t(audio.rate)); write32(std::uint32_t(audio.rate * audio.channels * 2));
    write16(std::uint16_t(audio.channels * 2)); write16(16);
    wave.write("data", 4); write32(bytes);
    for (std::size_t i = 0; i < frames * audio.channels; ++i) {
        const auto value = std::int16_t(std::clamp(audio.samples[i], -1.0f, 1.0f) * 32767);
        wave.write(reinterpret_cast<const char*>(&value), sizeof(value));
        audio.samples[i] = float(value) / 32768;
    }
    if (!wave) throw std::runtime_error("Cannot write audio excerpt");
}

AudioData diagnostic(const std::wstring& name)
{
    AudioData audio;
    audio.samples.resize(audio.rate * 7);
    const std::vector<double> isolated{0.8, 1.6, 2.4, 3.2, 4.0, 4.8};
    const std::vector<double> dense{0.8, 1.3, 1.8, 2.3, 2.633, 2.966, 3.299,
        3.549, 3.799, 4.049, 4.299, 4.466, 4.633, 4.800, 4.967, 5.092, 5.217, 5.342, 5.467};
    constexpr double pi = 3.14159265358979323846;
    for (std::size_t i = 0; i < audio.frames(); ++i) {
        const double t = double(i) / audio.rate;
        double value = 0;
        if (name == L"sustain" && t > 0.6 && t < 5.5)
            value = 0.15 * (1 - std::exp(-(t - 0.6) * 80)) * std::sin(2 * pi * 440 * t);
        else if (name == L"vibrato" && t > 0.6 && t < 5.5)
            value = 0.15 * (1 - std::exp(-(t - 0.6) * 80)) *
                std::sin(2 * pi * 440 * t + 0.8 * std::sin(2 * pi * 5 * t));
        else if (name == L"alternate" || name == L"dense") {
            const auto& times = name == L"dense" ? dense : isolated;
            for (std::size_t hit = 0; hit < times.size(); ++hit) {
                const double age = t - times[hit];
                const double frequency = name == L"dense" ? 100 : hit % 2 ? 2200 : 160;
                if (age >= 0 && age < 0.5)
                    value += 0.3 * (1 - std::exp(-age * 700)) * std::exp(-age * 35) * std::sin(2 * pi * frequency * age);
            }
        }
        audio.samples[i] = float(value);
    }
    return audio;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3) return 1;
    try {
        Apartment apartment;
        const std::wstring source = argv[1];
        AudioData audio;
        if (source == L"silence" || source == L"sustain" || source == L"vibrato" || source == L"alternate" || source == L"dense")
            audio = diagnostic(source);
        else {
            MotionPlayback request; request.source = MotionSource::File; request.path = source;
            audio = *loadAudio(request, [] { return false; });
        }
        const double scale = argc > 3 ? std::stod(argv[3]) : 1;
        for (auto& sample : audio.samples) sample = float(sample * scale);
        const double seconds = argc > 4 ? std::clamp(std::stod(argv[4]), 0.1, 600.0) : 30;
        const auto limit = std::min(audio.frames(), std::size_t(audio.rate * seconds));
        if (argc > 5) exportWave(audio, limit, argv[5]);
        MotionControls c;
        c.rhythmStudy = true; c.fftSize = 2048; c.bandCount = 64;
        c.lowFrequency = 40; c.highFrequency = 12000; c.logFrequency = true;
        c.peakWidth = 1.5; c.contrast = 1.2; c.coupling = 0.85; c.releaseMs = 180;
        MotionAnalyser analyser(audio.rate, c.fftSize); analyser.setControls(c);
        std::ofstream csv(argv[2]); csv << std::setprecision(9) << "time,rms,accent";
        for (int i = 0; i < MotionRegionCount; ++i) csv << ",events" << i;
        for (int i = 0; i < MotionRegionCount; ++i) csv << ",release" << i;
        csv << ",commonAccent,commonImpulse,commonFollow,commonKick,commonEvents,commonSnap,continuousLevel,detailRms,detailTrust,detailEnvelopeGain,spectralNovelty,spectralStrength,unifiedImpulse,unifiedMotion,unifiedEvents,localActivityRatio,shortestToneWindowMs,longestToneWindowMs,shortestCoveredWindowMs";
        for (int i = 0; i < c.bandCount; ++i) csv << ",input" << i << ",activity" << i << ",toneFixed" << i << ",toneVariable" << i << ",toneCovered" << i << ",toneContinuous" << i;
        for (int row = 0; row < MotionRhythmVariantCount; ++row) {
            csv << ",mean" << row << ",max" << row << ",clip" << row;
            for (int i = 0; i < c.bandCount; ++i) csv << ",r" << row << "b" << i;
        }
        csv << '\n';
        for (std::size_t offset = 0; offset + MotionHop <= limit; offset += MotionHop) {
            analyser.push(audio.samples.data() + offset * audio.channels, MotionHop, audio.channels);
            const auto f = analyser.frame();
            if (!f.samples) continue;
            csv << f.audioTime << ',' << f.rmsDb << ',' << f.accent;
            for (auto x : f.regionEvents) csv << ',' << x;
            for (auto x : f.regionReleaseMs) csv << ',' << x;
            csv << ',' << f.commonAccent << ',' << f.commonImpulse << ',' << f.commonFollow
                << ',' << f.commonKick << ',' << f.commonEvents << ',' << f.commonSnap << ',' << f.continuousLevel
                << ',' << f.detailRms << ',' << f.detailTrust << ',' << f.detailEnvelopeGain
                << ',' << f.spectralNovelty << ',' << f.spectralStrength << ',' << f.unifiedImpulse << ',' << f.unifiedMotion << ',' << f.unifiedEvents
                << ',' << f.localActivityRatio << ',' << f.shortestToneWindowMs << ',' << f.longestToneWindowMs << ',' << f.shortestCoveredWindowMs;
            for (int i = 0; i < f.bandCount; ++i) csv << ',' << f.bandAmplitude[i] << ',' << f.bandActivity[i]
                << ',' << f.toneFixedAmplitude[i] << ',' << f.toneVariableAmplitude[i] << ',' << f.toneCoveredAmplitude[i] << ',' << f.toneContinuousAmplitude[i];
            for (int row = 0; row < MotionRhythmVariantCount; ++row) {
                csv << ',' << f.means[row] << ',' << f.maxima[row] << ',' << f.clipped[row];
                for (int i = 0; i < f.bandCount; ++i) csv << ',' << f.bars[row][i];
            }
            csv << '\n';
        }
        if (!csv) throw std::runtime_error("Cannot write capture");
        std::cout << "Captured " << double(limit) / audio.rate
            << " s at " << audio.rate << " Hz, " << audio.channels << " channels\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 2;
    }
}
