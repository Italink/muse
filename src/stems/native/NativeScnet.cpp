#include "NativeScnet.h"
#include "OrtRuntime.h"
#include "spectrum/detail/FftPlanning.h"
#include <fftw3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>

namespace spectrum::stems {
namespace {

constexpr std::size_t fftSize = 4096, bins = 2049, hop = 1024;

std::size_t reflected(std::int64_t index, std::size_t length)
{
    // Centered STFT indices require at most one reflection at either edge.
    const auto period = static_cast<std::int64_t>(2 * (length - 1));
    if (index < 0) index = -index;
    if (index >= static_cast<std::int64_t>(length)) index = period - index;
    return static_cast<std::size_t>(index);
}

std::size_t integerMetadata(const detail::OrtRuntimeSession& ort, const char* key)
{
    const auto value = ort.metadata(key);
    std::size_t consumed = 0;
    if (value.empty()) throw std::runtime_error(std::string("Missing SCNet metadata: ") + key);
    const auto number = std::stoull(value, &consumed);
    if (consumed != value.size()) throw std::runtime_error(std::string("Invalid SCNet metadata: ") + key);
    return static_cast<std::size_t>(number);
}

void requireMetadata(const detail::OrtRuntimeSession& ort, const char* key, const char* expected)
{
    if (ort.metadata(key) != expected)
        throw std::runtime_error(std::string("Unexpected SCNet metadata: ") + key);
}

}

class NativeScnet::Impl {
public:
    explicit Impl(std::shared_ptr<detail::OrtRuntimeSession> runtimeSession, bool reuseTransforms)
        : ort(std::move(runtimeSession)), session(ort->session.get()), reuseInputTransforms(reuseTransforms)
    {
        requireMetadata(*ort, "model_family", "scnet");
        requireMetadata(*ort, "window", "rectangular");
        requireMetadata(*ort, "center", "true");
        requireMetadata(*ort, "pad_mode", "reflect");
        requireMetadata(*ort, "fft_normalized", "true");
        requireMetadata(*ort, "sources", "drums,bass,other,vocals");
        requireMetadata(*ort, "complex_channel_order", "L.real,L.imag,R.real,R.imag");
        if (integerMetadata(*ort, "nfft") != fftSize
            || integerMetadata(*ort, "hop_length") != hop
            || integerMetadata(*ort, "sample_rate") != 44100
            || integerMetadata(*ort, "std_correction") != 1)
            throw std::runtime_error("Unsupported SCNet FFT or normalization contract");
        const auto epsilon = ort->metadata("normalization_epsilon");
        std::size_t epsilonConsumed = 0;
        const auto epsilonValue = epsilon.empty() ? 0.0 : std::stod(epsilon, &epsilonConsumed);
        if (epsilonConsumed != epsilon.size() || !std::isfinite(epsilonValue)
            || std::abs(epsilonValue - 1e-5) > 1e-12)
            throw std::runtime_error("Unsupported SCNet normalization epsilon");
        samples = integerMetadata(*ort, "context_frames");
        if (samples < fftSize || samples > 30 * 44100)
            throw std::runtime_error("SCNet context is outside the supported range");
        auto rightPadding = hop - samples % hop;
        if ((samples + rightPadding) / hop % 2 == 0) rightPadding += hop;
        if (integerMetadata(*ort, "right_zero_padding_frames") != rightPadding)
            throw std::runtime_error("SCNet right padding differs from the native FFT contract");
        paddedSamples = samples + rightPadding;
        frames = paddedSamples / hop + 1;
        outputFrames = frames;
        const bool hasOutputOffset = !ort->metadata("output_frame_offset").empty();
        const bool hasOutputFrames = !ort->metadata("output_frames").empty();
        if (hasOutputOffset != hasOutputFrames)
            throw std::runtime_error("Incomplete SCNet output range metadata");
        if (hasOutputOffset) {
            outputFirstFrame = integerMetadata(*ort, "output_frame_offset");
            outputFrames = integerMetadata(*ort, "output_frames");
            if (!outputFrames || outputFrames > frames || outputFirstFrame > frames - outputFrames)
                throw std::runtime_error("SCNet output range exceeds the input spectrum");
        }
        if (session->GetInputCount() != 1 || session->GetOutputCount() != 1)
            throw std::runtime_error("Expected one SCNet spectrum input and output");
        Ort::AllocatorWithDefaultOptions allocator;
        if (std::string(session->GetInputNameAllocated(0, allocator).get()) != "mix_spec"
            || std::string(session->GetOutputNameAllocated(0, allocator).get()) != "stems_spec")
            throw std::runtime_error("Unexpected SCNet tensor names");
        const auto t = static_cast<int64_t>(frames);
        const std::vector<int64_t> inputShape{1, 4, bins, t};
        const std::vector<int64_t> outputShape{1, 4, 4, bins, static_cast<int64_t>(outputFrames)};
        const auto inputInfo = session->GetInputTypeInfo(0);
        const auto outputInfo = session->GetOutputTypeInfo(0);
        if (inputInfo.GetTensorTypeAndShapeInfo().GetShape() != inputShape
            || outputInfo.GetTensorTypeAndShapeInfo().GetShape() != outputShape
            || inputInfo.GetTensorTypeAndShapeInfo().GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT
            || outputInfo.GetTensorTypeAndShapeInfo().GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
            throw std::runtime_error("Unexpected SCNet float32 tensor shape");
        spectrum.resize(4 * bins * frames);
        rawSpectrum.resize(spectrum.size());
        if (reuseInputTransforms) previousWaveform.resize(2 * samples);
        frequency.resize(16 * bins * outputFrames);
        auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        input = Ort::Value::CreateTensor<float>(memory, spectrum.data(), spectrum.size(),
                                                inputShape.data(), inputShape.size());
        output = Ort::Value::CreateTensor<float>(memory, frequency.data(), frequency.size(),
                                                 outputShape.data(), outputShape.size());
        {
            std::lock_guard<std::mutex> lock(spectrum::detail::fftPlanningMutex());
            forward = fftw_plan_dft_r2c_1d(static_cast<int>(fftSize), fftInput.data(), fftOutput, FFTW_ESTIMATE);
            inverse = fftw_plan_dft_c2r_1d(static_cast<int>(fftSize), fftOutput, fftInput.data(), FFTW_ESTIMATE);
        }
        if (!forward || !inverse) {
            releasePlans();
            throw std::runtime_error("Cannot create SCNet FFT plans");
        }
    }

    ~Impl() { releasePlans(); }

    void separate(const float* waveform, std::size_t length, std::size_t first,
                  std::size_t count, std::vector<float>& result, std::uint32_t sources, bool masksOnly = false)
    {
        if (!waveform || length != samples || first >= samples || !count || count > samples - first)
            throw std::invalid_argument("Invalid SCNet input context or output range");
        const auto rangeStart = first + fftSize / 2;
        const auto rangeEnd = rangeStart + count;
        const auto firstFrame = rangeStart >= fftSize ? (rangeStart - fftSize) / hop + 1 : 0;
        const auto lastFrame = std::min(frames - 1, (rangeEnd - 1) / hop);
        if (firstFrame < outputFirstFrame || lastFrame >= outputFirstFrame + outputFrames)
            throw std::invalid_argument("Requested audio needs SCNet spectrum frames outside the exported output range");
        const auto started = std::chrono::steady_clock::now();
        if (!std::all_of(waveform, waveform + 2 * samples, [](float x) { return std::isfinite(x); }))
            throw std::invalid_argument("SCNet input must contain finite samples");
        bool reuse = reuseInputTransforms && cacheValid && count < samples && count % hop == 0;
        for (std::size_t channel = 0; reuse && channel < 2; ++channel)
            reuse = std::memcmp(waveform + channel * samples, previousWaveform.data() + channel * samples + count,
                                (samples - count) * sizeof(float)) == 0;
        timings.stftFramesComputed = timings.stftFramesReused = 0;
        const auto firstReusable = fftSize / (2 * hop);
        const auto shift = count / hop;
        const auto priorLast = std::min(frames - 1, (samples - fftSize / 2) / hop);
        const auto reusableEnd = reuse && priorLast >= shift ? priorLast - shift + 1 : 0;
        if (reusableEnd > firstReusable) {
            for (std::size_t row = 0; row < 4 * bins; ++row) {
                auto* values = rawSpectrum.data() + row * frames;
                std::memmove(values + firstReusable, values + firstReusable + shift,
                             (reusableEnd - firstReusable) * sizeof(float));
            }
            timings.stftFramesReused = 2 * (reusableEnd - firstReusable);
        }
        for (std::size_t channel = 0; channel < 2; ++channel) {
            for (std::size_t frame = 0; frame < frames; ++frame) {
                if (frame >= firstReusable && frame < reusableEnd) continue;
                const auto start = static_cast<std::int64_t>(frame * hop)
                    - static_cast<std::int64_t>(fftSize / 2);
                for (std::size_t i = 0; i < fftSize; ++i) {
                    const auto index = reflected(start + static_cast<std::int64_t>(i), paddedSamples);
                    fftInput[i] = index < samples ? waveform[channel * samples + index] : 0;
                }
                fftw_execute(forward);
                ++timings.stftFramesComputed;
                for (std::size_t bin = 0; bin < bins; ++bin) {
                    rawSpectrum[(2 * channel * bins + bin) * frames + frame]
                        = static_cast<float>(fftOutput[bin][0] / 64.0);
                    rawSpectrum[((2 * channel + 1) * bins + bin) * frames + frame]
                        = static_cast<float>(fftOutput[bin][1] / 64.0);
                }
            }
        }
        if (reuseInputTransforms) {
            std::copy_n(waveform, 2 * samples, previousWaveform.begin());
            cacheValid = true;
        }
        double sum = 0;
        for (const auto value : rawSpectrum) sum += value;
        const auto mean = static_cast<float>(sum / static_cast<double>(spectrum.size()));
        double variance = 0;
        for (const auto value : rawSpectrum) {
            const auto delta = static_cast<double>(value) - mean;
            variance += delta * delta;
        }
        const auto stddev = static_cast<float>(std::sqrt(variance / static_cast<double>(spectrum.size() - 1)));
        for (std::size_t i = 0; i < spectrum.size(); ++i)
            spectrum[i] = (rawSpectrum[i] - mean) / (stddev + 1e-5f);
        const auto beforeInference = std::chrono::steady_clock::now();
        const char* inputNames[] = {"mix_spec"};
        const char* outputNames[] = {"stems_spec"};
        session->Run(Ort::RunOptions{nullptr}, inputNames, &input, 1, outputNames, &output, 1);
        const auto afterInference = std::chrono::steady_clock::now();
        if (masksOnly) {
            result.resize(8 * bins);
            const auto last = std::min(frames - 1, samples / hop);
            const auto begin = last >= 3 ? last - 3 : 0;
            if (begin < outputFirstFrame || last >= outputFirstFrame + outputFrames)
                throw std::runtime_error("SCNet output does not cover the mask observation window");
            for (std::size_t channel = 0; channel < 2; ++channel) for (std::size_t bin = 0; bin < bins; ++bin) {
                std::array<double, 4> powers{}; double total = 0;
                for (std::size_t source = 0; source < 4; ++source) {
                    for (auto frame = begin; frame <= last; ++frame) {
                        const auto local = frame - outputFirstFrame;
                        const auto realIndex = ((4 * source + 2 * channel) * bins + bin) * outputFrames + local;
                        const auto imagIndex = ((4 * source + 2 * channel + 1) * bins + bin) * outputFrames + local;
                        const double real = frequency[realIndex] * stddev + mean;
                        const double imag = frequency[imagIndex] * stddev + mean;
                        powers[source] += real * real + imag * imag;
                    }
                    if (!std::isfinite(powers[source])) throw std::runtime_error("SCNet mask contains non-finite power");
                    total += powers[source];
                }
                for (std::size_t source = 0; source < 4; ++source)
                    result[(source * 2 + channel) * bins + bin] = total > 1e-24 ? float(powers[source] / total) : .25f;
            }
            timings.stftMs = std::chrono::duration<double, std::milli>(beforeInference - started).count();
            timings.inferenceMs = std::chrono::duration<double, std::milli>(afterInference - beforeInference).count();
            timings.istftMs = 0;
            return;
        }
        result.resize(8 * count);
        if (sources != 15) std::fill(result.begin(), result.end(), 0.f);
        overlap.resize(count);
        normalization.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto position = rangeStart + i;
            const auto left = position >= fftSize ? (position - fftSize) / hop + 1 : 0;
            const auto right = std::min(frames - 1, position / hop);
            normalization[i] = static_cast<double>(right - left + 1);
        }
        for (std::size_t source = 0; source < 4; ++source) {
            if (!(sources & (1u << source))) continue;
            for (std::size_t channel = 0; channel < 2; ++channel) {
                std::fill(overlap.begin(), overlap.end(), 0.0);
                for (std::size_t frame = firstFrame; frame <= lastFrame; ++frame) {
                    for (std::size_t bin = 0; bin < bins; ++bin) {
                        const auto localFrame = frame - outputFirstFrame;
                        const auto realIndex = ((4 * source + 2 * channel) * bins + bin) * outputFrames + localFrame;
                        const auto imagIndex = ((4 * source + 2 * channel + 1) * bins + bin) * outputFrames + localFrame;
                        const float real = frequency[realIndex] * stddev + mean;
                        const float imag = frequency[imagIndex] * stddev + mean;
                        fftOutput[bin][0] = real;
                        fftOutput[bin][1] = imag;
                    }
                    fftw_execute(inverse);
                    const auto begin = std::max(rangeStart, frame * hop);
                    const auto end = std::min(rangeEnd, frame * hop + fftSize);
                    for (std::size_t position = begin; position < end; ++position)
                        overlap[position - rangeStart] += fftInput[position - frame * hop] / 64.0;
                }
                const auto base = (2 * source + channel) * count;
                for (std::size_t i = 0; i < count; ++i)
                    result[base + i] = static_cast<float>(overlap[i] / normalization[i]);
            }
        }
        if (!std::all_of(result.begin(), result.end(), [](float x) { return std::isfinite(x); }))
            throw std::runtime_error("SCNet produced non-finite samples");
        const auto finished = std::chrono::steady_clock::now();
        timings.stftMs = std::chrono::duration<double, std::milli>(beforeInference - started).count();
        timings.inferenceMs = std::chrono::duration<double, std::milli>(afterInference - beforeInference).count();
        timings.istftMs = std::chrono::duration<double, std::milli>(finished - afterInference).count();
    }

