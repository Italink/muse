#include <spectrum/Session.h>
#include "private/CaptureMixerPrivate.h"
#include "private/PcmExchangePrivate.h"
#include "private/FrameExchangePrivate.h"
#include "private/ConfigurationControlPrivate.h"
#include "private/SessionAccessPrivate.h"
#include "private/AudioDecoderPrivate.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmsystem.h>
#include <wrl/client.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace spectrum {

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

namespace {
std::string utf8(const wchar_t *value)
{
    if (!value)
        return {};
    const int count = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    std::string text(count, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, text.data(), count, nullptr, nullptr);
    if (!text.empty())
        text.pop_back();
    return text;
}

void check(HRESULT result, const char *operation)
{
    if (FAILED(result)) {
        std::ostringstream text;
        text << operation << " (0x" << std::hex << static_cast<unsigned long>(result) << ")";
        throw std::runtime_error(text.str());
    }
}

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Apartment()
    {
        if (result != RPC_E_CHANGED_MODE)
            check(result, "Initialize COM");
    }
    ~Apartment()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};

struct MixFormat {
    WAVEFORMATEX *value = nullptr;
    ~MixFormat()
    {
        CoTaskMemFree(value);
    }
};

struct Event {
    HANDLE value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Event()
    {
        if (value)
            CloseHandle(value);
    }
};

std::wstring endpointId(IMMDevice *device)
{
    LPWSTR value = nullptr;
    check(device->GetId(&value), "Read audio endpoint ID");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, &CoTaskMemFree);
    return value;
}

std::string endpointName(IMMDevice *device)
{
    std::string name;
    ComPtr<IPropertyStore> properties;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
        PROPVARIANT property;
        PropVariantInit(&property);
        if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &property)) &&
            property.vt == VT_LPWSTR)
            name = utf8(property.pwszVal);
        PropVariantClear(&property);
    }
    return name.empty() ? utf8(endpointId(device).c_str()) : name;
}

std::wstring defaultEndpointId(IMMDeviceEnumerator *enumerator, EDataFlow direction)
{
    ComPtr<IMMDevice> device;
    const HRESULT result = enumerator->GetDefaultAudioEndpoint(direction, eMultimedia, &device);
    if (result == E_NOTFOUND)
        return {};
    check(result, "Get default audio endpoint");
    return endpointId(device.Get());
}

float decode(const BYTE *bytes, int bits, bool floating)
{
    if (floating && bits == 32) {
        float x;
        std::memcpy(&x, bytes, sizeof(x));
        return std::isfinite(x) ? x : 0;
    }
    if (floating && bits == 64) {
        double x;
        std::memcpy(&x, bytes, sizeof(x));
        return std::isfinite(x) ? float(x) : 0;
    }
    if (bits == 8)
        return (int(*bytes) - 128) / 128.0f;
    if (bits == 16) {
        std::int16_t x;
        std::memcpy(&x, bytes, sizeof(x));
        return x / 32768.0f;
    }
    if (bits == 24) {
        std::int32_t x = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
        if (x & 0x800000)
            x |= static_cast<std::int32_t>(0xff000000u);
        return x / 8388608.0f;
    }
    std::int32_t x;
    std::memcpy(&x, bytes, sizeof(x));
    return float(x / 2147483648.0);
}

class DeviceCapture {
public:
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    MixFormat format;
    Event event;
    std::vector<float> values;
    std::string name;
    std::wstring id;
    bool floating = false;
    bool started = false;
    EDataFlow direction;

