#pragma once
#include <spectrum/Stems.h>
#include <array>
#include <atomic>
#include <mutex>
#include <stdexcept>

namespace spectrum::stems::detail {
class StemAudioExchange {
public:
    static constexpr std::size_t Capacity = 16, Readers = AudioAnalyzer::ReaderCapacity;
    std::size_t attach()
    {
        std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < Readers; ++i)
            if (!readers_[i].active) {
                readers_[i] = {sequence_, 0, true};
                return i;
            }
        throw std::length_error("Stem audio reader capacity exceeded");
    }
    void detach(std::size_t reader)
    {
        std::lock_guard lock(mutex_);
        readers_[reader].active = false;
    }
    void clear()
    {
        std::lock_guard lock(mutex_);
        for (auto &reader : readers_)
            reader.next = sequence_;
    }
    template <class Fill> void publish(Fill &&fill)
    {
        std::lock_guard lock(mutex_);
        fill(blocks_[sequence_ % Capacity]);
        ++sequence_;
        const auto first = sequence_ > Capacity ? sequence_ - Capacity : 0;
        for (auto &reader : readers_)
            if (reader.active && reader.next < first) {
                reader.dropped += (first - reader.next) * StemAudioBlock::Frames;
                reader.next = first;
            }
    }
    bool read(std::size_t reader, StemAudioBlock &block)
    {
        std::lock_guard lock(mutex_);
        auto &cursor = readers_[reader];
        if (cursor.next == sequence_)
            return false;
        block = blocks_[cursor.next++ % Capacity];
        block.droppedFrames = cursor.dropped;
        cursor.dropped = 0;
        return true;
    }
    void close() noexcept
    {
        closed_.store(true, std::memory_order_release);
    }
    bool closed() const noexcept
    {
        return closed_.load(std::memory_order_acquire);
    }

private:
    struct Cursor {
        std::uint64_t next = 0, dropped = 0;
        bool active = false;
    };
    std::mutex mutex_;
    std::array<StemAudioBlock, Capacity> blocks_;
    std::array<Cursor, Readers> readers_{};
    std::uint64_t sequence_ = 0;
    std::atomic<bool> closed_{false};
};
} // namespace spectrum::stems::detail
