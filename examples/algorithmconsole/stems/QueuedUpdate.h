#pragma once
#include <QObject>
#include <QMetaObject>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace spectrum::demo {
// Close and join the single producer before destroying the context.
class QueuedUpdate {
    struct State {
        QObject *context;
        std::function<void(std::uint64_t)> consume;
        std::atomic<bool> active{true}, pending{false};
        std::atomic<std::uint64_t> sequence{0}, posted{0}, delivered{0}, coalesced{0},
            maximumPending{0};
        State(QObject *target, std::function<void(std::uint64_t)> callback)
            : context(target),
              consume(std::move(callback))
        {
        }
    };
    std::shared_ptr<State> state_;

public:
    QueuedUpdate(QObject *context, std::function<void(std::uint64_t)> consume)
        : state_(std::make_shared<State>(context, std::move(consume)))
    {
    }
    ~QueuedUpdate()
    {
        close();
    }
    QueuedUpdate(const QueuedUpdate &) = delete;
    QueuedUpdate &operator=(const QueuedUpdate &) = delete;
    void close()
    {
        state_->active.store(false, std::memory_order_release);
    }
    bool active() const
    {
        return state_->active.load(std::memory_order_acquire);
    }
    std::uint64_t sequence() const
    {
        return state_->sequence.load(std::memory_order_acquire);
    }
    std::uint64_t posted() const
    {
        return state_->posted.load();
    }
    std::uint64_t delivered() const
    {
        return state_->delivered.load();
    }
    std::uint64_t coalesced() const
    {
        return state_->coalesced.load();
    }
    std::uint64_t maximumPending() const
    {
        return state_->maximumPending.load();
    }
    void post(std::uint64_t sequence)
    {
        const auto state = state_;
        if (!state->active.load(std::memory_order_acquire))
            return;
        state->sequence.store(sequence, std::memory_order_release);
        if (state->pending.exchange(true, std::memory_order_acq_rel)) {
            ++state->coalesced;
            return;
        }
        const auto posted = ++state->posted,
                   delivered = state->delivered.load(std::memory_order_acquire);
        state->maximumPending.store(
            std::max(state->maximumPending.load(), posted >= delivered ? posted - delivered : 0));
        if (!QMetaObject::invokeMethod(
                state->context,
                [state] {
                    ++state->delivered;
                    state->pending.store(false, std::memory_order_release);
                    if (state->active.load(std::memory_order_acquire))
                        state->consume(state->sequence.load(std::memory_order_acquire));
                },
                Qt::QueuedConnection)) {
            ++state->delivered;
            state->pending.store(false, std::memory_order_release);
        }
    }
};
} // namespace spectrum::demo
