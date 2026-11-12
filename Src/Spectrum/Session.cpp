#include "Session.h"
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
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#define STB_VORBIS_HEADER_ONLY
#include "../../3rdparty/stb_vorbis/stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY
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
std::string utf8(const wchar_t* value)
{
    if (!value) return {};
    const int count = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    std::string text(count, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, text.data(), count, nullptr, nullptr);
    if (!text.empty()) text.pop_back();
    return text;
}

void check(HRESULT result, const char* operation)
{
    if (FAILED(result)) {
        std::ostringstream text;
        text << operation << " (0x" << std::hex << static_cast<unsigned long>(result) << ")";
        throw std::runtime_error(text.str());
    }
}

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Apartment() { if (result != RPC_E_CHANGED_MODE) check(result, "Initialize COM"); }
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct MediaFoundation {
    MediaFoundation() { check(MFStartup(MF_VERSION), "Initialize Media Foundation"); }
    ~MediaFoundation() { MFShutdown(); }
};

struct MixFormat {
    WAVEFORMATEX* value = nullptr;
    ~MixFormat() { CoTaskMemFree(value); }
};

struct Event {
    HANDLE value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Event() { if (value) CloseHandle(value); }
};

std::wstring endpointId(IMMDevice* device)
{
    LPWSTR value = nullptr;
    check(device->GetId(&value), "Read audio output ID");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, &CoTaskMemFree);
    return value;
}

std::string endpointName(IMMDevice* device)
{
    std::string name;
    ComPtr<IPropertyStore> properties;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
        PROPVARIANT property;
        PropVariantInit(&property);
        if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &property)) && property.vt == VT_LPWSTR)
            name = utf8(property.pwszVal);
        PropVariantClear(&property);
    }
    return name.empty() ? utf8(endpointId(device).c_str()) : name;
}

std::wstring defaultOutputId(IMMDeviceEnumerator* enumerator)
{
    ComPtr<IMMDevice> device;
    const HRESULT result = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
    if (result == E_NOTFOUND) return {};
    check(result, "Get default audio output");
    return endpointId(device.Get());
}

float decode(const BYTE* bytes, int bits, bool floating)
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
    if (bits == 8) return (int(*bytes) - 128) / 128.0f;
    if (bits == 16) {
        std::int16_t x;
        std::memcpy(&x, bytes, sizeof(x));
        return x / 32768.0f;
    }
    if (bits == 24) {
        std::int32_t x = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
        if (x & 0x800000) x |= static_cast<std::int32_t>(0xff000000u);
        return x / 8388608.0f;
    }
    std::int32_t x;
    std::memcpy(&x, bytes, sizeof(x));
    return float(x / 2147483648.0);
}

class Loopback {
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

    explicit Loopback(const std::wstring& selectedId = {})
    {
        check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)), "Create device enumerator");
        if (selectedId.empty())
            check(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device), "Get default audio output");
        else
            check(enumerator->GetDevice(selectedId.c_str(), &device), "Get selected audio output");
        id = endpointId(device.Get());
        name = endpointName(device.Get());
        check(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf())), "Activate WASAPI");
        check(client->GetMixFormat(&format.value), "Get audio mix format");
        const auto* wave = format.value;
        floating = wave->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        bool pcm = wave->wFormatTag == WAVE_FORMAT_PCM;
        if (wave->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wave->cbSize >= 22) {
            const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wave);
            floating = IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
            pcm = IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_PCM);
        }
        if ((!floating && !pcm) || !wave->nChannels || wave->nSamplesPerSec < 8000 ||
            (floating && wave->wBitsPerSample != 32 && wave->wBitsPerSample != 64) ||
            (!floating && wave->wBitsPerSample != 8 && wave->wBitsPerSample != 16 && wave->wBitsPerSample != 24 && wave->wBitsPerSample != 32))
            throw std::runtime_error("Unsupported mix format");
        if (!event.value) throw std::runtime_error("Cannot create audio event");
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
            0, 0, wave, nullptr), "Initialize loopback");
        check(client->SetEventHandle(event.value), "Set audio event");
        check(client->GetService(IID_PPV_ARGS(&capture)), "Get audio capture service");
        UINT32 bufferFrames = 0;
        check(client->GetBufferSize(&bufferFrames), "Get audio buffer size");
        values.resize(std::size_t(bufferFrames) * wave->nChannels);
        check(client->Start(), "Start audio capture");
        started = true;
    }

    ~Loopback() { if (started) client->Stop(); }

    bool targetChanged(bool followDefault) const
    {
        if (followDefault && defaultOutputId(enumerator.Get()) != id) return true;
        DWORD state = 0;
        check(device->GetState(&state), "Read audio output state");
        if (state != DEVICE_STATE_ACTIVE) throw std::runtime_error("Selected audio output is unavailable; waiting to reconnect");
        return false;
    }

    template<class Consume, class Cancelled>
    bool read(const Consume& consume, const Cancelled& cancelled)
    {
        if (WaitForSingleObject(event.value, 10) == WAIT_FAILED) throw std::runtime_error("Audio wait failed");
        UINT32 available = 0;
        bool received = false;
        check(capture->GetNextPacketSize(&available), "Get audio packet size");
        while (available && !cancelled()) {
            BYTE* bytes = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            check(capture->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr), "Read audio packet");
            const auto* wave = format.value;
            const auto count = std::size_t(frames) * wave->nChannels;
            if (values.size() < count) values.resize(count);
            const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) || !bytes;
            if (silent) std::fill_n(values.data(), count, 0.0f);
            else if (floating && wave->wBitsPerSample == 32 && wave->nBlockAlign == wave->nChannels * sizeof(float))
                std::memcpy(values.data(), bytes, count * sizeof(float));
            else for (UINT32 i = 0; i < frames; ++i)
                for (int ch = 0; ch < wave->nChannels; ++ch)
                    values[std::size_t(i) * wave->nChannels + ch] =
                        decode(bytes + std::size_t(i) * wave->nBlockAlign + ch * (wave->wBitsPerSample / 8), wave->wBitsPerSample, floating);
            check(capture->ReleaseBuffer(frames), "Release audio packet");
            consume(values.data(), frames, wave->nChannels, (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0);
            received = true;
            check(capture->GetNextPacketSize(&available), "Get next audio packet");
        }
        return received;
    }
};

