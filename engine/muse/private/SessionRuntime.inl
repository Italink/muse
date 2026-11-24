// Included inside namespace spectrum after the Windows audio adapters.
namespace {
InputKind inputKind(AudioSource source) noexcept
{
    return source == AudioSource::File         ? InputKind::File
           : source == AudioSource::Output     ? InputKind::SystemOutput
           : source == AudioSource::Microphone ? InputKind::Microphone
           : source == AudioSource::Mixed      ? InputKind::Mixed
                                               : InputKind::None;
}
AudioSource legacySource(InputKind kind) noexcept
{
    return kind == InputKind::File           ? AudioSource::File
           : kind == InputKind::SystemOutput ? AudioSource::Output
           : kind == InputKind::Microphone   ? AudioSource::Microphone
           : kind == InputKind::Mixed        ? AudioSource::Mixed
                                             : AudioSource::Stopped;
}
void copyLegacyFrame(const AnalysisFrame &frame, unsigned generation, SessionSnapshot &result)
{
    result.source = legacySource(frame.input.kind);
    result.generation = generation;
    result.name = frame.input.name;
    result.outputDeviceId = frame.input.outputDeviceId;
    result.inputDeviceId = frame.input.inputDeviceId;
    result.error = frame.input.error ? frame.input.error->message : std::string();
    result.ready = frame.input.formatReady && (frame.input.state == InputState::Running ||
                                               frame.input.state == InputState::Paused);
    result.position = frame.playback ? frame.playback->positionSeconds : frame.clock.timeSeconds;
    result.duration = frame.playback ? frame.playback->durationSeconds : 0;
    result.paused = frame.playback && frame.playback->paused;
    result.ended = frame.playback && frame.playback->ended;
    if (result.source == AudioSource::Stopped) {
        result.spectrum = {};
        result.rhythm = {};
        result.ready = false;
        result.position = 0;
        result.duration = 0;
        result.paused = false;
        result.ended = false;
        return;
    }
    auto &spectrum = result.spectrum;
    spectrum.heights = frame.spectrum.heights;
    spectrum.frequencies = frame.spectrum.frequenciesHz;
    spectrum.samples = frame.level.ready ? frame.clock.positionSamples : 0;
    spectrum.audioTime = frame.level.ready ? frame.clock.timeSeconds : 0;
    spectrum.sampleRate = frame.input.formatReady ? frame.input.format.sampleRate : 0;
    spectrum.channels = frame.input.formatReady ? frame.input.format.channels : 0;
    spectrum.rmsDb = frame.level.rmsDbfs;
    spectrum.autoGainDb = frame.spectrum.autoGainDb;
    spectrum.shortestWindowMs = frame.spectrum.shortestWindowMs;
    spectrum.longestWindowMs = frame.spectrum.longestWindowMs;
    spectrum.processingMilliseconds = frame.spectrum.processingMilliseconds;
    auto &rhythm = result.rhythm;
    rhythm.samples = spectrum.samples;
    rhythm.audioTime = spectrum.audioTime;
    rhythm.sampleRate = spectrum.sampleRate;
    rhythm.featureTime = frame.rhythm.featureTime;
    rhythm.rmsDb = frame.level.rmsDbfs;
    rhythm.bandPower = {frame.rhythm.energy.bassPower,
                        frame.rhythm.energy.midPower,
                        frame.rhythm.energy.treblePower};
    rhythm.onsetStrength = frame.rhythm.onset.strength;
    rhythm.accentStrength = frame.rhythm.accent.strength;
    rhythm.onsetCount = frame.rhythm.onset.count;
    rhythm.accentCount = frame.rhythm.accent.count;
    rhythm.beatCount = frame.rhythm.beat.count;
    rhythm.lastOnsetTime =
        frame.rhythm.onset.latest ? frame.rhythm.onset.latest->clock.timeSeconds : -1;
    rhythm.lastAccentTime =
        frame.rhythm.accent.latest ? frame.rhythm.accent.latest->clock.timeSeconds : -1;
    rhythm.lastBeatTime =
        frame.rhythm.beat.latest ? frame.rhythm.beat.latest->clock.timeSeconds : -1;
    rhythm.tempoBpm = frame.rhythm.beat.estimate ? frame.rhythm.beat.estimate->bpm : 0;
    rhythm.beatPhase = frame.rhythm.beat.estimate ? frame.rhythm.beat.estimate->phase : 0;
    rhythm.confidence = frame.rhythm.beat.confidence;
}
} // namespace