    void releasePlans() noexcept
    {
        std::lock_guard<std::mutex> lock(spectrum::detail::fftPlanningMutex());
        if (forward) fftw_destroy_plan(forward);
        if (inverse) fftw_destroy_plan(inverse);
        forward = nullptr;
        inverse = nullptr;
    }

    std::shared_ptr<detail::OrtRuntimeSession> ort;
    Ort::Session* session = nullptr;
    Ort::Value input{nullptr}, output{nullptr};
    std::vector<float> spectrum, frequency;
    std::vector<float> rawSpectrum, previousWaveform;
    bool reuseInputTransforms = true, cacheValid = false;
    std::vector<double> overlap, normalization;
    std::array<double, fftSize> fftInput{};
    fftw_complex fftOutput[bins]{};
    fftw_plan forward = nullptr, inverse = nullptr;
    std::size_t samples = 0, paddedSamples = 0, frames = 0, outputFirstFrame = 0, outputFrames = 0;
    Timings timings;
};

NativeScnet::NativeScnet() = default;
NativeScnet::~NativeScnet() = default;
void NativeScnet::load(const Options& options) { loadSession(std::make_shared<detail::OrtRuntimeSession>(options), options.reuseInputTransforms); }
void NativeScnet::loadSession(std::shared_ptr<detail::OrtRuntimeSession> session, bool reuseInputTransforms)
{
    impl_ = std::make_unique<Impl>(std::move(session), reuseInputTransforms);
}
int NativeScnet::sampleRate() const noexcept { return 44100; }
std::size_t NativeScnet::contextFrames() const noexcept { return impl_ ? impl_->samples : 0; }
const char* NativeScnet::providerName() const noexcept { return impl_ ? impl_->ort->provider : "Unavailable"; }
NativeScnet::Timings NativeScnet::lastTimings() const noexcept { return impl_ ? impl_->timings : Timings{}; }
void NativeScnet::separate(const float* waveform, std::size_t frames, std::vector<float>& result)
{
    separateRange(waveform, frames, 0, frames, result);
}
void NativeScnet::separateRange(const float* waveform, std::size_t frames,
                               std::size_t first, std::size_t count, std::vector<float>& result, std::uint32_t sources)
{
    if (!impl_) throw std::runtime_error("NativeScnet has not loaded a model");
    impl_->separate(waveform, frames, first, count, result, sources);
}
void NativeScnet::estimateMasks(const float* waveform, std::size_t length, std::size_t shiftFrames, std::vector<float>& masks)
{
    if (!impl_) throw std::runtime_error("NativeScnet has not loaded a model");
    const auto count = std::min(length, std::max<std::size_t>(hop, shiftFrames));
    impl_->separate(waveform, length, length - count, count, masks, 0, true);
}

}