struct AudioData {
    int rate = 48000;
    int channels = 1;
    std::vector<float> samples;
    std::size_t frames() const { return samples.size() / channels; }
};

std::shared_ptr<AudioData> loadVorbis(FILE* source, const std::function<bool()>& cancelled)
{
    int error = 0;
    std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> decoder(
        stb_vorbis_open_file(source, 0, &error, nullptr), &stb_vorbis_close);
    if (!decoder) throw std::runtime_error("Open Ogg Vorbis failed (decoder code " + std::to_string(error) + ")");
    const auto info = stb_vorbis_get_info(decoder.get());
    if (info.sample_rate < 8000 || info.sample_rate > 192000 || info.channels < 1 || info.channels > 8)
        throw std::runtime_error("Unsupported decoded Ogg Vorbis format");
    if (info.channels > 2) throw std::runtime_error("Ogg Vorbis playback supports mono or stereo audio");
    auto data = std::make_shared<AudioData>();
    data->rate = int(info.sample_rate); data->channels = info.channels;
    const auto expectedFrames = stb_vorbis_stream_length_in_samples(decoder.get());
    error = stb_vorbis_get_error(decoder.get());
    if (error != VORBIS__no_error) throw std::runtime_error("Read Ogg Vorbis duration failed (decoder code " + std::to_string(error) + ")");
    const std::size_t maximumFrames = std::size_t(data->rate) * 600;
    if (expectedFrames > maximumFrames) throw std::runtime_error("Audio files are limited to 10 minutes; use a shorter clip");
    if (expectedFrames) data->samples.reserve(std::size_t(expectedFrames) * data->channels);
    std::vector<float> block(std::size_t(4096) * data->channels);
    while (!cancelled()) {
        const int frames = stb_vorbis_get_samples_float_interleaved(decoder.get(), data->channels, block.data(), int(block.size()));
        error = stb_vorbis_get_error(decoder.get());
        if (error > VORBIS_need_more_data) throw std::runtime_error("Decode Ogg Vorbis failed (decoder code " + std::to_string(error) + ")");
        if (!frames) break;
        if (data->frames() + frames > maximumFrames) throw std::runtime_error("Audio files are limited to 10 minutes; use a shorter clip");
        data->samples.insert(data->samples.end(), block.begin(), block.begin() + std::size_t(frames) * data->channels);
    }
    if (!cancelled() && (data->frames() < 2048 || (expectedFrames && data->frames() < expectedFrames)))
        throw std::runtime_error("Ogg Vorbis audio is too short or truncated");
    return data;
}

