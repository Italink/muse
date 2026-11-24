#pragma once
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <utility>
#include <vector>

namespace spectrum::stems::detail {
template <class T> class ReusableQueue {
public:
    bool empty() const noexcept
    {
        return size_ == 0;
    }
    std::size_t size() const noexcept
    {
        return size_;
    }
    void clear() noexcept
    {
        first_ = size_ = 0;
    }
    void release()
    {
        clear();
        std::vector<T>().swap(storage_);
    }
    void reserve(std::size_t count)
    {
        if (count <= storage_.size())
            return;
        auto capacity = std::max<std::size_t>(8, storage_.size());
        while (capacity < count)
            capacity *= 2;
        std::vector<T> next(capacity);
        for (std::size_t i = 0; i < size_; ++i)
            next[i] = std::move(storage_[(first_ + i) & (storage_.size() - 1)]);
        storage_ = std::move(next);
        first_ = 0;
    }
    T &emplace_back()
    {
        reserve(size_ + 1);
        return storage_[(first_ + size_++) & (storage_.size() - 1)];
    }
    T &front() noexcept
    {
        assert(size_);
        return storage_[first_];
    }
    void pop_front() noexcept
    {
        assert(size_);
        first_ = (first_ + 1) & (storage_.size() - 1);
        --size_;
    }

private:
    std::vector<T> storage_;
    std::size_t first_ = 0, size_ = 0;
};
} // namespace spectrum::stems::detail
