#include <spectrum/Analysis.h>
#include <spectrum/Rhythm.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <utility>

namespace {
constexpr double Pi = 3.14159265358979323846;
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
std::vector<float>
pulses(int rate, double seconds, const std::vector<std::pair<double, double>> &events)
{
    std::vector<float> pcm(std::size_t(seconds * rate));
    for (const auto &event : events) {
        const auto begin = std::size_t(std::round(event.first * rate));
        for (int i = 0; i < int(.015 * rate) && begin + i < pcm.size(); ++i) {
            const double t = double(i) / rate;
            pcm[begin + i] +=
                float(event.second * std::exp(-t / .004) *
                      (.65 * std::sin(2 * Pi * 180 * t) + .35 * std::sin(2 * Pi * 3000 * t)));
        }
    }
    return pcm;
}
void requireSame(const spectrum::RhythmFrame &a, const spectrum::RhythmFrame &b)
{
    require(a.bandPower == b.bandPower && a.samples == b.samples && a.audioTime == b.audioTime &&
                a.featureTime == b.featureTime && a.rmsDb == b.rmsDb &&
                a.onsetCount == b.onsetCount && a.accentCount == b.accentCount &&
                a.beatCount == b.beatCount && a.onsetStrength == b.onsetStrength &&
                a.accentStrength == b.accentStrength && a.lastOnsetTime == b.lastOnsetTime &&
                a.lastAccentTime == b.lastAccentTime && a.lastBeatTime == b.lastBeatTime &&
                a.tempoBpm == b.tempoBpm && a.beatPhase == b.beatPhase &&
                a.confidence == b.confidence && a.sampleRate == b.sampleRate,
            "Display configuration or PCM fragmentation changed rhythm data");
}
void checkTempo(int rate, double bpm, bool gaps = false)
{
    const double period = 60 / bpm;
    std::vector<std::pair<double, double>> events;
    int index = 0;
    for (double time = .173; time < 18; time += period, ++index)
        if (!gaps || index % 7 != 3)
            events.emplace_back(time, .5);
    const auto pcm = pulses(rate, 18, events);
    spectrum::SpectrumAnalyzer analyser(rate, 1);
    std::uint64_t counted = 0;
    for (std::size_t offset = 0; offset + 256 <= pcm.size(); offset += 256) {
        analyser.push(pcm.data() + offset, 256);
        if (offset < std::size_t(rate * 8))
            counted = analyser.rhythmSnapshot().beatCount;
    }
    const auto result = analyser.rhythmSnapshot();
    const double phase = std::fmod((result.audioTime - .173) / period, 1.0);
    const double distance = std::abs(phase - result.beatPhase);
    std::cout << rate << " Hz, " << bpm << " BPM" << (gaps ? " missing pulses" : "") << ": "
              << result.tempoBpm << ", confidence: " << result.confidence
              << ", phase error: " << std::min(distance, 1 - distance) << '\n';
    require(std::abs(result.tempoBpm / bpm - 1) < .025,
            "Tempo estimator selected the wrong pulse period");
    require(result.confidence > .45, "Regular pulse train failed to provide tempo confidence");
    require(std::min(distance, 1 - distance) < .15, "Periodic beat phase drifted away from audio");
    require(std::abs(double(result.beatCount - counted) - 10 / period) <= 3,
            "Beat events drifted, doubled or disappeared after acquisition");
    std::vector<float> silence(std::size_t(rate) * 6);
    analyser.push(silence.data(), silence.size());
    const auto quiet = analyser.rhythmSnapshot();
    require(quiet.tempoBpm == 0 && quiet.confidence == 0 && quiet.beatPhase == 0,
            "Silent input retained a confident beat prediction");
    const auto stopped = quiet.beatCount;
    analyser.push(silence.data(), silence.size());
    require(analyser.rhythmSnapshot().beatCount == stopped,
            "Beat events continued indefinitely through silence");
}
void checkExpressiveTiming()
{
    constexpr int rate = 48000;
    std::vector<std::pair<double, double>> events;
    std::uint32_t seed = 0x1847;
    for (int i = 0; i < 35; ++i) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        const double jitter = double(seed) / 4294967295.0 * .08 - .04;
        events.emplace_back(.173 + i * .5 + jitter, .5);
    }
    const auto pcm = pulses(rate, 18, events);
    spectrum::SpectrumAnalyzer analyser(rate, 1);
    int considered = 0, locked = 0;
    for (std::size_t offset = 0; offset + 256 <= pcm.size(); offset += 256) {
        analyser.push(pcm.data() + offset, 256);
        const auto frame = analyser.rhythmSnapshot();
        if (frame.audioTime > 6) {
            ++considered;
            if (frame.tempoBpm > 0 && std::abs(frame.tempoBpm - 120) < 4)
                ++locked;
        }
    }
    const double fraction = double(locked) / considered;
    std::cout << "120 BPM with expressive timing: locked fraction " << fraction << '\n';
    require(fraction >= .75,
            "Known expressive pulse train remained unlocked or selected a wrong tempo");
}
void checkSubdivisions()
{
    constexpr int rate = 48000;
    std::vector<std::pair<double, double>> events;
    for (int i = 0; .173 + i * .125 < 18; ++i)
        events.emplace_back(.173 + i * .125, i % 4 == 0 ? .5 : .08);
    const auto pcm = pulses(rate, 18, events);
    spectrum::SpectrumAnalyzer analyser(rate, 1);
    int considered = 0, locked = 0;
    for (std::size_t offset = 0; offset + 256 <= pcm.size(); offset += 256) {
        analyser.push(pcm.data() + offset, 256);
        const auto frame = analyser.rhythmSnapshot();
        if (frame.audioTime > 6) {
            ++considered;
            if (std::abs(frame.tempoBpm - 120) < 4 || std::abs(frame.tempoBpm - 240) < 4)
                ++locked;
        }
    }
    const double fraction = double(locked) / considered;
    std::cout << "Multiple onsets per beat: locked fraction " << fraction << '\n';
    require(fraction >= .75, "Musical subdivisions cancelled the periodic beat evidence");
}
void checkIrregularAttacks()
{
    constexpr int rate = 48000;
    std::vector<std::pair<double, double>> events;
    std::uint32_t seed = 0x59381;
    for (double time = .173; time < 24;) {
        events.emplace_back(time, .5);
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        time += .1 + double(seed) / 4294967295.0 * .8;
    }
    const auto pcm = pulses(rate, 24, events);
    spectrum::SpectrumAnalyzer analyser(rate, 1);
    int considered = 0, locked = 0;
    for (std::size_t offset = 0; offset + 256 <= pcm.size(); offset += 256) {
        analyser.push(pcm.data() + offset, 256);
        const auto frame = analyser.rhythmSnapshot();
        if (frame.audioTime > 6) {
            ++considered;
            if (frame.tempoBpm > 0)
                ++locked;
        }
    }
    const double fraction = double(locked) / considered;
    std::cout << "Irregular attacks: locked fraction " << fraction << '\n';
    require(fraction < .1, "Irregular attacks fabricated a persistent confident beat");
}
} // namespace