std::shared_ptr<AudioData> loadAudio(const SourceConfig& request, const std::function<bool()>& cancelled)
{
    auto data = std::make_shared<AudioData>();
    FILE* source = nullptr;
    if (_wfopen_s(&source, request.path.c_str(), L"rb") == 0) {
        std::unique_ptr<FILE, decltype(&std::fclose)> file(source, &std::fclose);
        char signature[4]{};
        const auto length = std::fread(signature, 1, sizeof(signature), file.get());
        if (length == sizeof(signature) && std::memcmp(signature, "OggS", sizeof(signature)) == 0) {
            std::rewind(file.get());
            return loadVorbis(file.get(), cancelled);
        }
    }
    MediaFoundation foundation;
    ComPtr<IMFSourceReader> reader;
    check(MFCreateSourceReaderFromURL(request.path.c_str(), nullptr, &reader), "Open audio file");
    constexpr DWORD audioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    check(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE), "Select audio streams");
    check(reader->SetStreamSelection(audioStream, TRUE), "Select first audio stream");
    ComPtr<IMFMediaType> type;
    check(MFCreateMediaType(&type), "Create audio type");
    check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "Set audio type");
    check(type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float), "Select float audio");
    check(reader->SetCurrentMediaType(audioStream, nullptr, type.Get()), "Decode audio as float");
    ComPtr<IMFMediaType> actual;
    check(reader->GetCurrentMediaType(audioStream, &actual), "Read decoded audio format");
    UINT32 rate = 0, channels = 0;
    check(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate), "Read audio sample rate");
    check(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels), "Read audio channels");
    if (rate < 8000 || rate > 192000 || channels < 1 || channels > 8) throw std::runtime_error("Unsupported decoded audio format");
    data->rate = int(rate);
    data->channels = int(channels);
    while (!cancelled()) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        check(reader->ReadSample(audioStream, 0, nullptr, &flags, nullptr, &sample), "Decode audio sample");
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) throw std::runtime_error("Changing audio format is unsupported");
        if (sample) {
            ComPtr<IMFMediaBuffer> buffer;
            check(sample->ConvertToContiguousBuffer(&buffer), "Read decoded buffer");
            BYTE* bytes = nullptr;
            DWORD length = 0;
            check(buffer->Lock(&bytes, nullptr, &length), "Lock decoded buffer");
            const std::size_t offset = data->samples.size();
            data->samples.resize(offset + length / sizeof(float));
            std::memcpy(data->samples.data() + offset, bytes, length - length % sizeof(float));
            buffer->Unlock();
            if (data->samples.size() > std::size_t(rate) * channels * 600)
                throw std::runtime_error("Audio files are limited to 10 minutes; use a shorter clip");
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    if (!cancelled() && data->frames() < 2048) throw std::runtime_error("Audio clip is too short");
    return data;
}

class Player {
public:
    HWAVEOUT device = nullptr;
    WAVEHDR header{};
    std::vector<short> pcm;
    bool prepared = false;
    int blockAlign = 2;

    Player(const AudioData& audio, std::size_t begin, std::size_t end)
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
                pcm[(i - begin) * channels + ch] = short(std::clamp(std::isfinite(x) ? x : 0.0f, -1.0f, 1.0f) * 32767);
            }
        if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error("Cannot open audio playback; disable sound to preview silently");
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
            if (prepared) waveOutUnprepareHeader(device, &header, sizeof(header));
            waveOutClose(device);
        }
    }

    std::size_t position() const
    {
        MMTIME time{};
        time.wType = TIME_BYTES;
        if (waveOutGetPosition(device, &time, sizeof(time)) != MMSYSERR_NOERROR || time.wType != TIME_BYTES)
            throw std::runtime_error("Cannot read audio playback clock");
        return time.u.cb / blockAlign;
    }
    void pause(bool value) { if (value) waveOutPause(device); else waveOutRestart(device); }
    bool done() const { return (header.dwFlags & WHDR_DONE) != 0; }
};
}

std::vector<AudioOutputDevice> audioOutputDevices()
{
    Apartment apartment;
    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)), "Create device enumerator");
    const auto defaultId = defaultOutputId(enumerator.Get());
    ComPtr<IMMDeviceCollection> devices;
    check(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices), "List audio outputs");
    UINT count = 0;
    check(devices->GetCount(&count), "Count audio outputs");
    std::vector<AudioOutputDevice> result;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        check(devices->Item(i, &device), "Read audio output");
        AudioOutputDevice entry;
        entry.id = endpointId(device.Get());
        entry.name = endpointName(device.Get());
        entry.isDefault = entry.id == defaultId;
        result.push_back(std::move(entry));
    }
    return result;
}

