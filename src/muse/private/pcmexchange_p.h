#pragma once
#include <spectrum/Pcm.h>
#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace spectrum::detail {
class PcmExchange : public std::enable_shared_from_this<PcmExchange> {
public:
    PcmExchange();
    ~PcmExchange();
    static constexpr std::size_t Capacity = 128;
    PcmReader reader()
    {
        return PcmReader(shared_from_this());
    }
    void attach()
    {
        bool expected = false;
        if (!active.compare_exchange_strong(expected, true))
            throw std::length_error("Only one PCM reader per session is supported");
        readPosition.store(writePosition.load(std::memory_order_acquire),
                           std::memory_order_release);
    }
    void detach() noexcept
    {
        active.store(false, std::memory_order_release);
    }
    void close() noexcept
    {
        setState(InputState::Closed, currentStream.load());
        finished.store(true, std::memory_order_release);
    }
    void setState(InputState state, std::uint64_t stream) noexcept
    {
        const auto previousStream = currentStream.exchange(stream, std::memory_order_acq_rel);
        const auto previousState = inputState.exchange(state, std::memory_order_acq_rel);
        if (previousStream != stream || previousState != state)
            notify();
    }
    bool waitForData(std::chrono::milliseconds timeout) const;
    void notify() const noexcept;
    InputState state() const noexcept
    {
        return inputState.load(std::memory_order_acquire);
    }
    std::uint64_t streamId() const noexcept
    {
        return currentStream.load(std::memory_order_acquire);
    }
    bool closed() const noexcept
    {
        return finished.load(std::memory_order_acquire);
    }
    void push(const AudioClock &clock,
              AudioFormat format,
              const float *values,
              std::size_t frames) noexcept
    {
        setState(InputState::Running, clock.streamId);
        if (!active.load(std::memory_order_acquire))
            return;
        const auto position = writePosition.load(std::memory_order_relaxed);
        if (position - readPosition.load(std::memory_order_acquire) >= Capacity) {
            dropped.fetch_add(frames, std::memory_order_relaxed);
            return;
        }
        auto &block = blocks[position % Capacity];
        block.clock = clock;
        block.format = format;
        block.frames = frames;
        std::copy_n(values, frames * format.channels, block.samples.begin());
        writePosition.store(position + 1, std::memory_order_release);
        notify();
    }
    bool read(PcmBlock &destination) noexcept
    {
        const auto position = readPosition.load(std::memory_order_relaxed);
        if (position == writePosition.load(std::memory_order_acquire))
            return false;
        const auto &block = blocks[position % Capacity];
        destination.clock = block.clock;
        destination.format = block.format;
        destination.frames = block.frames;
        destination.droppedFrames = dropped.load(std::memory_order_relaxed);
        std::copy_n(block.samples.begin(),
                    block.frames * block.format.channels,
                    destination.samples.begin());
        readPosition.store(position + 1, std::memory_order_release);
        return true;
    }

private:
    struct Signal;
    std::unique_ptr<Signal> signal;
    alignas(64) std::atomic<std::uint64_t> writePosition{0};
    alignas(64) std::atomic<std::uint64_t> readPosition{0};
    std::atomic<std::uint64_t> dropped{0};
    std::atomic<bool> active{false}, finished{false};
    std::atomic<InputState> inputState{InputState::WaitingForInput};
    std::atomic<std::uint64_t> currentStream{0};
    std::array<PcmBlock, Capacity> blocks;
};
} // namespace spectrum::detail
