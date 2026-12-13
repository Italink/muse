#include <spectrum/Offline.h>
#include "private/AudioDecoderPrivate.h"

#include <windows.h>
#include <wrl/client.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>

#define STB_VORBIS_HEADER_ONLY
#include "../../3rdparty/stb_vorbis/stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace spectrum {
namespace {

using Microsoft::WRL::ComPtr;

void checkHr(HRESULT result, const char *operation)
{
    if (FAILED(result)) {
        std::ostringstream text;
        text << operation << " (0x" << std::hex << static_cast<unsigned long>(result) << ")";
        throw std::runtime_error(text.str());
    }
}

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    ComApartment()
    {
        if (result != RPC_E_CHANGED_MODE)
            checkHr(result, "Initialize COM");
    }

    ~ComApartment()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};

struct MediaFoundationGuard {
    MediaFoundationGuard()
    {
        checkHr(MFStartup(MF_VERSION), "Initialize Media Foundation");
    }

    ~MediaFoundationGuard()
    {
        MFShutdown();
    }
};

bool cancelledNow(const OfflineCancelCallback &isCancelled)
{
    return isCancelled && isCancelled();
}

void reportProgress(const OfflineProgressCallback &onProgress, double &lastReported, double value)
{
    if (!onProgress)
        return;
    const double clamped = std::clamp(value, 0.0, 1.0);
    if (clamped >= 1.0 || lastReported < 0.0 || clamped - lastReported >= 0.005) {
        lastReported = clamped;
        onProgress(clamped);
    }
}

std::size_t computeMaximumFrames(int sampleRate, double maxDurationSeconds)
{
    if (maxDurationSeconds <= 0.0)
        return std::numeric_limits<std::size_t>::max() / 16;
    const double frames = std::ceil(maxDurationSeconds * static_cast<double>(sampleRate));
    if (!std::isfinite(frames) || frames >= static_cast<double>(std::numeric_limits<std::size_t>::max() / 16))
        return std::numeric_limits<std::size_t>::max() / 16;
    return static_cast<std::size_t>(frames);
}

std::string durationLimitMessage(double maxDurationSeconds)
{
    std::ostringstream text;
    if (std::abs(maxDurationSeconds - 600.0) < 1e-6)
        text << "Audio files are limited to 10 minutes; use a shorter clip";
    else
        text << "Audio file exceeds maximum supported duration of " << maxDurationSeconds << " seconds";
    return text.str();
}

Result<DecodedAudio> decodeVorbisFile(FILE *source,
                                      const detail::InternalDecodeOptions &options,
                                      const OfflineProgressCallback &onProgress,
                                      const OfflineCancelCallback &isCancelled)
{
    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};
    int error = 0;
    std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> decoder(
        stb_vorbis_open_file(source, 0, &error, nullptr), &stb_vorbis_close);
    if (!decoder)
        return Error{ErrorCode::InputFailure,
                     "Open Ogg Vorbis failed (decoder code " + std::to_string(error) + ")"};
    const auto info = stb_vorbis_get_info(decoder.get());
    if (info.sample_rate < 8000 || info.sample_rate > 192000 || info.channels < 1 ||
        info.channels > 8)
        return Error{ErrorCode::InputFailure, "Unsupported decoded Ogg Vorbis format"};
    if (!options.allowMultichannelVorbis && info.channels > 2)
        return Error{ErrorCode::InputFailure, "Ogg Vorbis playback supports mono or stereo audio"};

    DecodedAudio data;
    data.sampleRate = static_cast<int>(info.sample_rate);
    data.channels = info.channels;

    const auto expectedFrames =
        static_cast<std::size_t>(stb_vorbis_stream_length_in_samples(decoder.get()));
    error = stb_vorbis_get_error(decoder.get());
    if (error != VORBIS__no_error)
        return Error{ErrorCode::InputFailure,
                     "Read Ogg Vorbis duration failed (decoder code " + std::to_string(error) + ")"};

    const std::size_t maximumFrames = computeMaximumFrames(data.sampleRate, options.maxDurationSeconds);
    if (expectedFrames > maximumFrames)
        return Error{ErrorCode::InputFailure, durationLimitMessage(options.maxDurationSeconds)};
    if (expectedFrames > 0)
        data.samples.reserve(expectedFrames * static_cast<std::size_t>(data.channels));

    std::vector<float> block(static_cast<std::size_t>(4096) * static_cast<std::size_t>(data.channels));
    double lastProgress = -1.0;
    reportProgress(onProgress, lastProgress, 0.0);

    while (true) {
        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};
        const int frames = stb_vorbis_get_samples_float_interleaved(
            decoder.get(), data.channels, block.data(), static_cast<int>(block.size()));
        error = stb_vorbis_get_error(decoder.get());
        if (error > VORBIS_need_more_data)
            return Error{ErrorCode::InputFailure,
                         "Decode Ogg Vorbis failed (decoder code " + std::to_string(error) + ")"};
        if (frames <= 0)
            break;
        if (data.frames() + static_cast<std::size_t>(frames) > maximumFrames)
            return Error{ErrorCode::InputFailure, durationLimitMessage(options.maxDurationSeconds)};
        const std::size_t sampleCount =
            static_cast<std::size_t>(frames) * static_cast<std::size_t>(data.channels);
        for (std::size_t i = 0; i < sampleCount; ++i)
            if (!std::isfinite(block[i]))
                block[i] = 0.0f;
        data.samples.insert(data.samples.end(), block.begin(), block.begin() + sampleCount);
        if (expectedFrames > 0)
            reportProgress(onProgress,
                           lastProgress,
                           std::min(0.99, static_cast<double>(data.frames()) / expectedFrames));
    }

    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};
    if (data.frames() < options.minFrames || (expectedFrames > 0 && data.frames() < expectedFrames))
        return Error{ErrorCode::InputFailure, "Ogg Vorbis audio is too short or truncated"};

    reportProgress(onProgress, lastProgress, 1.0);
    return data;
}

