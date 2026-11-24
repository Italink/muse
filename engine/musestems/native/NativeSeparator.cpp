#include "NativeSeparatorPrivate.h"
#include "NativeDemucsPrivate.h"
#include "NativeScnetPrivate.h"
#include "OrtRuntimePrivate.h"
#include <stdexcept>
#include <string>

namespace spectrum::stems {

class NativeSeparator::Impl {
public:
    std::unique_ptr<NativeDemucs> demucs;
    std::unique_ptr<NativeScnet> scnet;
};

NativeSeparator::NativeSeparator() = default;
NativeSeparator::~NativeSeparator() = default;

void NativeSeparator::load(const Options &options)
{
    auto ort = std::make_shared<detail::OrtRuntimeSession>(options);
    auto next = std::make_unique<Impl>();
    Ort::AllocatorWithDefaultOptions allocator;
    const auto firstInput = ort->session->GetInputNameAllocated(0, allocator);
    if (ort->metadata("model_family") == "scnet" || std::string(firstInput.get()) == "mix_spec") {
        next->scnet = std::make_unique<NativeScnet>();
        next->scnet->loadSession(std::move(ort), options.reuseInputTransforms);
    } else if (ort->session->GetInputCount() == 2 && std::string(firstInput.get()) == "waveform") {
        next->demucs = std::make_unique<NativeDemucs>();
        next->demucs->loadSession(std::move(ort));
    } else {
        throw std::runtime_error("Unsupported native separation model contract");
    }
    impl_ = std::move(next);
}

int NativeSeparator::sampleRate() const noexcept
{
    return 44100;
}
std::size_t NativeSeparator::contextFrames() const noexcept
{
    return !impl_         ? 0
           : impl_->scnet ? impl_->scnet->contextFrames()
                          : impl_->demucs->contextFrames();
}
const char *NativeSeparator::providerName() const noexcept
{
    return !impl_         ? "Unavailable"
           : impl_->scnet ? impl_->scnet->providerName()
                          : impl_->demucs->providerName();
}
const char *NativeSeparator::modelFamily() const noexcept
{
    return !impl_ ? "Unavailable" : impl_->scnet ? "SCNet" : "HT-Demucs";
}
NativeSeparator::Timings NativeSeparator::lastTimings() const noexcept
{
    return !impl_         ? Timings{}
           : impl_->scnet ? impl_->scnet->lastTimings()
                          : impl_->demucs->lastTimings();
}
void NativeSeparator::separate(const float *waveform,
                               std::size_t frames,
                               std::vector<float> &result)
{
    separateRange(waveform, frames, 0, frames, result);
}
void NativeSeparator::separateRange(const float *waveform,
                                    std::size_t frames,
                                    std::size_t first,
                                    std::size_t count,
                                    std::vector<float> &result,
                                    std::uint32_t sources)
{
    if (!impl_)
        throw std::runtime_error("NativeSeparator has not loaded a model");
    if (sources & ~15u)
        throw std::invalid_argument("Invalid native source selection");
    if (impl_->scnet)
        impl_->scnet->separateRange(waveform, frames, first, count, result, sources);
    else
        impl_->demucs->separateRange(waveform, frames, first, count, result, sources);
}
} // namespace spectrum::stems