int main()
{
    try {
        constexpr int rate = 48000;
        spectrum::SpectrumAnalyzer analyser(rate, 1);
        std::vector<float> pcm(rate);
        for (int i = 0; i < rate; ++i)
            pcm[i] = float(.2 * std::sin(2 * Pi * 1000 * i / rate));
        analyser.push(pcm.data(), pcm.size());
        const auto frame = analyser.rhythmSnapshot();
        require(frame.samples == 47872 && frame.audioTime == double(frame.samples) / rate,
                "Rhythm clock did not follow PCM hops");
        require(std::abs(frame.bandPower[1] - .02) < 1e-5,
                "Middle-band power lost physical RMS calibration");
        require(frame.bandPower[0] + frame.bandPower[2] < 1e-6,
                "Tone leaked into unrelated energy bands");
        require(frame.tempoBpm == 0 && frame.confidence == 0,
                "Sustained tone fabricated a periodic beat");
        for (const auto &tone : {std::pair<double, int>{100, 0}, {6000, 2}}) {
            spectrum::SpectrumAnalyzer band(rate, 1);
            for (int i = 0; i < rate; ++i)
                pcm[i] = float(.2 * std::sin(2 * Pi * tone.first * i / rate));
            band.push(pcm.data(), pcm.size());
            const auto energy = band.rhythmSnapshot().bandPower;
            require(std::abs(energy[tone.second] - .02) < 1e-4,
                    "Low/high energy band lost physical power calibration");
        }
        std::cout << "Raw energy calibration and sustained tone: OK\n";
        const auto bursts = pulses(rate, 2.5, {{.4, .5}, {1.15, .12}, {2, .7}});
        spectrum::SpectrumAnalyzer attacks(rate, 1);
        attacks.push(bursts.data(), bursts.size());
        const auto transients = attacks.rhythmSnapshot();
        require(transients.onsetCount == 3,
                "Separated sound attacks were not detected exactly once");
        require(std::abs(transients.lastOnsetTime - 2) < .06,
                "Onset timestamp lost alignment with audio");
        require(transients.accentCount > 0 && transients.accentCount <= transients.onsetCount,
                "Prominent attacks did not produce bounded accent events");
        std::cout << "Separated onsets, timestamps and accents: OK\n";
        checkExpressiveTiming();
        checkSubdivisions();
        checkIrregularAttacks();
        spectrum::SpectrumAnalyzer baseline(rate, 1), visual(rate, 1);
        spectrum::AnalysisConfig appearance;
        appearance.gainDb = 24;
        appearance.peakWidth = 8;
        appearance.contrast = 2;
        appearance.valleyFloor = .2;
        appearance.toneWeight = .2;
        appearance.adapt = false;
        visual.setConfig(appearance);
        bool relaid = false;
        for (std::size_t offset = 0; offset < bursts.size();) {
            if (offset > 10037 && !relaid) {
                appearance.bandCount = 17;
                appearance.lowFrequency = 100;
                appearance.highFrequency = 5000;
                appearance.bandwidthOffset = 6;
                visual.setConfig(appearance);
                relaid = true;
            }
            const auto length = std::min<std::size_t>(137, bursts.size() - offset);
            baseline.push(bursts.data() + offset, length);
            visual.push(bursts.data() + offset, length);
            requireSame(baseline.rhythmSnapshot(), visual.rhythmSnapshot());
            offset += length;
        }
        requireSame(transients, baseline.rhythmSnapshot());
        visual.reset();
        const auto cleared = visual.rhythmSnapshot();
        require(cleared.samples == 0 && cleared.onsetCount == 0 && cleared.lastOnsetTime == -1,
                "Explicit reset retained old rhythm events");
        std::cout << "Display independence, arbitrary chunks and reset: OK\n";
        std::vector<std::pair<double, double>> ticks;
        for (double time = .173; time < 14; time += .5)
            ticks.emplace_back(time, .5);
        const auto click = pulses(rate, 14, ticks);
        spectrum::SpectrumAnalyzer metronome(rate, 1);
        metronome.push(click.data(), click.size());
        const auto rhythm = metronome.rhythmSnapshot();
        std::cout << "120 BPM estimate: " << rhythm.tempoBpm
                  << ", confidence: " << rhythm.confidence << ", beats: " << rhythm.beatCount
                  << '\n';
        require(std::abs(rhythm.tempoBpm - 120) < 2,
                "Known periodic attacks did not lock to 120 BPM");
        require(rhythm.confidence > .45 && rhythm.beatCount >= 15,
                "Periodic beat confidence or event count is missing");
        const double phase = std::fmod((rhythm.audioTime - .173) / .5, 1.0);
        const double error = std::abs(phase - rhythm.beatPhase);
        require(std::min(error, 1 - error) < .12,
                "Beat phase did not align to known audio pulse positions");
        require(rhythm.lastBeatTime <= rhythm.audioTime,
                "A future beat was reported as already emitted");
        for (double bpm : {40., 60., 72., 96., 150., 180., 210., 240.})
            checkTempo(44100, bpm);
        checkTempo(8000, 120);
        checkTempo(192000, 120);
        checkTempo(48000, 120, true);
        spectrum::SpectrumAnalyzer changed(rate, 1);
        bool changedAfterLock = false;
        for (std::size_t offset = 0; offset < click.size();) {
            if (offset > std::size_t(rate * 7) && !changedAfterLock) {
                appearance.bandCount = 31;
                appearance.lowFrequency = 20;
                appearance.highFrequency = 1900;
                changed.setConfig(appearance);
                changedAfterLock = true;
            }
            const auto length = std::min<std::size_t>(137, click.size() - offset);
            changed.push(click.data() + offset, length);
            offset += length;
        }
        requireSame(rhythm, changed.rhythmSnapshot());
        std::vector<float> stereo(click.size() * 2);
        for (std::size_t i = 0; i < click.size(); ++i) {
            stereo[2 * i] = click[i];
            stereo[2 * i + 1] = -click[i];
        }
        spectrum::SpectrumAnalyzer opposed(rate, 2);
        opposed.push(stereo.data(), click.size());
        requireSame(rhythm, opposed.rhythmSnapshot());
        std::cout
            << "Locked tempo survives visual layout changes and opposite-polarity stereo: OK\n";
        std::vector<std::pair<double, double>> changing;
        for (double time = .173; time < 12; time += .5)
            changing.emplace_back(time, .5);
        for (double time = 12.173; time < 28; time += 2.0 / 3)
            changing.emplace_back(time, .5);
        const auto variable = pulses(rate, 28, changing);
        spectrum::SpectrumAnalyzer transition(rate, 1);
        transition.push(variable.data(), variable.size());
        const auto shifted = transition.rhythmSnapshot();
        std::cout << "120 -> 90 BPM: " << shifted.tempoBpm << ", confidence: " << shifted.confidence
                  << '\n';
        require(std::abs(shifted.tempoBpm - 90) < 2 && shifted.confidence > .45,
                "Tempo tracking did not adapt to a sustained speed change");
        std::vector<float> noise(rate * 12);
        std::uint32_t seed = 0x12345678;
        for (auto &sample : noise) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            sample = float(double(seed) / 4294967296.0 - .5) * .1f;
        }
        spectrum::SpectrumAnalyzer stationary(rate, 1);
        stationary.push(noise.data(), noise.size());
        require(stationary.rhythmSnapshot().tempoBpm == 0 &&
                    stationary.rhythmSnapshot().confidence < .35,
                "Stationary random noise fabricated a confident tempo");
        std::cout << "Stationary noise rejection: OK\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