Result<DecodedAudio> decodeMediaFoundationFile(const std::filesystem::path &path,
                                               const detail::InternalDecodeOptions &options,
                                               const OfflineProgressCallback &onProgress,
                                               const OfflineCancelCallback &isCancelled)
{
    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};

    ComApartment apartment;
    MediaFoundationGuard foundation;

    ComPtr<IMFSourceReader> reader;
    checkHr(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader), "Open audio file");

    constexpr DWORD audioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    checkHr(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE),
            "Select audio streams");
    checkHr(reader->SetStreamSelection(audioStream, TRUE), "Select first audio stream");

    ComPtr<IMFMediaType> requestedType;
    checkHr(MFCreateMediaType(&requestedType), "Create audio type");
    checkHr(requestedType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "Set audio type");
    checkHr(requestedType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float), "Select float audio");
    checkHr(reader->SetCurrentMediaType(audioStream, nullptr, requestedType.Get()),
            "Decode audio as float");

    auto readFormat = [&](int &outRate, int &outChannels) {
        ComPtr<IMFMediaType> actual;
        checkHr(reader->GetCurrentMediaType(audioStream, &actual), "Read decoded audio format");
        UINT32 rate = 0;
        UINT32 channels = 0;
        checkHr(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate), "Read audio sample rate");
        checkHr(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels), "Read audio channels");
        if (rate < 8000 || rate > 192000 || channels < 1 || channels > 8)
            throw std::runtime_error("Unsupported decoded audio format");
        outRate = static_cast<int>(rate);
        outChannels = static_cast<int>(channels);
    };

    DecodedAudio data;
    readFormat(data.sampleRate, data.channels);

    double estimatedDurationSeconds = 0.0;
    PROPVARIANT durationProp;
    PropVariantInit(&durationProp);
    if (SUCCEEDED(reader->GetPresentationAttribute(
            static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &durationProp))) {
        if (durationProp.vt == VT_UI8)
            estimatedDurationSeconds = static_cast<double>(durationProp.uhVal.QuadPart) / 1e7;
        else if (durationProp.vt == VT_I8 && durationProp.hVal.QuadPart > 0)
            estimatedDurationSeconds = static_cast<double>(durationProp.hVal.QuadPart) / 1e7;
    }
    PropVariantClear(&durationProp);

    std::size_t maximumFrames = computeMaximumFrames(data.sampleRate, options.maxDurationSeconds);
    if (estimatedDurationSeconds > 0.0) {
        const double reserveFrames =
            std::min(estimatedDurationSeconds * static_cast<double>(data.sampleRate),
                     static_cast<double>(std::min<std::size_t>(maximumFrames, 48000ull * 600ull)));
        if (reserveFrames > 0.0)
            data.samples.reserve(static_cast<std::size_t>(reserveFrames) *
                                 static_cast<std::size_t>(data.channels));
    }

    double lastProgress = -1.0;
    reportProgress(onProgress, lastProgress, 0.0);

    while (true) {
        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        checkHr(reader->ReadSample(audioStream, 0, nullptr, &flags, nullptr, &sample),
                "Decode audio sample");
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            if (!data.samples.empty())
                return Error{ErrorCode::InputFailure, "Changing audio format is unsupported"};
            readFormat(data.sampleRate, data.channels);
            maximumFrames = computeMaximumFrames(data.sampleRate, options.maxDurationSeconds);
        }
        if (sample) {
            ComPtr<IMFMediaBuffer> buffer;
            checkHr(sample->ConvertToContiguousBuffer(&buffer), "Read decoded buffer");
            BYTE *bytes = nullptr;
            DWORD length = 0;
            checkHr(buffer->Lock(&bytes, nullptr, &length), "Lock decoded buffer");
            const std::size_t frameBytes =
                static_cast<std::size_t>(data.channels) * sizeof(float);
            const std::size_t frameCount = frameBytes > 0 ? static_cast<std::size_t>(length) / frameBytes : 0;
            const std::size_t sampleCount = frameCount * static_cast<std::size_t>(data.channels);
            if (data.frames() + frameCount > maximumFrames) {
                buffer->Unlock();
                return Error{ErrorCode::InputFailure,
                             durationLimitMessage(options.maxDurationSeconds)};
            }
            const std::size_t offset = data.samples.size();
            data.samples.resize(offset + sampleCount);
            if (sampleCount > 0) {
                std::memcpy(data.samples.data() + offset, bytes, sampleCount * sizeof(float));
                for (std::size_t i = 0; i < sampleCount; ++i)
                    if (!std::isfinite(data.samples[offset + i]))
                        data.samples[offset + i] = 0.0f;
            }
            buffer->Unlock();
            if (estimatedDurationSeconds > 0.0)
                reportProgress(onProgress,
                               lastProgress,
                               std::min(0.99, data.durationSeconds() / estimatedDurationSeconds));
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            break;
    }

    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};
    if (data.frames() < options.minFrames)
        return Error{ErrorCode::InputFailure, "Audio clip is too short"};

    reportProgress(onProgress, lastProgress, 1.0);
    return data;
}

} // namespace

