#include <spectrum/Analysis.h>
#include "../private/AnalysisAccessPrivate.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#ifdef __EMSCRIPTEN__
#    include <emscripten/emscripten.h>
#    define MUSE_WASM_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#    define MUSE_WASM_EXPORT extern "C"
#endif

namespace {

struct MuseWasmHandle {
    int sampleRate = 48000;
    int channels = 2;
    spectrum::AnalysisConfig config{};
    std::unique_ptr<spectrum::SpectrumAnalyzer> analyzer;
    std::vector<float> interleavedScratch;
    std::vector<float> bandsF32;
    std::uint64_t lastSpectrumTicks = 0;
    double latestOnsetTime = -1.0;
    double latestOnsetStrength = 0.0;
    double beatPulse = 0.0;
    double onsetPulse = 0.0;
    double rmsDb = -120.0;
    double autoGainDb = 0.0;
    double tempoBpm = 0.0;
    double totalSamples = 0.0;

    MuseWasmHandle(int rate, int ch, int bandCount)
        : sampleRate(std::clamp(rate, 8000, 192000)),
          channels(std::clamp(ch, 1, 2))
    {
        config.bandCount = std::clamp(bandCount,
                                      spectrum::AnalysisConfig::MinBandCount,
                                      spectrum::AnalysisConfig::MaxBandCount);
        analyzer = std::make_unique<spectrum::SpectrumAnalyzer>(sampleRate, channels, config);
        bandsF32.assign(static_cast<std::size_t>(config.bandCount), 0.0f);
    }

    void resetState()
    {
        analyzer->reset();
        std::fill(bandsF32.begin(), bandsF32.end(), 0.0f);
        lastSpectrumTicks = 0;
        latestOnsetTime = -1.0;
        latestOnsetStrength = 0.0;
        beatPulse = 0.0;
        onsetPulse = 0.0;
        rmsDb = -120.0;
        autoGainDb = 0.0;
        tempoBpm = 0.0;
        totalSamples = 0.0;
    }

    int pushInterleavedInternal(const float *interleaved, int frames)
    {
        if (!interleaved || frames <= 0)
            return 0;

        // Feed in 256-sample chunks so no intermediate RhythmObservation onset events are overwritten
        int produced = 0;
        int offset = 0;
        while (offset < frames) {
            const int step = std::min(spectrum::SpectrumAnalyzer::HopSize, frames - offset);
            analyzer->push(interleaved + static_cast<std::size_t>(offset) * channels,
                           static_cast<std::size_t>(step));
            offset += step;

            const auto &obs = spectrum::detail::AnalysisAccess::events(*analyzer);
            for (std::size_t i = 0; i < obs.count; ++i) {
                if (obs.values[i].kind == spectrum::detail::RhythmEventKind::Onset) {
                    latestOnsetTime = obs.values[i].time;
                    latestOnsetStrength = obs.values[i].strength;
                }
            }

            const std::uint64_t ticks = spectrum::detail::AnalysisAccess::spectrumTicks(*analyzer);
            if (ticks != lastSpectrumTicks) {
                lastSpectrumTicks = ticks;
                produced = 1;
            }
        }

        if (produced) {
            const auto &spec = spectrum::detail::AnalysisAccess::spectrum(*analyzer);
            const auto rhythm = analyzer->rhythmSnapshot();
            if (bandsF32.size() != spec.heights.size())
                bandsF32.resize(spec.heights.size());
            for (std::size_t i = 0; i < spec.heights.size(); ++i)
                bandsF32[i] = static_cast<float>(spec.heights[i]);

            // Match apps/muse/AudioRuntime.cpp::audioFrameMessage exactly
            const bool beatTracking = rhythm.tempoBpm > 0.0 && rhythm.confidence >= 0.35;
            beatPulse = beatTracking ? std::clamp(1.0 - rhythm.beatPhase * 5.0, 0.0, 1.0) : 0.0;
            const double age = latestOnsetTime >= 0.0 ? (rhythm.audioTime - latestOnsetTime) : -1.0;
            onsetPulse = (age >= 0.0 && age < 0.12)
                             ? std::clamp(latestOnsetStrength, 0.0, 1.0) * std::exp(-age / 0.045)
                             : 0.0;
            rmsDb = spec.rmsDb;
            autoGainDb = spec.autoGainDb;
            tempoBpm = rhythm.tempoBpm;
            totalSamples = static_cast<double>(spec.samples);
        }
        return produced;
    }
};

} // namespace

