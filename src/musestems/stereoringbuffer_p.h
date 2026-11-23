#pragma once
#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace spectrum::stems::detail {
class StereoRingBuffer {
public:
    void clear() noexcept
    {
        first_ = size_ = 0;
    }
    std::size_t size() const noexcept
    {
        return size_;
    }
    std::size_t capacity() const noexcept
    {
        return capacity_;
    }
    const float *data() const noexcept
    {
        return storage_.empty() ? nullptr : storage_.data() + first_ * 2;
    }
    void reserve(std::size_t frames)
    {
        if (frames <= capacity_)
            return;
        auto capacity = std::max<std::size_t>(64, capacity_);
        while (capacity < frames)
            capacity *= 2;
        std::vector<float> next(capacity * 4 + 2);
        if (size_) {
            std::copy_n(data(), size_ * 2, next.data());
            std::copy_n(data(), size_ * 2, next.data() + capacity * 2);
        }
        storage_ = std::move(next);
        capacity_ = capacity;
        first_ = 0;
    }
    void append(const float *stereo, std::size_t frames)
    {
        if (!frames)
            return;
        reserve(size_ + frames);
        const auto end = (first_ + size_) & (capacity_ - 1);
        const auto firstPart = std::min(frames, capacity_ - end);
        std::copy_n(stereo, firstPart * 2, storage_.data() + end * 2);
        std::copy_n(stereo, firstPart * 2, storage_.data() + (end + capacity_) * 2);
        if (frames > firstPart) {
            std::copy_n(stereo + firstPart * 2, (frames - firstPart) * 2, storage_.data());
            std::copy_n(
                stereo + firstPart * 2, (frames - firstPart) * 2, storage_.data() + capacity_ * 2);
        }
        size_ += frames;
    }
    void appendZeros(std::size_t frames)
    {
        if (!frames)
            return;
        reserve(size_ + frames);
        const auto end = (first_ + size_) & (capacity_ - 1);
        const auto firstPart = std::min(frames, capacity_ - end);
        std::fill_n(storage_.data() + end * 2, firstPart * 2, 0.f);
        std::fill_n(storage_.data() + (end + capacity_) * 2, firstPart * 2, 0.f);
        if (frames > firstPart) {
            std::fill_n(storage_.data(), (frames - firstPart) * 2, 0.f);
            std::fill_n(storage_.data() + capacity_ * 2, (frames - firstPart) * 2, 0.f);
        }
        size_ += frames;
    }
    void discard(std::size_t frames)
    {
        if (frames > size_)
            throw std::out_of_range("Stereo ring underflow");
        first_ = (first_ + frames) & (capacity_ - 1);
        size_ -= frames;
    }

private:
    std::vector<float> storage_;
    std::size_t capacity_ = 0, first_ = 0, size_ = 0;
};
} // namespace spectrum::stems::detail