struct AudioSession::Impl {
    mutable std::mutex mutex, legacyMutex;
    std::condition_variable changed;
    SourceConfig source;
    AnalysisConfig settings;
    ConfigRevision settingsRevision = 0;
    std::shared_ptr<AudioAnalyzer> current;
    std::shared_ptr<detail::PcmExchange> pcmStorage;
    std::atomic<detail::PcmExchange *> pcm{nullptr};
    std::optional<ConfigurationFailure> failure;
    std::shared_ptr<detail::FrameExchange> exchange = std::make_shared<detail::FrameExchange>(true);
    mutable AnalysisReader legacy = exchange->compatibilityReader();
    detail::AnalysisSnapshot last;
    detail::InputDescriptor descriptor;
    InputState presentedState = InputState::Stopped;
    bool presentedEnded = false;
    std::atomic<bool> running{true}, paused{false};
    std::atomic<InputState> publishedInput{InputState::Stopped};
    std::atomic<unsigned> generation{0}, acknowledged{0};
    std::thread worker;

    Impl()
    {
        last.input.state = InputState::Stopped;
        last.input.kind = InputKind::None;
        exchange->publish(last);
        worker = std::thread([this] { run(); });
    }
    ~Impl()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            running = false;
            changed.notify_all();
        }
        worker.join();
        current.reset();
        exchange->close();
        if (pcmStorage)
            pcmStorage->close();
    }
    Result<ConfigRevision> configureLocked(const AnalysisConfig &candidate)
    {
        try {
            validateAnalysisConfig(candidate);
        } catch (const std::invalid_argument &error) {
            return Error{ErrorCode::InvalidConfiguration, error.what()};
        }
        const bool failed = current ? bool(current->configuration().error) : bool(failure);
        if (detail::sameAnalysisConfig(candidate, settings) && !failed)
            return settingsRevision;
        const auto revision = settingsRevision + 1;
        if (current) {
            const auto forwarded = detail::SessionAccess::replace(*current, candidate, revision);
            if (!forwarded)
                return forwarded.error();
        }
        settings = candidate;
        settingsRevision = revision;
        failure.reset();
        return revision;
    }
    Result<ConfigRevision> configure(const ConfigPatch &patch)
    {
        std::lock_guard<std::mutex> lock(mutex);
        return configureLocked(detail::mergeSpectrumPatch(settings, patch.spectrum));
    }
    ConfigurationStatus configuration() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (current) {
            auto result = current->configuration();
            if (publishedInput.load(std::memory_order_acquire) != InputState::Running &&
                result.state == ConfigurationState::ReadyForTick)
                result.state = ConfigurationState::WaitingForInput;
            return result;
        }
        ConfigurationStatus result;
        result.target = settings;
        result.targetRevision = settingsRevision;
        result.applied = exchange->appliedConfiguration();
        result.error = failure;
        result.state = failure ? ConfigurationState::Failed : ConfigurationState::WaitingForInput;
        return result;
    }
    void clearCore()
    {
        std::shared_ptr<AudioAnalyzer> previous;
        {
            std::lock_guard<std::mutex> lock(mutex);
            previous = std::move(current);
        }
        if (previous) {
            const auto error = previous->configuration().error;
            if (error) {
                std::lock_guard<std::mutex> lock(mutex);
                if (error->revision == settingsRevision)
                    failure = error;
            }
        }
    }
    std::shared_ptr<AudioAnalyzer> makeCore(AudioFormat format,
                                            unsigned version,
                                            InputKind kind,
                                            std::optional<PlaybackFrame> playback = {},
                                            double begin = 0)
    {
        AnalysisConfig config;
        detail::AnalyzerContext context;
        {
            std::lock_guard<std::mutex> lock(mutex);
            config = settings;
            context.revision = settingsRevision;
        }
        context.exchange = exchange;
        context.eventWatermark = last.eventWatermark;
        context.streamId = last.clock.streamId;
        context.kind = kind;
        context.sourceGeneration = version;
        context.playback = playback;
        context.playbackStart = begin;
        auto result = detail::SessionAccess::create(format, config, context);
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto forwarded =
                detail::SessionAccess::replace(*result, settings, settingsRevision);
            if (!forwarded)
                throw std::runtime_error(forwarded.error().message);
            current = result;
            failure.reset();
        }
        return result;
    }
    void beginStream(const SessionSnapshot &status)
    {
        const auto watermark = last.eventWatermark;
        last = {};
        last.eventWatermark = watermark;
        last.clock.streamId = detail::SessionAccess::streamId();
        last.input.kind = inputKind(status.source);
        last.sourceGeneration = status.generation;
        {
            std::lock_guard<std::mutex> lock(mutex);
            last.config.revision = settingsRevision;
        }
    }
    void publish(const SessionSnapshot &status,
                 const std::shared_ptr<AudioAnalyzer> &core = {},
                 bool force = false)
    {
        const auto state = !status.error.empty()                   ? InputState::Failed
                           : status.source == AudioSource::Stopped ? InputState::Stopped
                           : !status.ready                         ? InputState::WaitingForInput
                           : (status.paused || status.ended)       ? InputState::Paused
                                                                   : InputState::Running;
        std::optional<PlaybackFrame> playback;
        if (status.source == AudioSource::File)
            playback = PlaybackFrame{status.position, status.duration, status.paused, status.ended};
        if (core) {
            detail::SessionAccess::present(*core, state, playback);
            last = detail::SessionAccess::snapshot(*core);
        }
        last.input.state = state;
        last.input.kind = inputKind(status.source);
        last.playback = playback;
        last.sourceGeneration = status.generation;
        const bool metadataChanged =
            descriptor.name != status.name || descriptor.outputDeviceId != status.outputDeviceId ||
            descriptor.inputDeviceId != status.inputDeviceId ||
            bool(descriptor.error) != !status.error.empty() ||
            (descriptor.error && descriptor.error->message != status.error);
        if (metadataChanged) {
            detail::InputDescriptor next;
            next.name = status.name;
            next.outputDeviceId = status.outputDeviceId;
            next.inputDeviceId = status.inputDeviceId;
            if (!status.error.empty())
                next.error = Error{ErrorCode::InputFailure, status.error};
            exchange->setDescriptor(next);
            descriptor = std::move(next);
        }
        if (force || metadataChanged || state != presentedState || status.ended != presentedEnded)
            exchange->publish(last);
        presentedState = state;
        presentedEnded = status.ended;
        publishedInput.store(state, std::memory_order_release);
        if (auto *output = pcm.load(std::memory_order_acquire))
            output->setState(state, last.clock.streamId);
        if (acknowledged.load(std::memory_order_relaxed) < status.generation) {
            acknowledged.store(status.generation, std::memory_order_release);
            changed.notify_all();
        }
    }
    template <class Cancelled>
    std::size_t feed(AudioAnalyzer &core,
                     const float *values,
                     std::size_t frames,
                     int channels,
                     const Cancelled &cancelled)
    {
        std::size_t offset = 0;
        while (offset < frames && !cancelled()) {
            const auto count = std::min(frames - offset, std::size_t(SpectrumAnalyzer::HopSize));
            if (auto *output = pcm.load(std::memory_order_acquire)) {
                const auto clock = detail::SessionAccess::clock(core);
                output->push(
                    clock, {clock.sampleRate, channels}, values + offset * channels, count);
            }
            core.push(values + offset * channels, count);
            offset += count;
        }
        return offset;
    }
    template <class Cancelled>
    void captureMixed(SessionSnapshot &status, const SourceConfig &request, const Cancelled &cancelled)
    {
        DeviceCapture output(eRender, request.outputDeviceId);
        status.outputDeviceId = output.id;
        if (cancelled())
            return;
        DeviceCapture input(eCapture, request.inputDeviceId);
        status.inputDeviceId = input.id;
        status.name = output.name + " + " + input.name;
        publish(status, {}, true);

        const auto outputLayout = output.layout(), inputLayout = input.layout();
        const int rate = std::max(outputLayout.format.sampleRate, inputLayout.format.sampleRate);
        constexpr int channels = detail::CaptureMixer::Channels;
        auto core = makeCore({rate, channels}, status.generation, InputKind::Mixed);
        if (cancelled())
            return;

        const auto bufferDuration = std::max(output.bufferDuration100ns(), input.bufferDuration100ns());
        const auto delay = std::clamp<std::int64_t>(bufferDuration + 150'000, 300'000, 2'500'000);
        CaptureClock clock;
        detail::CaptureMixer mixer(outputLayout, inputLayout, rate, clock.now100ns());
        output.start();
        input.start();
        status.ready = true;
        publish(status, core, true);

        const HANDLE events[] = {output.event.value, input.event.value};
        auto lastDeviceCheck = Clock::now();
        std::array<float, SpectrumAnalyzer::HopSize * channels> samples;
        while (!cancelled()) {
            if (Clock::now() - lastDeviceCheck >= std::chrono::milliseconds(500)) {
                if (output.targetChanged(request.outputDeviceId.empty()) ||
                    input.targetChanged(request.inputDeviceId.empty()))
                    return;
                lastDeviceCheck = Clock::now();
            }
            if (WaitForMultipleObjects(2, events, FALSE, 10) == WAIT_FAILED)
                throw std::runtime_error("Audio wait failed");
            if (cancelled())
                return;
            const auto deadline = clock.now100ns() - delay;
            if (mixer.skipBacklog(deadline))
                core->reset();
            const auto drain = [&](DeviceCapture &device, detail::CaptureEndpoint endpoint) {
                device.drain(
                    [&](const float *values, std::size_t frames, detail::CapturePacketTime time) {
                        mixer.push(endpoint, values, frames, time, clock.now100ns());
                    },
                    cancelled);
            };
            drain(output, detail::CaptureEndpoint::Output);
            drain(input, detail::CaptureEndpoint::Input);
            while (!cancelled() && mixer.read(samples.data(), SpectrumAnalyzer::HopSize, deadline))
                feed(*core, samples.data(), SpectrumAnalyzer::HopSize, channels, cancelled);
            publish(status, core);
        }
    }
    void run()
    {
        SessionSnapshot status;
        try {
            Apartment apartment;
            std::shared_ptr<AudioData> cached;
            std::wstring cachedPath;
            while (running) {
                SourceConfig request;
                unsigned version;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    request = source;
                    version = generation.load();
                }
                clearCore();
                status = {};
                status.source = request.source;
                status.generation = version;
                const bool mixed = request.source == AudioSource::Mixed;
                const bool output = request.source == AudioSource::Output;
                const bool microphone = request.source == AudioSource::Microphone;
                status.name = request.source == AudioSource::File ? utf8(request.path.c_str()) : "";
                if (output || mixed)
                    status.outputDeviceId = request.outputDeviceId;
                if (microphone || mixed)
                    status.inputDeviceId = request.inputDeviceId;
                const auto cancelled = [&] { return !running || generation.load() != version; };
                if (request.source != AudioSource::Stopped)
                    beginStream(status);
                publish(status, {}, true);
                try {
                    if (request.source == AudioSource::Stopped) {
                        cached.reset();
                        cachedPath.clear();
                        std::unique_lock<std::mutex> lock(mutex);
                        changed.wait(lock, cancelled);
                    } else if (mixed) {
                        cached.reset();
                        cachedPath.clear();
                        captureMixed(status, request, cancelled);
                    } else if (output || microphone) {
                        cached.reset();
                        cachedPath.clear();
                        const auto &selectedId =
                            microphone ? request.inputDeviceId : request.outputDeviceId;
                        DeviceCapture input(microphone ? eCapture : eRender, selectedId);
                        input.start();
                        const int rate = int(input.format.value->nSamplesPerSec),
                                  channels = input.format.value->nChannels;
                        status.name = input.name;
                        if (microphone)
                            status.inputDeviceId = input.id;
                        else
                            status.outputDeviceId = input.id;
                        publish(status, {}, true);
                        auto core = makeCore(
                            AudioFormat{rate, channels}, version, inputKind(request.source));
                        const std::vector<float> silence(
                            microphone ? 0 : std::size_t(rate / 100) * channels, 0);
                        status.ready = true;
                        publish(status, core, true);
                        auto lastPacket = Clock::now(), lastDeviceCheck = lastPacket,
                             silenceClock = lastPacket;
                        while (!cancelled()) {
                            if (Clock::now() - lastDeviceCheck >= std::chrono::milliseconds(500)) {
                                if (input.targetChanged(selectedId.empty()))
                                    break;
                                lastDeviceCheck = Clock::now();
                            }
                            if (WaitForSingleObject(input.event.value, 10) == WAIT_FAILED)
                                throw std::runtime_error("Audio wait failed");
                            const bool received = input.drain(
                                [&](const float *values,
                                    std::size_t frames,
                                    detail::CapturePacketTime time) {
                                    if (time.discontinuity)
                                        core->reset();
                                    feed(*core, values, frames, channels, cancelled);
                                    lastPacket = Clock::now();
                                    silenceClock = lastPacket;
                                },
                                cancelled);
                            const auto now = Clock::now();
                            if (!microphone && !received &&
                                now - lastPacket > std::chrono::milliseconds(60)) {
                                const auto missing = std::size_t(
                                    std::chrono::duration<double>(now - silenceClock).count() *
                                    rate);
                                std::size_t remaining = missing;
                                while (remaining && !cancelled()) {
                                    const auto count =
                                        std::min(remaining, silence.size() / channels);
                                    remaining -=
                                        feed(*core, silence.data(), count, channels, cancelled);
                                }
                                silenceClock += std::chrono::duration_cast<Clock::duration>(
                                    std::chrono::duration<double>(double(missing - remaining) /
                                                                  rate));
                            }
                            status.position =
                                detail::SessionAccess::snapshot(*core).clock.timeSeconds;
                            publish(status, core);
                        }
                    } else {
                        if (!cached || cachedPath != request.path) {
                            cached.reset();
                            auto loaded = loadAudio(request, cancelled);
                            if (cancelled())
                                continue;
                            cached = std::move(loaded);
                            cachedPath = request.path;
                        }
                        if (cancelled())
                            continue;
                        const auto &audio = *cached;
                        status.duration = double(audio.frames()) / audio.rate;
                        const auto begin =
                            std::min(std::size_t(request.begin * audio.rate), audio.frames() - 1);
                        const auto end =
                            request.end <= 0
                                ? audio.frames()
                                : std::min(audio.frames(), std::size_t(request.end * audio.rate));
                        if (end <= begin + std::size_t(std::max(audio.rate / 10,
                                                                SpectrumAnalyzer::FftSize)))
                            throw std::runtime_error(
                                "Clip must be longer than the analysis window");
                        bool repeat = true, first = true;
                        while (!cancelled() && repeat) {
                            if (!first) {
                                clearCore();
                                status.ready = false;
                                status.paused = false;
                                status.ended = false;
                                status.position = double(begin) / audio.rate;
                                beginStream(status);
                                publish(status, {}, true);
                            }
                            first = false;
                            status.position = double(begin) / audio.rate;
                            status.paused = false;
                            status.ended = false;
                            auto core = makeCore(
                                AudioFormat{audio.rate, audio.channels},
                                version,
                                InputKind::File,
                                PlaybackFrame{status.position, status.duration, false, false},
                                status.position);
                            std::unique_ptr<Player> player;
                            if (request.audible)
                                player = std::make_unique<Player>(audio, begin, end);
                            status.ready = true;
                            publish(status, core, true);
                            std::size_t analysed = 0;
                            double virtualTime = 0;
                            auto lastTime = Clock::now();
                            bool wasPaused = false;
                            while (!cancelled()) {
                                const bool isPaused = paused.load();
                                if (isPaused != wasPaused) {
                                    if (player)
                                        player->pause(isPaused);
                                    detail::SessionAccess::present(
                                        *core,
                                        isPaused ? InputState::Paused : InputState::Running,
                                        PlaybackFrame{
                                            status.position, status.duration, isPaused, false});
                                }
                                wasPaused = isPaused;
                                const auto now = Clock::now();
                                if (!isPaused)
                                    virtualTime +=
                                        std::chrono::duration<double>(now - lastTime).count();
                                lastTime = now;
                                const auto played =
                                    isPaused
                                        ? analysed
                                        : std::min(end - begin,
                                                   player ? (player->done() ? end - begin
                                                                            : player->position())
                                                          : std::size_t(virtualTime * audio.rate));
                                if (played > analysed)
                                    analysed += feed(*core,
                                                     audio.samples.data() +
                                                         (begin + analysed) * audio.channels,
                                                     played - analysed,
                                                     audio.channels,
                                                     cancelled);
                                status.position = double(begin + analysed) / audio.rate;
                                status.paused = isPaused;
                                publish(status, core);
                                if (analysed >= end - begin)
                                    break;
                                std::this_thread::sleep_for(std::chrono::milliseconds(4));
                            }
                            repeat = request.loop;
                        }
                        if (!cancelled()) {
                            status.ended = true;
                            status.paused = true;
                            std::shared_ptr<AudioAnalyzer> core;
                            {
                                std::lock_guard<std::mutex> lock(mutex);
                                core = current;
                            }
                            publish(status, core, true);
                            std::unique_lock<std::mutex> lock(mutex);
                            changed.wait(lock, cancelled);
                        }
                    }
                } catch (const std::exception &error) {
                    status.error = error.what();
                    status.ready = false;
                    publish(status, {}, true);
                    std::unique_lock<std::mutex> lock(mutex);
                    if (output || microphone || mixed)
                        changed.wait_for(lock, std::chrono::milliseconds(500), cancelled);
                    else
                        changed.wait(lock, cancelled);
                }
            }
        } catch (const std::exception &error) {
            status.error = error.what();
            status.ready = false;
            try {
                publish(status, {}, true);
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> lock(mutex);
                running = false;
                changed.notify_all();
            }
        }
    }
    void snapshot(SessionSnapshot &destination) const
    {
        std::lock_guard<std::mutex> lock(legacyMutex);
        const auto &frame = legacy.read();
        copyLegacyFrame(frame, detail::SessionAccess::sourceGeneration(legacy), destination);
    }
};