struct AudioSession::Impl {
    mutable std::mutex mutex;
    std::condition_variable changed;
    SourceConfig source;
    AnalysisConfig settings;
    SessionSnapshot current;
    std::atomic<bool> running{true}, paused{false};
    std::atomic<unsigned> generation{0};
    std::atomic<unsigned> configRevision{0};
    std::thread worker;

    struct Stream {
        SpectrumAnalyzer analyser;
        unsigned revision;
        Stream(int rate, int channels, const AnalysisConfig& value, unsigned version)
            : analyser(rate, channels, value), revision(version) {}
    };

    template<class Cancelled>
    std::size_t feed(Stream& stream, const float* values, std::size_t frames, int channels, const Cancelled& cancelled)
    {
        std::size_t offset = 0;
        while (offset < frames && !cancelled()) {
            if (stream.revision != configRevision.load()) {
                AnalysisConfig value; unsigned revision;
                {
                    std::lock_guard<std::mutex> lock(mutex); value = settings; revision = configRevision.load();
                }
                stream.analyser.setConfig(value); stream.revision = revision;
            }
            const auto length = std::min(frames - offset, std::size_t(SpectrumAnalyzer::HopSize));
            stream.analyser.push(values + offset * channels, length); offset += length;
        }
        return offset;
    }

    Impl() : worker([this] { run(); }) {}
    ~Impl()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            running = false; changed.notify_all();
        }
        if (worker.joinable()) worker.join();
    }

    void run()
    {
        try {
            Apartment apartment;
            std::shared_ptr<AudioData> cached;
            std::wstring cachedPath;
            while (running) {
                unsigned version, settingsVersion;
                SourceConfig request;
                AnalysisConfig config;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    version = generation.load(); request = source; config = settings;
                    settingsVersion = configRevision.load();
                }
                SessionSnapshot status;
                status.source = request.source; status.generation = version;
                status.name = request.source == AudioSource::File ? utf8(request.path.c_str()) : "";
                const auto cancelled = [&] { return !running || generation.load() != version; };
                const auto publish = [&] {
                    std::lock_guard<std::mutex> lock(mutex);
                    current = status; changed.notify_all();
                };
                if (request.source != AudioSource::Stopped) publish();
                try {
                    if (request.source == AudioSource::Stopped) {
                        cached.reset(); cachedPath.clear();
                        publish();
                        std::unique_lock<std::mutex> lock(mutex);
                        changed.wait(lock, cancelled);
                    } else if (request.source == AudioSource::Output) {
                        cached.reset(); cachedPath.clear();
                        Loopback input(request.outputDeviceId);
                        const int rate = int(input.format.value->nSamplesPerSec);
                        const int channels = input.format.value->nChannels;
                        Stream stream(rate, channels, config, settingsVersion);
                        const std::vector<float> silence(std::size_t(rate / 100) * channels, 0);
                        status.name = input.name; status.outputDeviceId = input.id; status.ready = true;
                        auto lastPacket = Clock::now(), lastDeviceCheck = lastPacket, silenceClock = lastPacket;
                        while (!cancelled()) {
                            if (Clock::now() - lastDeviceCheck >= std::chrono::milliseconds(500)) {
                                if (input.targetChanged(request.outputDeviceId.empty())) break;
                                lastDeviceCheck = Clock::now();
                            }
                            const bool received = input.read([&](const float* values, std::size_t frames, int, bool discontinuity) {
                                if (discontinuity) stream.analyser.reset();
                                feed(stream, values, frames, channels, cancelled); lastPacket = Clock::now(); silenceClock = lastPacket;
                            }, cancelled);
                            const auto now = Clock::now();
                            if (!received && now - lastPacket > std::chrono::milliseconds(60)) {
                                const auto missing = std::size_t(std::chrono::duration<double>(now - silenceClock).count() * rate);
                                std::size_t remaining = missing;
                                while (remaining && !cancelled()) {
                                    const auto length = std::min(remaining, silence.size() / channels);
                                    remaining -= feed(stream, silence.data(), length, channels, cancelled);
                                }
                                silenceClock += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(missing - remaining) / rate));
                            }
                            stream.analyser.snapshot(status.spectrum); status.rhythm = stream.analyser.rhythmSnapshot();
                            status.position = status.rhythm.audioTime;
                            publish();
                        }
                    } else {
                        if (!cached || cachedPath != request.path) {
                            cached.reset();
                            auto loaded = loadAudio(request, cancelled);
                            if (cancelled()) continue;
                            cached = std::move(loaded); cachedPath = request.path;
                        }
                        if (cancelled()) continue;
                        const auto& audio = *cached;
                        status.duration = double(audio.frames()) / audio.rate;
                        const auto begin = std::min(std::size_t(request.begin * audio.rate), audio.frames() - 1);
                        const auto end = request.end <= 0 ? audio.frames() : std::min(audio.frames(), std::size_t(request.end * audio.rate));
                        if (end <= begin + std::size_t(std::max(audio.rate / 10, SpectrumAnalyzer::FftSize)))
                            throw std::runtime_error("Clip must be longer than the analysis window");
                        bool repeat = true;
                        while (!cancelled() && repeat) {
                            Stream stream(audio.rate, audio.channels, config, settingsVersion);
                            std::unique_ptr<Player> player;
                            if (request.audible) player = std::make_unique<Player>(audio, begin, end);
                            status.ready = true; status.ended = false;
                            std::size_t analysed = 0;
                            double virtualTime = 0;
                            auto last = Clock::now();
                            bool wasPaused = false;
                            while (!cancelled()) {
                                const bool isPaused = paused.load();
                                if (player && isPaused != wasPaused) player->pause(isPaused);
                                wasPaused = isPaused;
                                const auto now = Clock::now();
                                if (!isPaused) virtualTime += std::chrono::duration<double>(now - last).count();
                                last = now;
                                const auto played = isPaused ? analysed : std::min(end - begin,
                                    player ? (player->done() ? end - begin : player->position()) : std::size_t(virtualTime * audio.rate));
                                if (played > analysed) {
                                    analysed += feed(stream, audio.samples.data() + (begin + analysed) * audio.channels, played - analysed, audio.channels, cancelled);
                                }
                                stream.analyser.snapshot(status.spectrum); status.rhythm = stream.analyser.rhythmSnapshot();
                                status.position = double(begin + analysed) / audio.rate;
                                status.paused = isPaused; publish();
                                if (analysed >= end - begin) break;
                                std::unique_lock<std::mutex> lock(mutex);
                                changed.wait_for(lock, std::chrono::milliseconds(4), cancelled);
                            }
                            repeat = request.loop;
                        }
                        if (!cancelled()) {
                            status.ended = true; status.paused = true; publish();
                            std::unique_lock<std::mutex> lock(mutex);
                            changed.wait(lock, cancelled);
                        }
                    }
                } catch (const std::exception& error) {
                    status.error = error.what(); status.ready = false; publish();
                    std::unique_lock<std::mutex> lock(mutex);
                    if (request.source == AudioSource::Output) changed.wait_for(lock, std::chrono::milliseconds(500), cancelled);
                    else changed.wait(lock, cancelled);
                }
            }
        } catch (const std::exception& error) {
            std::lock_guard<std::mutex> lock(mutex);
            current.error = error.what(); running = false; changed.notify_all();
        }
    }
};

