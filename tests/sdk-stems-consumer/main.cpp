#include <spectrum/Stems.h>
#include <spectrum/Session.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <thread>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
template <class Predicate> void waitFor(spectrum::StemAnalyzer &stems, Predicate predicate)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    auto sequence = stems.status().updateSequence;
    while (!predicate()) {
        require(stems.status().error.empty(), stems.status().error.c_str());
        require(std::chrono::steady_clock::now() < deadline, "Native SDK state timed out");
        stems.waitForUpdate(sequence, std::chrono::milliseconds(20));
    }
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    using namespace spectrum;
    try {
        if (argc < 4) {
            StemAnalyzer stems;
            auto level = stems.reader(Stem::Mixture, Feature::Level);
            require(level.read().featureState(Feature::Spectrum) == FeatureState::NotRequested,
                    "Native SDK feature metadata is incorrect");
            require(stems.status().state == StemState::Stopped,
                    "Construction started background work");
            std::cout << "Public Stems SDK linked without Qt or model loading\n";
            return 0;
        }
        AudioSession session;
        StemAnalyzer stems;
        StemOptions options;
        options.modelBundle = argv[1];
        options.runtimeDirectory = argv[2];
        const bool cpu = argc > 4 && std::wstring(argv[4]) == L"cpu";
        options.backend = cpu ? StemBackend::Cpu : StemBackend::DirectML;
        std::optional<AnalysisReader> level;
        level.emplace(stems.reader(Stem::Vocals, Feature::Level));
        const auto accepted = stems.start(session.pcmReader(), options);
        require(bool(accepted), accepted ? "" : accepted.error().message.c_str());
        PlaybackOptions playback;
        playback.audible = false;
        const auto started = session.start(Source::file(argv[3], playback));
        require(bool(started), started ? "" : started.error().message.c_str());
        waitFor(stems, [&] {
            return level->read().level.ready && stems.status().tracks[3].work.levelTicks > 0;
        });
        auto status = stems.status();
        const auto context = status.contextFrames;
        require(status.performance == StemPerformance::Balanced && !level->read().approximate &&
                    status.outputFrames == 1024,
                "SDK did not select the balanced full-separation preset");
        require(status.inferenceCount > 0 && status.tracks[3].work.spectrumTicks == 0 &&
                    status.tracks[3].work.tempoTicks == 0,
                "Vocal level subscription generated spectrum or tempo work");
        for (int i = 0; i < 3; ++i)
            require(status.tracks[i].work.frames == 0, "Unsubscribed stem performed analysis");
        require(level->read().spectrum.heights.empty() &&
                    level->read().featureState(Feature::Beat) == FeatureState::NotRequested,
                "Level-only reader exposed unrequested data");
        std::optional<AnalysisReader> spectrum, beat;
        spectrum.emplace(stems.reader(Stem::Vocals, Feature::Spectrum));
        waitFor(stems, [&] { return spectrum->read().spectrum.ready; });
        require(!spectrum->read().level.ready && level->read().spectrum.heights.empty(),
                "Shared readers did not filter their own features");
        beat.emplace(stems.reader(Stem::Drums, Feature::Level | Feature::Beat));
        waitFor(stems, [&] {
            return stems.status().tracks[0].work.tempoTicks > 0 && beat->read().level.ready;
        });
        require(beat->read().spectrum.heights.empty() &&
                    stems.status().tracks[0].work.spectrumTicks == 0,
                "Beat-only drum subscription generated a visual spectrum");
        std::optional<StemAudioReader> audio, accompaniment;
        audio.emplace(stems.audioReader(Stem::Vocals));
        StemAudioBlock block;
        waitFor(stems, [&] { return audio->read(block); });
        require(block.clock.streamId == level->read().clock.streamId &&
                    std::isfinite(block.samples[0]),
                "Vocal audio clock or data is invalid");
        accompaniment.emplace(stems.audioReader(Stem::Accompaniment));
        waitFor(stems, [&] { return accompaniment->read(block); });
        require(stems.status().tracks[1].work.frames == 0 &&
                    stems.status().tracks[2].work.frames == 0,
                "Derived accompaniment caused unsolicited bass or other analysis");
        spectrum.reset();
        beat.reset();
        audio.reset();
        accompaniment.reset();
        waitFor(stems, [&] {
            return stems.status().tracks[3].requested == Feature::Level &&
                   stems.status().tracks[0].requested == Feature::None;
        });
        for (const auto performance :
             {StemPerformance::LowLatency, StemPerformance::Quality, StemPerformance::Balanced}) {
            const auto before = stems.status().targetRevision;
            StemPatch patch;
            patch.performance = performance;
            const auto updated = stems.configureSeparation(patch);
            require(bool(updated), "SDK preset switch failed");
            const auto expectedFrames = performance == StemPerformance::LowLatency ? 21499u
                                        : performance == StemPerformance::Quality  ? 85995u
                                                                                   : 42998u;
            waitFor(stems, [&] {
                const auto value = stems.status();
                return value.ready && value.performance == performance &&
                       value.contextFrames == expectedFrames &&
                       value.appliedRevision == value.targetRevision && level->read().level.ready;
            });
            require(stems.status().targetRevision == before + 1 && !level->read().approximate,
                    "Preset was not one atomic full-separation update");
        }
        session.setPaused(true);
        waitFor(stems, [&] { return level->read().input.state == InputState::Paused; });
        require(!level->read().level.ready, "Pause kept stale separated level data ready");
        const auto epoch = level->read().processingEpoch;
        session.setPaused(false);
        waitFor(stems,
                [&] { return level->read().level.ready && level->read().processingEpoch > epoch; });
        level.reset();
        waitFor(stems,
                [&] { return stems.status().state == StemState::Idle && !stems.status().ready; });
        const auto count = stems.status().inferenceCount;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(stems.status().inferenceCount == count && stems.status().contextFrames == 0,
                "Last unsubscribe kept the neural model running");
        stems.stop();
        session.stop();
        std::cout << "{\"ok\":true,\"contextFrames\":" << context
                  << ",\"onlyVocalLevel\":true,\"perReaderFiltering\":true,"
                     "\"beatWithoutSpectrum\":true,\"audioAndAccompaniment\":true,\"pauseResume\":"
                     "true,\"unsubscribedModelIdle\":true}\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
