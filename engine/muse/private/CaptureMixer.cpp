#include "CaptureMixerPrivate.h"
#include <algorithm>
#include <cmath>
#include <windows.h>
#include <mmreg.h>

namespace spectrum::detail {
CaptureMixer::Track::Track(CaptureLayout layout, int rate)
    : timeline(std::size_t(rate / 2)),
      channels(layout.format.channels),
      step(double(rate) / layout.format.sampleRate)
{
    constexpr auto leftSpeakers = SPEAKER_FRONT_LEFT | SPEAKER_BACK_LEFT |
                                  SPEAKER_FRONT_LEFT_OF_CENTER | SPEAKER_SIDE_LEFT |
                                  SPEAKER_TOP_FRONT_LEFT | SPEAKER_TOP_BACK_LEFT;
    constexpr auto rightSpeakers = SPEAKER_FRONT_RIGHT | SPEAKER_BACK_RIGHT |
                                   SPEAKER_FRONT_RIGHT_OF_CENTER | SPEAKER_SIDE_RIGHT |
                                   SPEAKER_TOP_FRONT_RIGHT | SPEAKER_TOP_BACK_RIGHT;
    auto mask = layout.speakerMask;
    Stereo totals{};
    for (int channel = 0; channel < channels; ++channel) {
        auto speaker = mask & (0u - mask);
        mask ^= speaker;
        if (!speaker && channels > 1 && channel < Channels)
            speaker = channel == 0 ? SPEAKER_FRONT_LEFT : SPEAKER_FRONT_RIGHT;
        const float gain = speaker == SPEAKER_LOW_FREQUENCY ? 0.5f : 0.70710678f;
        auto &weight = weights[channel];
        if (channels == 1)
            weight = {1, 1};
        else if (speaker & leftSpeakers)
            weight = {speaker == SPEAKER_FRONT_LEFT ? 1.0f : gain, 0};
        else if (speaker & rightSpeakers)
            weight = {0, speaker == SPEAKER_FRONT_RIGHT ? 1.0f : gain};
        else
            weight = {gain, gain};
        for (int side = 0; side < Channels; ++side)
            totals[side] += weight[side];
    }
    for (auto &weight : weights)
        for (int side = 0; side < Channels; ++side)
            weight[side] /= std::max(1.0f, totals[side]);
}

CaptureMixer::Stereo CaptureMixer::Track::stereo(const float *samples) const noexcept
{
    Stereo result{};
    for (int channel = 0; channel < channels; ++channel) {
        const float value = std::isfinite(samples[channel])
                                ? std::clamp(samples[channel], -1.0f, 1.0f)
                                : 0.0f;
        for (int side = 0; side < Channels; ++side)
            result[side] += value * weights[channel][side];
    }
    return result;
}

void CaptureMixer::Track::store(std::int64_t frame, const Stereo &sample) noexcept
{
    timeline[std::size_t(frame) % timeline.size()] = {frame, sample};
}

CaptureMixer::Stereo CaptureMixer::Track::sampleAt(std::int64_t frame) const noexcept
{
    const auto &slot = timeline[std::size_t(frame) % timeline.size()];
    return slot.frame == frame ? slot.sample : Stereo{};
}

CaptureMixer::CaptureMixer(CaptureLayout output,
                           CaptureLayout input,
                           int rate,
                           std::int64_t origin100ns)
    : rate(rate), origin(origin100ns), output(output, rate), input(input, rate)
{
}

double CaptureMixer::framePosition(std::int64_t time) const noexcept
{
    return double(time - origin) * rate / TicksPerSecond;
}

void CaptureMixer::push(CaptureEndpoint endpoint,
                        const float *samples,
                        std::size_t frames,
                        CapturePacketTime time,
                        std::int64_t receivedAt)
{
    if (!frames)
        return;
    auto &track = endpoint == CaptureEndpoint::Output ? output : input;
    const auto duration = double(frames) * track.step;
    const bool timed = time.timestamp100ns > 0 &&
                       std::abs(time.timestamp100ns - receivedAt) <= TicksPerSecond;
    const auto observed = timed ? framePosition(time.timestamp100ns)
                                : framePosition(receivedAt) - duration;
    const auto error = observed - track.packetEnd;
    const bool contiguous = track.received && !time.discontinuity &&
                            (!timed || !track.timed || time.devicePosition == track.nextDeviceFrame) &&
                            (timed ? std::abs(error) < rate * 0.025 : error < rate * 0.1);
    const auto start = contiguous ? track.packetEnd : observed;
    // Adjust the packet duration gradually to track drift without creating gaps from timestamp jitter.
    const auto correction = contiguous && timed
                                ? std::clamp(error * 0.1, -duration * 0.005, duration * 0.005)
                                : 0.0;
    const auto step = (duration + correction) / double(frames);
    auto previous = contiguous ? track.lastSample : track.stereo(samples);
    auto previousPosition = contiguous ? track.lastPosition : start;
    auto frame = std::max(nextFrame, static_cast<std::int64_t>(std::ceil(previousPosition)));
    const auto limit = nextFrame + std::int64_t(track.timeline.size());
    for (std::size_t i = contiguous ? 0 : 1; i < frames; ++i) {
        const auto value = track.stereo(samples + i * track.channels);
        const auto position = start + double(i) * step;
        const auto end = std::min(limit, static_cast<std::int64_t>(std::ceil(position)));
        while (frame < end) {
            const auto fraction = float((double(frame) - previousPosition) /
                                        (position - previousPosition));
            Stereo sample;
            for (int side = 0; side < Channels; ++side)
                sample[side] = previous[side] + (value[side] - previous[side]) * fraction;
            track.store(frame++, sample);
        }
        previous = value;
        previousPosition = position;
    }
    track.lastSample = previous;
    track.lastPosition = previousPosition;
    track.packetEnd = start + duration + correction;
    // A contiguous packet can replace this held sample range with interpolation across the boundary.
    const auto end = std::min(limit, static_cast<std::int64_t>(std::ceil(track.packetEnd)));
    while (frame < end)
        track.store(frame++, previous);
    track.nextDeviceFrame = time.devicePosition + frames;
    track.timed = timed;
    track.received = true;
}

bool CaptureMixer::skipBacklog(std::int64_t deadline) noexcept
{
    const auto due = static_cast<std::int64_t>(std::floor(framePosition(deadline)));
    if (due - nextFrame <= rate / 4)
        return false;
    nextFrame = due;
    return true;
}

bool CaptureMixer::read(float *stereo, std::size_t frames, std::int64_t deadline) noexcept
{
    if (framePosition(deadline) < double(nextFrame + std::int64_t(frames)))
        return false;
    for (std::size_t i = 0; i < frames; ++i, ++nextFrame) {
        const auto rendered = output.sampleAt(nextFrame);
        const auto captured = input.sampleAt(nextFrame);
        for (int side = 0; side < Channels; ++side)
            *stereo++ = 0.5f * (rendered[side] + captured[side]);
    }
    return true;
}
} // namespace spectrum::detail