Source Source::systemOutput()
{
    return output({});
}
Source Source::output(std::wstring deviceId)
{
    SourceConfig value;
    value.source = AudioSource::Output;
    value.outputDeviceId = std::move(deviceId);
    return Source(std::move(value));
}
Source Source::microphone(std::wstring deviceId)
{
    SourceConfig value;
    value.source = AudioSource::Microphone;
    value.inputDeviceId = std::move(deviceId);
    return Source(std::move(value));
}
Source Source::mixed(std::wstring outputDeviceId, std::wstring inputDeviceId)
{
    SourceConfig value;
    value.source = AudioSource::Mixed;
    value.outputDeviceId = std::move(outputDeviceId);
    value.inputDeviceId = std::move(inputDeviceId);
    return Source(std::move(value));
}
Source Source::file(std::wstring path, PlaybackOptions playback)
{
    SourceConfig value;
    value.source = AudioSource::File;
    value.path = std::move(path);
    value.begin = playback.begin;
    value.end = playback.end;
    value.audible = playback.audible;
    value.loop = playback.loop;
    return Source(std::move(value));
}
AudioSession::AudioSession()
    : impl(std::make_unique<Impl>())
{
}
AudioSession::~AudioSession() = default;
void AudioSession::setSource(const SourceConfig &source)
{
    if ((source.source != AudioSource::Stopped && source.source != AudioSource::Output &&
         source.source != AudioSource::File && source.source != AudioSource::Microphone &&
         source.source != AudioSource::Mixed) ||
        !std::isfinite(source.begin) || !std::isfinite(source.end) || source.begin < 0 ||
        source.end < 0 || source.begin > 600 || source.end > 600 ||
        (source.end > 0 && source.end <= source.begin) ||
        (source.source == AudioSource::File && source.path.empty()))
        throw std::invalid_argument("Invalid audio source or clip range");
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (!impl->running)
        throw std::runtime_error("Audio worker has stopped");
    impl->source = source;
    impl->paused = false;
    ++impl->generation;
    impl->changed.notify_all();
}
Result<void> AudioSession::start(const Source &source)
{
    try {
        setSource(source.value);
        return {};
    } catch (const std::invalid_argument &error) {
        return Error{ErrorCode::InvalidSource, error.what()};
    } catch (const std::runtime_error &error) {
        return Error{ErrorCode::InputFailure, error.what()};
    }
}
AnalysisReader AudioSession::reader() const
{
    return impl->exchange->reader();
}
PcmReader AudioSession::pcmReader()
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (!impl->pcmStorage) {
        impl->pcmStorage = std::make_shared<detail::PcmExchange>();
        impl->pcmStorage->setState(impl->publishedInput.load(std::memory_order_acquire), 0);
        impl->pcm.store(impl->pcmStorage.get(), std::memory_order_release);
    }
    return impl->pcmStorage->reader();
}
Result<ConfigRevision> AudioSession::configure(const ConfigPatch &patch)
{
    return impl->configure(patch);
}
ConfigurationStatus AudioSession::configuration() const
{
    return impl->configuration();
}
void AudioSession::setAnalysisConfig(const AnalysisConfig &config)
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    const auto result = impl->configureLocked(config);
    if (!result)
        throw std::invalid_argument(result.error().message);
}
void AudioSession::setPaused(bool value)
{
    impl->paused = value;
    impl->changed.notify_all();
}
void AudioSession::restart()
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->paused = false;
    ++impl->generation;
    impl->changed.notify_all();
}
void AudioSession::stop()
{
    std::unique_lock<std::mutex> lock(impl->mutex);
    impl->source = {};
    impl->paused = false;
    const auto version = ++impl->generation;
    impl->changed.notify_all();
    impl->changed.wait(lock, [&] {
        return !impl->running || impl->acknowledged.load(std::memory_order_acquire) >= version;
    });
}
SessionSnapshot AudioSession::snapshot() const
{
    SessionSnapshot result;
    impl->snapshot(result);
    return result;
}
void AudioSession::snapshot(SessionSnapshot &destination) const
{
    impl->snapshot(destination);
}
