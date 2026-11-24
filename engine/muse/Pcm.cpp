#include <spectrum/Pcm.h>
#include "private/PcmExchangePrivate.h"
#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <windows.h>
#include <limits>

namespace spectrum {
struct PcmReader::Impl {
    std::shared_ptr<detail::PcmExchange> exchange;
    explicit Impl(std::shared_ptr<detail::PcmExchange> value)
        : exchange(std::move(value))
    {
        exchange->attach();
    }
    ~Impl()
    {
        exchange->detach();
    }
};
PcmReader::PcmReader(std::shared_ptr<detail::PcmExchange> value)
    : impl(std::make_unique<Impl>(std::move(value)))
{
}
PcmReader::~PcmReader() = default;
PcmReader::PcmReader(PcmReader &&) noexcept = default;
PcmReader &PcmReader::operator=(PcmReader &&) noexcept = default;
bool PcmReader::read(PcmBlock &destination)
{
    return impl && impl->exchange->read(destination);
}
bool PcmReader::closed() const noexcept
{
    return !impl || impl->exchange->closed();
}
InputState PcmReader::state() const noexcept
{
    return impl ? impl->exchange->state() : InputState::Closed;
}
std::uint64_t PcmReader::streamId() const noexcept
{
    return impl ? impl->exchange->streamId() : 0;
}
bool PcmReader::waitForData(std::chrono::milliseconds timeout) const
{
    return impl && impl->exchange->waitForData(timeout);
}
void PcmReader::interruptWait() const noexcept
{
    if (impl)
        impl->exchange->notify();
}
namespace detail {
struct PcmExchange::Signal {
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Signal()
    {
        if (!event)
            throw std::runtime_error("Cannot create PCM wake event");
    }
    ~Signal()
    {
        CloseHandle(event);
    }
};
PcmExchange::PcmExchange()
    : signal(std::make_unique<Signal>())
{
}
PcmExchange::~PcmExchange() = default;
void PcmExchange::notify() const noexcept
{
    SetEvent(signal->event);
}
bool PcmExchange::waitForData(std::chrono::milliseconds timeout) const
{
    if (timeout.count() < 0)
        throw std::invalid_argument("PCM wait timeout must be nonnegative");
    if (readPosition.load(std::memory_order_acquire) !=
        writePosition.load(std::memory_order_acquire))
        return true;
    if (closed())
        return false;
    const auto milliseconds = static_cast<DWORD>(
        std::min<std::int64_t>(timeout.count(), std::numeric_limits<DWORD>::max() - 1));
    if (WaitForSingleObject(signal->event, milliseconds) == WAIT_FAILED)
        throw std::runtime_error("PCM wait failed");
    return readPosition.load(std::memory_order_acquire) !=
           writePosition.load(std::memory_order_acquire);
}
} // namespace detail
} // namespace spectrum
