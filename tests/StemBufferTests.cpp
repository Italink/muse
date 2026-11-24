#include "../engine/musestems/StereoRingBufferPrivate.h"
#include "../engine/musestems/ReusableQueuePrivate.h"
#include "../engine/musestems/StemAudioExchangePrivate.h"
#include <muse/private/FrameExchangePrivate.h>
#include <atomic>
#include <deque>
#include <iostream>
#include <thread>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
void stereoRing()
{
    spectrum::stems::detail::StereoRingBuffer ring;
    std::deque<float> expected;
    std::array<float, 254> input;
    unsigned random = 91;
    std::size_t serial = 0;
    for (int round = 0; round < 5000; ++round) {
        random = random * 1664525u + 1013904223u;
        const auto count = std::size_t(random % 128);
        if (round % 101 == 0) {
            ring.clear();
            expected.clear();
        }
        if (round % 5 == 0) {
            ring.appendZeros(count);
            expected.insert(expected.end(), count * 2, 0.f);
        } else {
            for (std::size_t i = 0; i < count * 2; ++i)
                input[i] = float(serial++);
            ring.append(input.data(), count);
            expected.insert(expected.end(), input.begin(), input.begin() + count * 2);
        }
        require(ring.size() * 2 == expected.size(), "Stereo ring size changed");
        for (std::size_t i = 0; i < expected.size(); ++i)
            require(ring.data()[i] == expected[i], "Ring wrap or growth changed channel ordering");
        const auto discard = std::min<std::size_t>(ring.size(), random % 170);
        ring.discard(discard);
        expected.erase(expected.begin(), expected.begin() + discard * 2);
    }
    spectrum::stems::detail::ReusableQueue<int> queue;
    std::deque<int> oracle;
    for (int i = 0; i < 10000; ++i) {
        queue.emplace_back() = i;
        oracle.push_back(i);
        if (i % 3) {
            require(queue.front() == oracle.front(), "Reusable queue changed FIFO order");
            queue.pop_front();
            oracle.pop_front();
        }
    }
    while (!oracle.empty()) {
        require(queue.front() == oracle.front(), "Queue growth lost a wrapped item");
        queue.pop_front();
        oracle.pop_front();
    }
    require(queue.empty(), "Reusable queue retained consumed items");
    queue.release();
    queue.emplace_back() = 7;
    require(queue.front() == 7, "Released queue did not restart");
}
using Exchange = spectrum::stems::detail::StemAudioExchange;
void audioReaders()
{
    auto exchange = std::make_unique<Exchange>();
    const auto fast = exchange->attach(), slow = exchange->attach();
    spectrum::StemAudioBlock block;
    for (int i = 0; i < 50; ++i) {
        exchange->publish([&](auto &value) {
            value.generation = 3;
            value.clock.positionSamples = i * 1024;
            value.samples.fill(float(i));
        });
        require(exchange->read(fast, block) && block.droppedFrames == 0 &&
                    block.samples.back() == i,
                "Fast audio reader lost or tore a block");
    }
    require(exchange->read(slow, block) && block.droppedFrames == 34 * 1024 &&
                block.samples[0] == 34,
            "Slow audio reader lost its independent drop count");
    const auto late = exchange->attach();
    require(!exchange->read(late, block), "New audio reader replayed history");
    exchange->clear();
    require(!exchange->read(slow, block), "Clear replayed old audio");
    exchange->publish([](auto &value) {
        value.generation = 4;
        value.samples.fill(.25f);
    });
    require(exchange->read(slow, block) && block.droppedFrames == 0 && block.generation == 4 &&
                block.samples.back() == .25f,
            "Reset was counted as overflow or returned stale PCM");
    std::vector<std::size_t> others;
    for (std::size_t i = 3; i < Exchange::Readers; ++i)
        others.push_back(exchange->attach());
    bool rejected = false;
    try {
        exchange->attach();
    } catch (const std::length_error &) {
        rejected = true;
    }
    require(rejected, "Audio reader limit was not enforced");
    exchange->detach(late);
    const auto replacement = exchange->attach();
    require(!exchange->read(replacement, block), "Reused audio reader slot replayed history");
    exchange->close();
    require(exchange->closed(), "Audio exchange did not close");
}
void concurrentAudio()
{
    auto exchange = std::make_unique<Exchange>();
    const auto reader = exchange->attach();
    constexpr int Count = 3000;
    std::thread producer([&] {
        for (int i = 0; i < Count; ++i)
            exchange->publish([&](auto &value) {
                value.clock.positionSamples = i * 1024;
                value.samples.fill(float(i));
            });
        exchange->close();
    });
    spectrum::StemAudioBlock block;
    int received = 0;
    std::uint64_t dropped = 0;
    bool valid = true;
    while (true) {
        const bool finished = exchange->closed();
        if (exchange->read(reader, block)) {
            ++received;
            dropped += block.droppedFrames;
            const auto value = float(block.clock.positionSamples / 1024);
            for (const auto sample : block.samples)
                valid &= sample == value;
        } else if (finished)
            break;
        else
            std::this_thread::yield();
    }
    producer.join();
    require(valid && received + dropped / 1024 == Count,
            "Concurrent audio was torn or loss was not accounted for");
}
void compactFrames()
{
    using namespace spectrum;
    auto exchange = std::make_shared<detail::FrameExchange>(false, true);
    std::vector<AnalysisReader> readers;
    for (int i = 0; i < 16; ++i)
        readers.push_back(exchange->reader(i == 15 ? Feature::Level : Feature::Spectrum));
    detail::AnalysisSnapshot frame;
    frame.spectrumReady = true;
    frame.level = {true, -9};
    frame.readyFeatures = Feature::Spectrum | Feature::Level;
    for (int round = 0; round < 80; ++round) {
        frame.bands = round % 3 == 0 ? 2048 : round % 3 == 1 ? 16 : 160;
        frame.clock.positionSamples = round;
        for (std::size_t i = 0; i < frame.bands; ++i) {
            frame.heights[i] = round + double(i) * .001;
            frame.frequencies[i] = 40 + double(i);
        }
        require(exchange->publish(frame), "Compact frame storage was exhausted");
        for (std::size_t i = 0; i < readers.size(); ++i)
            if (round % (i + 1) == 0 || round == 79) {
                const auto &result = readers[i].read();
                require(result.clock.positionSamples == round,
                        "Slow compact reader lost latest-state semantics");
                if (i == 15)
                    require(result.spectrum.heights.empty() && result.level.ready,
                            "Compact level reader exposed spectrum data");
                else
                    require(result.spectrum.heights.size() == frame.bands &&
                                result.spectrum.heights.back() == frame.heights[frame.bands - 1],
                            "Compact frame resize leaked stale spectrum bins");
            }
    }
}
} // namespace
int main()
{
    try {
        stereoRing();
        audioReaders();
        concurrentAudio();
        compactFrames();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Ring wrap, growth, multi-reader audio loss, concurrency and compact frames: OK\n";
}