AudioSession::AudioSession() : impl(std::make_unique<Impl>()) {}
AudioSession::~AudioSession() = default;
void AudioSession::setSource(const SourceConfig& source)
{
    if ((source.source != AudioSource::Stopped && source.source != AudioSource::Output && source.source != AudioSource::File) ||
        !std::isfinite(source.begin) || !std::isfinite(source.end) || source.begin < 0 || source.end < 0 ||
        source.begin > 600 || source.end > 600 || (source.end > 0 && source.end <= source.begin) ||
        (source.source == AudioSource::File && source.path.empty()))
        throw std::invalid_argument("Invalid audio source or clip range");
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->source = source; impl->paused = false; ++impl->generation; impl->changed.notify_all();
}
void AudioSession::setAnalysisConfig(const AnalysisConfig& config)
{
    validateAnalysisConfig(config);
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->settings = config; ++impl->configRevision; impl->changed.notify_all();
}
void AudioSession::setPaused(bool value) { impl->paused = value; impl->changed.notify_all(); }
void AudioSession::restart()
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->paused = false; ++impl->generation; impl->changed.notify_all();
}
void AudioSession::stop()
{
    std::unique_lock<std::mutex> lock(impl->mutex);
    impl->source = {}; impl->paused = false;
    const auto version = ++impl->generation; impl->changed.notify_all();
    impl->changed.wait(lock, [&] { return !impl->running || impl->current.generation >= version; });
}
SessionSnapshot AudioSession::snapshot() const
{
    std::lock_guard<std::mutex> lock(impl->mutex); return impl->current;
}
void AudioSession::snapshot(SessionSnapshot& destination) const
{
    std::lock_guard<std::mutex> lock(impl->mutex); destination = impl->current;
}

}
