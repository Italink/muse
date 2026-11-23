#include "NativeDemucsPrivate.h"
#include "muse/private/FftPlanningPrivate.h"

#include "OrtRuntimePrivate.h"
#include <fftw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>

namespace spectrum::stems {
namespace {

constexpr std::size_t fftSize = 4096;
constexpr std::size_t bins = fftSize / 2;
constexpr std::size_t hop = fftSize / 4;
constexpr std::size_t padding = 3 * hop / 2;
constexpr double pi = 3.14159265358979323846;

std::size_t reflected(std::int64_t index, std::size_t length)
{
    const auto period = static_cast<std::int64_t>(2 * (length - 1));
    index %= period;
    if (index < 0)
        index += period;
    if (index >= static_cast<std::int64_t>(length))
        index = period - index;
    return static_cast<std::size_t>(index);
}

void requireShape(const std::vector<int64_t> &actual,
                  const std::vector<int64_t> &expected,
                  const char *name)
{
    if (actual != expected)
        throw std::runtime_error(std::string("Unexpected ONNX tensor shape: ") + name);
}

} // namespace

class NativeDemucs::Impl {
public:
    explicit Impl(std::shared_ptr<detail::OrtRuntimeSession> runtimeSession)
        : ort(std::move(runtimeSession)),
          session(ort->session.get()),
          provider(ort->provider)
    {
        if (session->GetInputCount() != 2 || session->GetOutputCount() != 2)
            throw std::runtime_error(
                "Expected a split HT-Demucs core with two inputs and two outputs");
        Ort::AllocatorWithDefaultOptions allocator;
        const std::array<const char *, 2> expectedInputs{"waveform", "spectrum"};
        const std::array<const char *, 2> expectedOutputs{"frequency", "time"};
        for (std::size_t i = 0; i < 2; ++i) {
            if (std::string(session->GetInputNameAllocated(i, allocator).get()) !=
                    expectedInputs[i] ||
                std::string(session->GetOutputNameAllocated(i, allocator).get()) !=
                    expectedOutputs[i])
                throw std::runtime_error("Unexpected split HT-Demucs tensor names or order");
            if (session->GetInputTypeInfo(i).GetTensorTypeAndShapeInfo().GetElementType() !=
                    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
                session->GetOutputTypeInfo(i).GetTensorTypeAndShapeInfo().GetElementType() !=
                    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
                throw std::runtime_error("Native FFT requires float32 ONNX inputs and outputs");
        }
        const auto waveformShape =
            session->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        if (waveformShape.size() != 3 || waveformShape[0] != 1 || waveformShape[1] != 2 ||
            waveformShape[2] < static_cast<int64_t>(fftSize) || waveformShape[2] > 30 * 44100)
            throw std::runtime_error(
                "Expected a fixed stereo context between 4096 samples and 30 seconds");
        samples = static_cast<std::size_t>(waveformShape[2]);
        frames = (samples + hop - 1) / hop;
        const auto n = static_cast<int64_t>(samples);
        const auto t = static_cast<int64_t>(frames);
        const std::vector<int64_t> spectrumShape{1, 4, bins, t};
        const std::vector<int64_t> frequencyShape{1, 4, 4, bins, t};
        const std::vector<int64_t> timeShape{1, 4, 2, n};
        requireShape(session->GetInputTypeInfo(1).GetTensorTypeAndShapeInfo().GetShape(),
                     spectrumShape,
                     "spectrum");
        requireShape(session->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape(),
                     frequencyShape,
                     "frequency");
        requireShape(session->GetOutputTypeInfo(1).GetTensorTypeAndShapeInfo().GetShape(),
                     timeShape,
                     "time");
        waveform.resize(2 * samples);
        spectrum.resize(4 * bins * frames);
        frequency.resize(4 * 4 * bins * frames);
        time.resize(4 * 2 * samples);
        for (std::size_t i = 0; i < fftSize; ++i)
            window[i] = 0.5 - 0.5 * std::cos(2 * pi * static_cast<double>(i) / fftSize);
        auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        inputs.emplace_back(Ort::Value::CreateTensor<float>(
            memory, waveform.data(), waveform.size(), waveformShape.data(), waveformShape.size()));
        inputs.emplace_back(Ort::Value::CreateTensor<float>(
            memory, spectrum.data(), spectrum.size(), spectrumShape.data(), spectrumShape.size()));
        outputs.emplace_back(Ort::Value::CreateTensor<float>(memory,
                                                             frequency.data(),
                                                             frequency.size(),
                                                             frequencyShape.data(),
                                                             frequencyShape.size()));
        outputs.emplace_back(Ort::Value::CreateTensor<float>(
            memory, time.data(), time.size(), timeShape.data(), timeShape.size()));
        {
            std::lock_guard<std::mutex> lock(spectrum::detail::fftPlanningMutex());
            forward = fftw_plan_dft_r2c_1d(
                static_cast<int>(fftSize), fftInput.data(), fftOutput, FFTW_ESTIMATE);
            inverse = fftw_plan_dft_c2r_1d(
                static_cast<int>(fftSize), fftOutput, fftInput.data(), FFTW_ESTIMATE);
        }
        if (!forward || !inverse) {
            releasePlans();
            throw std::runtime_error("Cannot create native FFT plans");
        }
    }

    ~Impl()
    {
        releasePlans();
    }

    void separate(const float *input,
                  std::size_t length,
                  std::size_t first,
                  std::size_t count,
                  std::vector<float> &result,
                  std::uint32_t sources)
    {
        if (!input || length != samples)
            throw std::invalid_argument("NativeDemucs requires exactly one fixed stereo context");
        if (first >= samples || !count || count > samples - first)
            throw std::invalid_argument("NativeDemucs output range is outside the context");
        const auto started = std::chrono::steady_clock::now();
        std::copy_n(input, waveform.size(), waveform.begin());
        if (!std::all_of(
                waveform.begin(), waveform.end(), [](float x) { return std::isfinite(x); }))
            throw std::invalid_argument("NativeDemucs input must contain finite samples");
        for (std::size_t channel = 0; channel < 2; ++channel) {
            for (std::size_t frame = 0; frame < frames; ++frame) {
                const auto start =
                    static_cast<std::int64_t>(frame * hop) - static_cast<std::int64_t>(padding);
                for (std::size_t i = 0; i < fftSize; ++i)
                    fftInput[i] =
                        waveform[channel * samples +
                                 reflected(start + static_cast<std::int64_t>(i), samples)] *
                        window[i];
                fftw_execute(forward);
                for (std::size_t bin = 0; bin < bins; ++bin) {
                    spectrum[(2 * channel * bins + bin) * frames + frame] =
                        static_cast<float>(fftOutput[bin][0] / 64.0);
                    spectrum[((2 * channel + 1) * bins + bin) * frames + frame] =
                        static_cast<float>(fftOutput[bin][1] / 64.0);
                }
            }
        }
        const char *inputNames[] = {"waveform", "spectrum"};
        const char *outputNames[] = {"frequency", "time"};
        const auto beforeInference = std::chrono::steady_clock::now();
        session->Run(Ort::RunOptions{nullptr},
                     inputNames,
                     inputs.data(),
                     inputs.size(),
                     outputNames,
                     outputs.data(),
                     outputs.size());
        const auto afterInference = std::chrono::steady_clock::now();
        result.resize(8 * count);
        if (sources != 15)
            std::fill(result.begin(), result.end(), 0.f);
        overlap.resize(count);
        const auto rangeStart = padding + first;
        const auto rangeEnd = rangeStart + count;
        const auto firstFrame = rangeStart >= fftSize ? (rangeStart - fftSize) / hop + 1 : 0;
        const auto lastFrame = std::min(frames - 1, (rangeEnd - 1) / hop);
        for (std::size_t source = 0; source < 4; ++source) {
            if (!(sources & (1u << source)))
                continue;
            for (std::size_t channel = 0; channel < 2; ++channel) {
                std::fill(overlap.begin(), overlap.end(), 0.0);
                for (std::size_t frame = firstFrame; frame <= lastFrame; ++frame) {
                    for (std::size_t bin = 0; bin < bins; ++bin) {
                        fftOutput[bin][0] =
                            frequency[((4 * source + 2 * channel) * bins + bin) * frames + frame];
                        fftOutput[bin][1] =
                            frequency[((4 * source + 2 * channel + 1) * bins + bin) * frames +
                                      frame];
                    }
                    fftOutput[bins][0] = 0;
                    fftOutput[bins][1] = 0;
                    fftw_execute(inverse);
                    const auto begin = std::max(rangeStart, frame * hop);
                    const auto end = std::min(rangeEnd, frame * hop + fftSize);
                    for (std::size_t position = begin; position < end; ++position) {
                        const auto offset = position - frame * hop;
                        overlap[position - rangeStart] += fftInput[offset] * window[offset] / 64.0;
                    }
                }
                const auto base = (2 * source + channel) * count;
                const auto timeBase = (2 * source + channel) * samples + first;
                // Four periodic Hann windows have a constant squared sum of 1.5.
                for (std::size_t i = 0; i < count; ++i)
                    result[base + i] = time[timeBase + i] + static_cast<float>(overlap[i] / 1.5);
            }
        }
        if (!std::all_of(result.begin(), result.end(), [](float x) { return std::isfinite(x); }))
            throw std::runtime_error("NativeDemucs produced non-finite samples");
        const auto finished = std::chrono::steady_clock::now();
        timings.stftMs =
            std::chrono::duration<double, std::milli>(beforeInference - started).count();
        timings.inferenceMs =
            std::chrono::duration<double, std::milli>(afterInference - beforeInference).count();
        timings.istftMs =
            std::chrono::duration<double, std::milli>(finished - afterInference).count();
    }

    void releasePlans() noexcept
    {
        std::lock_guard<std::mutex> lock(spectrum::detail::fftPlanningMutex());
        if (forward)
            fftw_destroy_plan(forward);
        if (inverse)
            fftw_destroy_plan(inverse);
        forward = nullptr;
        inverse = nullptr;
    }

    std::shared_ptr<detail::OrtRuntimeSession> ort;
    Ort::Session *session = nullptr;
    std::vector<Ort::Value> inputs;
    std::vector<Ort::Value> outputs;
    std::vector<float> waveform, spectrum, frequency, time;
    std::vector<double> overlap;
    std::array<double, fftSize> window{}, fftInput{};
    fftw_complex fftOutput[fftSize / 2 + 1]{};
    fftw_plan forward = nullptr;
    fftw_plan inverse = nullptr;
    std::size_t samples = 0;
    std::size_t frames = 0;
    const char *provider = "CPU";
    Timings timings;
};

NativeDemucs::NativeDemucs() = default;
NativeDemucs::~NativeDemucs() = default;

void NativeDemucs::load(const Options &options)
{
    loadSession(std::make_shared<detail::OrtRuntimeSession>(options));
}

void NativeDemucs::loadSession(std::shared_ptr<detail::OrtRuntimeSession> session)
{
    impl_ = std::make_unique<Impl>(std::move(session));
}
int NativeDemucs::sampleRate() const noexcept
{
    return 44100;
}
std::size_t NativeDemucs::contextFrames() const noexcept
{
    return impl_ ? impl_->samples : 0;
}
const char *NativeDemucs::providerName() const noexcept
{
    return impl_ ? impl_->provider : "Unavailable";
}
NativeDemucs::Timings NativeDemucs::lastTimings() const noexcept
{
    return impl_ ? impl_->timings : Timings{};
}

void NativeDemucs::separate(const float *planarStereo,
                            std::size_t frames,
                            std::vector<float> &planarStems)
{
    if (!impl_)
        throw std::runtime_error("NativeDemucs has not loaded a model");
    impl_->separate(planarStereo, frames, 0, frames, planarStems, 15);
}

void NativeDemucs::separateRange(const float *planarStereo,
                                 std::size_t frames,
                                 std::size_t first,
                                 std::size_t count,
                                 std::vector<float> &planarStems,
                                 std::uint32_t sources)
{
    if (!impl_)
        throw std::runtime_error("NativeDemucs has not loaded a model");
    impl_->separate(planarStereo, frames, first, count, planarStems, sources);
}

} // namespace spectrum::stems