MUSE_WASM_EXPORT MuseWasmHandle *muse_wasm_create(int sampleRate, int channels, int bandCount)
{
    return new MuseWasmHandle(sampleRate, channels, bandCount);
}

MUSE_WASM_EXPORT void muse_wasm_destroy(MuseWasmHandle *handle)
{
    delete handle;
}

MUSE_WASM_EXPORT void muse_wasm_reset(MuseWasmHandle *handle)
{
    if (handle)
        handle->resetState();
}

MUSE_WASM_EXPORT void muse_wasm_configure(MuseWasmHandle *handle,
                                          int adapt,
                                          double gainDb,
                                          double bandwidthOffset,
                                          double peakWidth,
                                          double contrast,
                                          double valleyFloor,
                                          double toneWeight)
{
    if (!handle)
        return;
    auto next = handle->config;
    next.adapt = adapt != 0;
    next.gainDb = std::clamp(gainDb, -24.0, 24.0);
    next.bandwidthOffset = std::clamp(bandwidthOffset, 0.0, 8.0);
    next.peakWidth = std::clamp(peakWidth, 0.25, 12.0);
    next.contrast = std::clamp(contrast, 0.5, 3.0);
    next.valleyFloor = std::clamp(valleyFloor, 0.0, 0.3);
    next.toneWeight = std::clamp(toneWeight, 0.0, 1.0);
    handle->config = next;
    handle->analyzer->setConfig(next);
    if (handle->bandsF32.size() != static_cast<std::size_t>(next.bandCount))
        handle->bandsF32.assign(static_cast<std::size_t>(next.bandCount), 0.0f);
}

MUSE_WASM_EXPORT int muse_wasm_push_interleaved(MuseWasmHandle *handle,
                                                const float *interleaved,
                                                int frames)
{
    return handle ? handle->pushInterleavedInternal(interleaved, frames) : 0;
}

MUSE_WASM_EXPORT int muse_wasm_push_planar(MuseWasmHandle *handle,
                                           const float *left,
                                           const float *right,
                                           int frames)
{
    if (!handle || !left || frames <= 0)
        return 0;
    const int ch = handle->channels;
    const std::size_t needed = static_cast<std::size_t>(frames) * ch;
    if (handle->interleavedScratch.size() < needed)
        handle->interleavedScratch.resize(needed);
    float *dst = handle->interleavedScratch.data();
    if (ch == 1) {
        std::copy(left, left + frames, dst);
    } else {
        const float *r = right ? right : left;
        for (int i = 0; i < frames; ++i) {
            dst[i * 2] = left[i];
            dst[i * 2 + 1] = r[i];
        }
    }
    return handle->pushInterleavedInternal(dst, frames);
}

MUSE_WASM_EXPORT int muse_wasm_band_count(const MuseWasmHandle *handle)
{
    return handle ? static_cast<int>(handle->bandsF32.size()) : 0;
}

MUSE_WASM_EXPORT const float *muse_wasm_bands_f32(const MuseWasmHandle *handle)
{
    return handle && !handle->bandsF32.empty() ? handle->bandsF32.data() : nullptr;
}

MUSE_WASM_EXPORT double muse_wasm_beat_pulse(const MuseWasmHandle *handle)
{
    return handle ? handle->beatPulse : 0.0;
}

MUSE_WASM_EXPORT double muse_wasm_onset_pulse(const MuseWasmHandle *handle)
{
    return handle ? handle->onsetPulse : 0.0;
}

MUSE_WASM_EXPORT double muse_wasm_rms_db(const MuseWasmHandle *handle)
{
    return handle ? handle->rmsDb : -120.0;
}

MUSE_WASM_EXPORT double muse_wasm_auto_gain_db(const MuseWasmHandle *handle)
{
    return handle ? handle->autoGainDb : 0.0;
}

MUSE_WASM_EXPORT double muse_wasm_tempo_bpm(const MuseWasmHandle *handle)
{
    return handle ? handle->tempoBpm : 0.0;
}

MUSE_WASM_EXPORT double muse_wasm_total_samples(const MuseWasmHandle *handle)
{
    return handle ? handle->totalSamples : 0.0;
}
