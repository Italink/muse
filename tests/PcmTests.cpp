#include <spectrum/Session.h>
#include <muse/private/PcmExchangePrivate.h>
#include <atomic>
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
void boundedQueueAndLifetime()
{
    auto exchange = std::make_shared<spectrum::detail::PcmExchange>();
    auto reader = exchange->reader();
    bool rejected = false;
    try {
        auto other = exchange->reader();
    } catch (const std::length_error &) {
        rejected = true;
    }
    require(rejected, "Multiple PCM consumers were not rejected");
    std::array<float, 512> values;
    values.fill(.25f);
    spectrum::AudioClock clock{7, 0, 48000, 0};
    for (std::size_t i = 0; i < exchange->Capacity + 3; ++i) {
        clock.positionSamples = i * 256;
        clock.timeSeconds = double(clock.positionSamples) / 48000;
        exchange->push(clock, {48000, 2}, values.data(), 256);
    }
    spectrum::PcmBlock result;
    for (std::size_t i = 0; i < exchange->Capacity; ++i) {
        require(reader.read(result), "Bounded PCM queue lost retained data");
        require(result.clock.positionSamples == i * 256 && result.frames == 256 &&
                    result.samples[511] == .25f,
                "PCM data or clock was corrupted");
        require(result.droppedFrames == 768, "PCM overflow was not observable");
    }
    require(!reader.read(result), "PCM queue retained more than capacity");
    clock.positionSamples = (exchange->Capacity + 3) * 256;
    exchange->push(clock, {48000, 2}, values.data(), 256);
    require(reader.read(result) && result.clock.positionSamples == clock.positionSamples,
            "PCM queue did not recover with an explicit gap");
    exchange->close();
    exchange.reset();
    require(reader.closed(), "PCM reader cannot survive producer destruction");
}
void concurrentQueue()
{
    auto exchange = std::make_shared<spectrum::detail::PcmExchange>();
    auto reader = exchange->reader();
    std::thread producer([&] {
        std::array<float, 512> values;
        for (int i = 0; i < 50000; ++i) {
            values.fill(float(i));
            exchange->push({9, std::uint64_t(i) * 256, 48000, double(i) * 256 / 48000},
                           {48000, 2},
                           values.data(),
                           256);
        }
        exchange->close();
    });
    spectrum::PcmBlock block;
    std::uint64_t last = 0;
    bool first = true, valid = true;
    while (!reader.closed()) {
        while (reader.read(block)) {
            valid = valid && (first || block.clock.positionSamples > last);
            for (std::size_t i = 0; i < 512; ++i)
                valid = valid && block.samples[i] == float(block.clock.positionSamples / 256);
            first = false;
            last = block.clock.positionSamples;
        }
        std::this_thread::yield();
    }
    producer.join();
    require(valid && !first, "Concurrent PCM copy was torn or reordered");
}
void eventWake()
{
    using namespace std::chrono_literals;
    auto exchange = std::make_shared<spectrum::detail::PcmExchange>();
    auto reader = exchange->reader();
    require(!reader.waitForData(0ms), "Empty PCM wait reported data");
    const auto checkWake = [&](const auto &action) {
        std::atomic<bool> started{false}, woke{false};
        std::thread waiter([&] {
            started = true;
            reader.waitForData(500ms);
            woke = true;
        });
        while (!started)
            std::this_thread::yield();
        std::this_thread::sleep_for(10ms);
        action();
        const auto deadline = std::chrono::steady_clock::now() + 250ms;
        while (!woke && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        const bool timely = woke;
        waiter.join();
        require(timely, "PCM event did not interrupt the wait");
    };
    checkWake([&] { reader.interruptWait(); });
    checkWake([&] { exchange->setState(spectrum::InputState::Paused, 17); });
    require(reader.state() == spectrum::InputState::Paused && reader.streamId() == 17,
            "PCM state notification was stale");
    checkWake([&] {
        std::array<float, 512> values{};
        exchange->push({17, 0, 48000, 0}, {48000, 2}, values.data(), 256);
    });
    require(reader.waitForData(0ms), "PCM event lost queued data");
    spectrum::PcmBlock block;
    require(reader.read(block), "PCM wake lost its block");
    reader.waitForData(0ms);
    checkWake([&] { exchange->close(); });
    require(reader.closed(), "PCM close did not wake the reader");
}
void sessionPcm(const wchar_t *fixture)
{
    std::optional<spectrum::PcmReader> survivor;
    {
        spectrum::AudioSession session;
        auto reader = session.pcmReader();
        auto visual = session.reader();
        spectrum::PlaybackOptions options;
        options.audible = false;
        options.loop = true;
        require(bool(session.start(spectrum::Source::file(fixture, options))),
                "PCM test source failed");
        spectrum::PcmBlock block;
        std::uint64_t stream = 0, expected = 0, received = 0;
        bool nonzero = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (received < 16000) {
            while (reader.read(block)) {
                if (!stream)
                    stream = block.clock.streamId;
                require(block.clock.streamId == stream && block.clock.positionSamples == expected,
                        "Raw PCM positions disagree across arbitrary feed blocks");
                require(block.format.sampleRate == 44100 && block.format.channels == 1,
                        "PCM lost source format");
                for (std::size_t i = 0; i < block.frames * block.format.channels; ++i)
                    nonzero |= std::abs(block.samples[i]) > .01f;
                expected += block.frames;
                received += block.frames;
            }
            require(std::chrono::steady_clock::now() < deadline, "Session PCM timed out");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        require(nonzero && visual.read().clock.streamId == stream,
                "PCM is silent or belongs to a different analysis stream");
        session.restart();
        bool changed = false;
        while (!changed) {
            while (reader.read(block))
                if (block.clock.streamId != stream) {
                    changed = true;
                    require(block.clock.positionSamples < 1024,
                            "Restarted PCM did not reset sample clock");
                    break;
                }
            require(std::chrono::steady_clock::now() < deadline, "Restarted PCM timed out");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        session.stop();
        survivor.emplace(std::move(reader));
    }
    require(survivor->closed(), "Session destruction did not close PCM exchange");
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    try {
        require(argc == 2, "Expected fixture path");
        boundedQueueAndLifetime();
        concurrentQueue();
        eventWake();
        sessionPcm(argv[1]);
        std::cout << "PCM bounds, concurrent ordering, timestamps, reset and lifetime: OK\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