    DeviceCapture(EDataFlow direction, const std::wstring &selectedId)
        : direction(direction)
    {
        check(CoCreateInstance(
                  __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)),
              "Create device enumerator");
        if (selectedId.empty())
            check(enumerator->GetDefaultAudioEndpoint(direction, eMultimedia, &device),
                  direction == eRender ? "Get default audio output" : "Get default audio input");
        else
            check(enumerator->GetDevice(selectedId.c_str(), &device),
                  direction == eRender ? "Get selected audio output" : "Get selected audio input");
        ComPtr<IMMEndpoint> endpoint;
        check(device.As(&endpoint), "Query endpoint direction");
        EDataFlow actual;
        check(endpoint->GetDataFlow(&actual), "Read endpoint direction");
        if (actual != direction)
            throw std::runtime_error(direction == eCapture
                                         ? "Selected device is not an audio input"
                                         : "Selected device is not an audio output");
        id = endpointId(device.Get());
        name = endpointName(device.Get());
        check(device->Activate(__uuidof(IAudioClient),
                               CLSCTX_ALL,
                               nullptr,
                               reinterpret_cast<void **>(client.GetAddressOf())),
              "Activate WASAPI");
        check(client->GetMixFormat(&format.value), "Get audio mix format");
        const auto *wave = format.value;
        floating = wave->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        bool pcm = wave->wFormatTag == WAVE_FORMAT_PCM;
        if (wave->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wave->cbSize >= 22) {
            const auto *extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(wave);
            floating = IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
            pcm = IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_PCM);
        }
        if ((!floating && !pcm) || !wave->nChannels || wave->nChannels > PcmBlock::MaxChannels ||
            wave->nSamplesPerSec < 8000 || wave->nSamplesPerSec > 192000 ||
            (floating && wave->wBitsPerSample != 32 && wave->wBitsPerSample != 64) ||
            (!floating && wave->wBitsPerSample != 8 && wave->wBitsPerSample != 16 &&
             wave->wBitsPerSample != 24 && wave->wBitsPerSample != 32))
            throw std::runtime_error("Unsupported mix format");
        if (!event.value)
            throw std::runtime_error("Cannot create audio event");
        const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                            (direction == eRender ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0);
        const auto initialized =
            client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, wave, nullptr);
        if (initialized == E_ACCESSDENIED && direction == eCapture)
            throw std::runtime_error("Microphone access denied; enable microphone access for "
                                     "desktop apps in Windows privacy settings");
        check(initialized, "Initialize audio capture");
        check(client->SetEventHandle(event.value), "Set audio event");
        check(client->GetService(IID_PPV_ARGS(&capture)), "Get audio capture service");
        UINT32 bufferFrames = 0;
        check(client->GetBufferSize(&bufferFrames), "Get audio buffer size");
        values.resize(std::size_t(bufferFrames) * wave->nChannels);
    }

    ~DeviceCapture()
    {
        if (started)
            client->Stop();
    }

    void start()
    {
        check(client->Start(), direction == eRender ? "Start audio output capture"
                                                   : "Start audio input capture");
        started = true;
    }

    detail::CaptureLayout layout() const noexcept
    {
        const auto *wave = format.value;
        const auto mask = wave->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wave->cbSize >= 22
                              ? reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(wave)->dwChannelMask
                              : 0;
        return {{int(wave->nSamplesPerSec), wave->nChannels}, mask};
    }

    std::int64_t bufferDuration100ns() const noexcept
    {
        const auto frames = std::int64_t(values.size() / format.value->nChannels);
        return frames * detail::CaptureMixer::TicksPerSecond / format.value->nSamplesPerSec;
    }

    bool targetChanged(bool followDefault) const
    {
        if (followDefault && defaultEndpointId(enumerator.Get(), direction) != id)
            return true;
        DWORD state = 0;
        check(device->GetState(&state), "Read audio endpoint state");
        if (state != DEVICE_STATE_ACTIVE)
            throw std::runtime_error("Selected audio device is unavailable; waiting to reconnect");
        return false;
    }

    template <class Consume, class Cancelled>
    bool drain(const Consume &consume, const Cancelled &cancelled)
    {
        UINT32 available = 0;
        bool received = false;
        check(capture->GetNextPacketSize(&available), "Get audio packet size");
        while (available && !cancelled()) {
            BYTE *bytes = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 position = 0, timestamp = 0;
            check(capture->GetBuffer(&bytes, &frames, &flags, &position, &timestamp),
                  "Read audio packet");
            const auto *wave = format.value;
            const auto count = std::size_t(frames) * wave->nChannels;
            if (values.size() < count)
                values.resize(count);
            const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) || !bytes;
            if (silent)
                std::fill_n(values.data(), count, 0.0f);
            else if (floating && wave->wBitsPerSample == 32 &&
                     wave->nBlockAlign == wave->nChannels * sizeof(float))
                std::memcpy(values.data(), bytes, count * sizeof(float));
            else
                for (UINT32 i = 0; i < frames; ++i)
                    for (int ch = 0; ch < wave->nChannels; ++ch)
                        values[std::size_t(i) * wave->nChannels + ch] =
                            decode(bytes + std::size_t(i) * wave->nBlockAlign +
                                       ch * (wave->wBitsPerSample / 8),
                                   wave->wBitsPerSample,
                                   floating);
            check(capture->ReleaseBuffer(frames), "Release audio packet");
            const detail::CapturePacketTime timing{
                position,
                flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR ? 0 : std::int64_t(timestamp),
                (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0};
            consume(values.data(), frames, timing);
            received = true;
            check(capture->GetNextPacketSize(&available), "Get next audio packet");
        }
        return received;
    }
};

class CaptureClock {
public:
    CaptureClock()
    {
        QueryPerformanceFrequency(&frequency);
    }

    std::int64_t now100ns() const noexcept
    {
        LARGE_INTEGER counter;
        QueryPerformanceCounter(&counter);
        constexpr auto scale = detail::CaptureMixer::TicksPerSecond;
        return counter.QuadPart / frequency.QuadPart * scale +
               counter.QuadPart % frequency.QuadPart * scale / frequency.QuadPart;
    }

private:
    LARGE_INTEGER frequency{};
};