namespace detail {

Result<DecodedAudio> decodeAudioFileInternal(const std::filesystem::path &path,
                                             const InternalDecodeOptions &options,
                                             const OfflineProgressCallback &onProgress,
                                             const OfflineCancelCallback &isCancelled)
{
    if (path.empty())
        return Error{ErrorCode::InvalidSource, "Audio file path is empty"};
    if (!std::isfinite(options.maxDurationSeconds) || options.maxDurationSeconds < 0.0)
        return Error{ErrorCode::InvalidConfiguration, "Invalid decode duration limit"};
    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Audio decoding cancelled"};

    try {
        FILE *source = nullptr;
        if (_wfopen_s(&source, path.c_str(), L"rb") == 0 && source) {
            std::unique_ptr<FILE, decltype(&std::fclose)> file(source, &std::fclose);
            char signature[4]{};
            const auto length = std::fread(signature, 1, sizeof(signature), file.get());
            if (length == sizeof(signature) && std::memcmp(signature, "OggS", sizeof(signature)) == 0) {
                std::rewind(file.get());
                return decodeVorbisFile(file.get(), options, onProgress, isCancelled);
            }
        }
        return decodeMediaFoundationFile(path, options, onProgress, isCancelled);
    } catch (const std::bad_alloc &) {
        return Error{ErrorCode::AllocationFailed, "Out of memory while decoding audio file"};
    } catch (const std::exception &error) {
        return Error{ErrorCode::InputFailure, error.what()};
    }
}

} // namespace detail

Result<DecodedAudio> decodeAudioFile(const std::filesystem::path &path,
                                     const DecodeAudioOptions &options,
                                     OfflineProgressCallback onProgress,
                                     OfflineCancelCallback isCancelled)
{
    detail::InternalDecodeOptions internal;
    internal.maxDurationSeconds = options.maxDurationSeconds;
    internal.minFrames = 1;
    internal.allowMultichannelVorbis = true;
    return detail::decodeAudioFileInternal(path, internal, onProgress, isCancelled);
}

} // namespace spectrum