struct AudioData {
    int rate = 48000;
    int channels = 1;
    std::vector<float> samples;
    std::size_t frames() const
    {
        return samples.size() / channels;
    }
};

std::shared_ptr<AudioData> loadAudio(const SourceConfig &request,
                                     const std::function<bool()> &cancelled)
{
    detail::InternalDecodeOptions options;
    options.maxDurationSeconds = 600.0;
    options.minFrames = 2048;
    options.allowMultichannelVorbis = false;
    auto decoded = detail::decodeAudioFileInternal(request.path, options, {}, cancelled);
    if (!decoded) {
        if (decoded.error().code == ErrorCode::Cancelled)
            return std::make_shared<AudioData>();
        throw std::runtime_error(decoded.error().message);
    }
    auto data = std::make_shared<AudioData>();
    data->rate = decoded.value().sampleRate;
    data->channels = decoded.value().channels;
    data->samples = std::move(decoded.value().samples);
    return data;
}

class Player {
public:
    HWAVEOUT device = nullptr;
    WAVEHDR header{};
    std::vector<short> pcm;
    bool prepared = false;
    int blockAlign = 2;

    Player(const AudioData &audio, std::size_t begin, std::size_t end)
    {
        const int channels = std::min(audio.channels, 2);
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nSamplesPerSec = audio.rate;
        format.nChannels = WORD(channels);
        format.wBitsPerSample = 16;
        format.nBlockAlign = WORD(channels * 2);
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        blockAlign = format.nBlockAlign;
        pcm.resize((end - begin) * channels);
        for (std::size_t i = begin; i < end; ++i)
            for (int ch = 0; ch < channels; ++ch) {
                const float x = audio.samples[i * audio.channels + ch];
                pcm[(i - begin) * channels + ch] =
                    short(std::clamp(std::isfinite(x) ? x : 0.0f, -1.0f, 1.0f) * 32767);
            }
        if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error(
                "Cannot open audio playback; disable sound to preview silently");
        header.lpData = reinterpret_cast<LPSTR>(pcm.data());
        header.dwBufferLength = DWORD(pcm.size() * sizeof(short));
        if (waveOutPrepareHeader(device, &header, sizeof(header)) != MMSYSERR_NOERROR) {
            waveOutClose(device);
            device = nullptr;
            throw std::runtime_error("Cannot prepare audio playback");
        }
        prepared = true;
        if (waveOutWrite(device, &header, sizeof(header)) != MMSYSERR_NOERROR) {
            waveOutUnprepareHeader(device, &header, sizeof(header));
            waveOutClose(device);
            device = nullptr;
            throw std::runtime_error("Cannot start audio playback");
        }
    }

    ~Player()
    {
        if (device) {
            waveOutReset(device);
            if (prepared)
                waveOutUnprepareHeader(device, &header, sizeof(header));
            waveOutClose(device);
        }
    }

    std::size_t position() const
    {
        MMTIME time{};
        time.wType = TIME_BYTES;
        if (waveOutGetPosition(device, &time, sizeof(time)) != MMSYSERR_NOERROR ||
            time.wType != TIME_BYTES)
            throw std::runtime_error("Cannot read audio playback clock");
        return time.u.cb / blockAlign;
    }
    void pause(bool value)
    {
        if (value)
            waveOutPause(device);
        else
            waveOutRestart(device);
    }
    bool done() const
    {
        return (header.dwFlags & WHDR_DONE) != 0;
    }
};
} // namespace

namespace {
template <class Device> std::vector<Device> enumerateAudioDevices(EDataFlow direction)
{
    Apartment apartment;
    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(
              __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)),
          "Create device enumerator");
    const auto defaultId = defaultEndpointId(enumerator.Get(), direction);
    ComPtr<IMMDeviceCollection> devices;
    check(enumerator->EnumAudioEndpoints(direction, DEVICE_STATE_ACTIVE, &devices),
          "List audio endpoints");
    UINT count = 0;
    check(devices->GetCount(&count), "Count audio endpoints");
    std::vector<Device> result;
    result.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        check(devices->Item(i, &device), "Read audio endpoint");
        Device entry;
        entry.id = endpointId(device.Get());
        entry.name = endpointName(device.Get());
        entry.isDefault = entry.id == defaultId;
        result.push_back(std::move(entry));
    }
    return result;
}
} // namespace

std::vector<AudioOutputDevice> audioOutputDevices()
{
    return enumerateAudioDevices<AudioOutputDevice>(eRender);
}
std::vector<AudioInputDevice> audioInputDevices()
{
    return enumerateAudioDevices<AudioInputDevice>(eCapture);
}

#include "private/SessionRuntime.inl"
} // namespace spectrum
