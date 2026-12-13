#include <spectrum/OfflineStems.h>
#include "native/NativeSeparatorPrivate.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace spectrum {
namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr double TwoPi = 6.28318530717958647692;
constexpr int ResamplerRadius = 32;
constexpr int ResamplerTaps = 2 * ResamplerRadius;
constexpr int ResamplerPhases = 1024;

bool cancelledNow(const OfflineCancelCallback &isCancelled)
{
    return isCancelled && isCancelled();
}

void reportProgress(const OfflineProgressCallback &onProgress, double &lastReported, double value)
{
    if (!onProgress)
        return;
    const double clamped = std::clamp(value, 0.0, 1.0);
    if (clamped >= 1.0 || lastReported < 0.0 || clamped - lastReported >= 0.005) {
        lastReported = clamped;
        onProgress(clamped);
    }
}

int defaultCpuThreads()
{
    DWORD_PTR process = 0;
    DWORD_PTR system = 0;
    int count = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system)) {
        while (process) {
            count += static_cast<int>(process & 1);
            process >>= 1;
        }
    }
    if (count <= 0)
        count = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    return std::min(4, count);
}

std::string toLowerAscii(std::string value)
{
    for (auto &ch : value)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return value;
}

double parseContextSecondsFromFilename(const std::string &lowerStem)
{
    double best = 0.0;
    std::size_t pos = 0;
    while (pos < lowerStem.size()) {
        std::size_t end = lowerStem.find_first_of("-_", pos);
        if (end == std::string::npos)
            end = lowerStem.size();
        const std::string token = lowerStem.substr(pos, end - pos);
        if (!token.empty() && std::isdigit(static_cast<unsigned char>(token.front()))) {
            bool validNumber = true;
            int dots = 0;
            for (const char ch : token) {
                if (ch == '.') {
                    ++dots;
                    if (dots > 1) {
                        validNumber = false;
                        break;
                    }
                } else if (!std::isdigit(static_cast<unsigned char>(ch))) {
                    validNumber = false;
                    break;
                }
            }
            if (validNumber) {
                try {
                    const double value = std::stod(token);
                    if (std::isfinite(value) && value >= 0.1 && value <= 60.0)
                        best = std::max(best, value);
                } catch (...) {
                }
            }
        }
        pos = end + 1;
    }
    return best;
}

struct ModelCandidate {
    std::filesystem::path path;
    double contextSeconds = 0.0;
    int familyScore = 0;
    bool int8OrExperimental = false;
    bool fp16 = false;
};

std::vector<std::filesystem::path> discoverModelCandidates(const std::filesystem::path &bundle,
                                                           StemBackend backend)
{
    std::error_code ec;
    if (std::filesystem::is_regular_file(bundle, ec))
        return {std::filesystem::absolute(bundle)};
    if (!std::filesystem::is_directory(bundle, ec))
        throw std::runtime_error("Stem model bundle path does not exist");

    std::vector<ModelCandidate> candidates;
    for (const auto &entry : std::filesystem::directory_iterator(bundle, ec)) {
        if (ec)
            break;
        if (!entry.is_regular_file(ec))
            continue;
        const auto ext = toLowerAscii(entry.path().extension().string());
        if (ext != ".onnx")
            continue;
        const auto stem = toLowerAscii(entry.path().stem().string());
        ModelCandidate item;
        item.path = std::filesystem::absolute(entry.path());
        item.contextSeconds = parseContextSecondsFromFilename(stem);
        item.int8OrExperimental = stem.find("int8") != std::string::npos ||
                                  stem.find("experimental") != std::string::npos ||
                                  stem.find("tail") != std::string::npos ||
                                  stem.find("slice") != std::string::npos;
        item.fp16 = stem.find("fp16") != std::string::npos;
        if (stem.find("scnet") != std::string::npos)
            item.familyScore = 2;
        else if (stem.find("demucs") != std::string::npos)
            item.familyScore = 1;
        candidates.push_back(std::move(item));
    }

    if (candidates.empty())
        throw std::runtime_error("No ONNX stem model files found in model bundle directory");

    std::sort(candidates.begin(), candidates.end(), [&](const ModelCandidate &a, const ModelCandidate &b) {
        const bool aSkipGpu = backend != StemBackend::Cpu && a.int8OrExperimental;
        const bool bSkipGpu = backend != StemBackend::Cpu && b.int8OrExperimental;
        if (aSkipGpu != bSkipGpu)
            return !aSkipGpu;
        if (a.int8OrExperimental != b.int8OrExperimental)
            return !a.int8OrExperimental;
        if (std::abs(a.contextSeconds - b.contextSeconds) > 1e-6)
            return a.contextSeconds > b.contextSeconds;
        if (a.familyScore != b.familyScore)
            return a.familyScore > b.familyScore;
        if (a.fp16 != b.fp16)
            return !a.fp16;
        return a.path.filename().wstring() < b.path.filename().wstring();
    });

    std::vector<std::filesystem::path> ordered;
    ordered.reserve(candidates.size());
    for (auto &c : candidates)
        ordered.push_back(std::move(c.path));
    return ordered;
}

std::size_t reflectedIndex(std::int64_t index, std::size_t length) noexcept
{
    if (length <= 1)
        return 0;
    const auto period = static_cast<std::int64_t>(2 * (length - 1));
    index %= period;
    if (index < 0)
        index += period;
    if (index >= static_cast<std::int64_t>(length))
        index = period - index;
    return static_cast<std::size_t>(index);
}

std::vector<std::array<float, ResamplerTaps>> buildSincTable(int inRate, int outRate)
{
    std::vector<std::array<float, ResamplerTaps>> table(ResamplerPhases + 1);
    const double cutoff = 0.94 * std::min(1.0, static_cast<double>(outRate) / inRate);
    for (int phase = 0; phase <= ResamplerPhases; ++phase) {
        const double frac = static_cast<double>(phase) / ResamplerPhases;
        double sum = 0.0;
        for (int tap = 0; tap < ResamplerTaps; ++tap) {
            const double x = static_cast<double>(tap - ResamplerRadius + 1) - frac;
            double value = 0.0;
            if (std::abs(x) <= ResamplerRadius) {
                const double window = 0.42 + 0.5 * std::cos(Pi * x / ResamplerRadius) +
                                      0.08 * std::cos(TwoPi * x / ResamplerRadius);
                const double sinc =
                    std::abs(x) < 1e-12 ? cutoff : std::sin(Pi * cutoff * x) / (Pi * x);
                value = window * sinc;
            }
            table[static_cast<std::size_t>(phase)][static_cast<std::size_t>(tap)] =
                static_cast<float>(value);
            sum += value;
        }
        const double inv = sum != 0.0 ? 1.0 / sum : 1.0;
        for (int tap = 0; tap < ResamplerTaps; ++tap)
            table[static_cast<std::size_t>(phase)][static_cast<std::size_t>(tap)] =
                static_cast<float>(
                    table[static_cast<std::size_t>(phase)][static_cast<std::size_t>(tap)] * inv);
    }
    return table;
}

bool resamplePlanarStereoZeroPhase(const std::vector<float> &inPlanar,
                                   std::size_t inFrames,
                                   int inRate,
                                   std::vector<float> &outPlanar,
                                   std::size_t outFrames,
                                   int outRate,
                                   const OfflineCancelCallback &isCancelled)
{
    outPlanar.assign(2 * outFrames, 0.0f);
    if (inFrames == 0 || outFrames == 0)
        return true;
    if (inRate == outRate && inFrames == outFrames) {
        std::copy_n(inPlanar.data(), 2 * inFrames, outPlanar.data());
        return true;
    }

    const auto table = buildSincTable(inRate, outRate);
    constexpr std::size_t Pad = ResamplerRadius + 2;
    std::vector<float> paddedLeft(inFrames + 2 * Pad, 0.0f);
    std::vector<float> paddedRight(inFrames + 2 * Pad, 0.0f);

    std::copy_n(inPlanar.data(), inFrames, paddedLeft.data() + Pad);
    std::copy_n(inPlanar.data() + inFrames, inFrames, paddedRight.data() + Pad);
    for (std::size_t p = 1; p <= Pad; ++p) {
        const std::size_t leftRef = reflectedIndex(-static_cast<std::int64_t>(p), inFrames);
        paddedLeft[Pad - p] = paddedLeft[Pad + leftRef];
        paddedRight[Pad - p] = paddedRight[Pad + leftRef];

        const std::size_t rightRef =
            reflectedIndex(static_cast<std::int64_t>(inFrames + p - 1), inFrames);
        paddedLeft[Pad + inFrames + p - 1] = paddedLeft[Pad + rightRef];
        paddedRight[Pad + inFrames + p - 1] = paddedRight[Pad + rightRef];
    }

    const double ratio = static_cast<double>(inRate) / static_cast<double>(outRate);
    for (std::size_t j = 0; j < outFrames; ++j) {
        if ((j & 4095u) == 0u && cancelledNow(isCancelled))
            return false;
        const double pos = static_cast<double>(j) * ratio;
        const auto center = std::min<std::int64_t>(
            static_cast<std::int64_t>(inFrames), static_cast<std::int64_t>(std::floor(pos)));
        const double frac = std::clamp(pos - static_cast<double>(center), 0.0, 1.0);
        const double scaledPhase = frac * ResamplerPhases;
        const auto p0 = std::min<std::size_t>(
            ResamplerPhases - 1, static_cast<std::size_t>(scaledPhase));
        const double pFrac = scaledPhase - static_cast<double>(p0);
        const double w0 = 1.0 - pFrac;
        const double w1 = pFrac;
        const auto &c0 = table[p0];
        const auto &c1 = table[p0 + 1];

        const std::size_t base = static_cast<std::size_t>(
            static_cast<std::int64_t>(Pad) + center - ResamplerRadius + 1);
        const float *srcL = paddedLeft.data() + base;
        const float *srcR = paddedRight.data() + base;

        double accL = 0.0;
        double accR = 0.0;
        for (int tap = 0; tap < ResamplerTaps; ++tap) {
            const double coeff = c0[static_cast<std::size_t>(tap)] * w0 +
                                 c1[static_cast<std::size_t>(tap)] * w1;
            accL += static_cast<double>(srcL[tap]) * coeff;
            accR += static_cast<double>(srcR[tap]) * coeff;
        }
        outPlanar[j] = static_cast<float>(accL);
        outPlanar[outFrames + j] = static_cast<float>(accR);
    }
    return true;
}

void downmixToPlanarStereo(const DecodedAudio &audio, std::vector<float> &planarStereo)
{
    const std::size_t frames = audio.frames();
    const int channels = audio.channels;
    planarStereo.resize(2 * frames);
    if (channels == 1) {
        for (std::size_t i = 0; i < frames; ++i) {
            const float raw = audio.samples[i];
            const float sample = std::isfinite(raw) ? raw : 0.0f;
            planarStereo[i] = sample;
            planarStereo[frames + i] = sample;
        }
    } else if (channels == 2) {
        for (std::size_t i = 0; i < frames; ++i) {
            const float l = audio.samples[2 * i];
            const float r = audio.samples[2 * i + 1];
            planarStereo[i] = std::isfinite(l) ? l : 0.0f;
            planarStereo[frames + i] = std::isfinite(r) ? r : 0.0f;
        }
    } else {
        for (std::size_t i = 0; i < frames; ++i) {
            double lSum = 0.0;
            double rSum = 0.0;
            int lCount = 0;
            int rCount = 0;
            for (int ch = 0; ch < channels; ++ch) {
                const float raw = audio.samples[i * static_cast<std::size_t>(channels) +
                                                static_cast<std::size_t>(ch)];
                const float s = std::isfinite(raw) ? raw : 0.0f;
                if (ch % 2 == 0) {
                    lSum += s;
                    ++lCount;
                } else {
                    rSum += s;
                    ++rCount;
                }
            }
            planarStereo[i] = lCount > 0 ? static_cast<float>(lSum / lCount) : 0.0f;
            planarStereo[frames + i] = rCount > 0 ? static_cast<float>(rSum / rCount) : 0.0f;
        }
    }
}

DecodedAudio packPlanarToDecoded(const std::vector<float> &planarStereo,
                                 std::size_t frames,
                                 int sampleRate,
                                 int originalChannels)
{
    DecodedAudio out;
    out.sampleRate = sampleRate;
    out.channels = originalChannels == 1 ? 1 : 2;
    out.samples.resize(frames * static_cast<std::size_t>(out.channels));
    if (out.channels == 1) {
        for (std::size_t i = 0; i < frames; ++i)
            out.samples[i] = 0.5f * (planarStereo[i] + planarStereo[frames + i]);
    } else {
        for (std::size_t i = 0; i < frames; ++i) {
            out.samples[2 * i] = planarStereo[i];
            out.samples[2 * i + 1] = planarStereo[frames + i];
        }
    }
    return out;
}

bool validStem(Stem stem) noexcept
{
    const auto idx = static_cast<std::size_t>(stem);
    return idx <= static_cast<std::size_t>(Stem::Accompaniment);
}

} // namespace

Result<OfflineStemResult> separateStemsOffline(const DecodedAudio &audio,
                                               const OfflineStemOptions &options,
                                               OfflineProgressCallback onProgress,
                                               OfflineCancelCallback isCancelled)
{
    if (audio.sampleRate < 8000 || audio.sampleRate > 192000 || audio.channels < 1 ||
        audio.channels > 8)
        return Error{ErrorCode::InvalidSource, "Expected 8000-192000 Hz and 1-8 channels"};
    const std::size_t inFrames = audio.frames();
    if (inFrames == 0 ||
        audio.samples.size() != inFrames * static_cast<std::size_t>(audio.channels))
        return Error{ErrorCode::InvalidSource, "Decoded audio buffer is empty or malformed"};
    if (options.stems.empty())
        return Error{ErrorCode::InvalidConfiguration, "At least one stem must be requested"};
    for (const auto stem : options.stems)
        if (!validStem(stem))
            return Error{ErrorCode::InvalidConfiguration, "Invalid stem requested"};
    const int backendValue = static_cast<int>(options.backend);
    if (backendValue < 0 || backendValue > 2 || options.gpuDevice < 0 || options.cpuThreads < 0 ||
        options.cpuThreads > 256)
        return Error{ErrorCode::InvalidConfiguration, "Invalid offline stem options"};

    std::set<Stem> requestedStems(options.stems.begin(), options.stems.end());
    std::uint32_t sourceMask = 0;
    for (const auto stem : requestedStems) {
        switch (stem) {
        case Stem::Drums:
            sourceMask |= 1u;
            break;
        case Stem::Bass:
            sourceMask |= 2u;
            break;
        case Stem::Other:
            sourceMask |= 4u;
            break;
        case Stem::Vocals:
            sourceMask |= 8u;
            break;
        case Stem::Accompaniment:
            sourceMask |= 7u;
            break;
        case Stem::Mixture:
            break;
        }
    }

    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};

    double lastProgress = -1.0;
    reportProgress(onProgress, lastProgress, 0.0);

    if (sourceMask == 0u) {
        OfflineStemResult result;
        result.modelFamily = "Mixture";
        result.provider = "None";
        result.stems.emplace(Stem::Mixture, audio);
        reportProgress(onProgress, lastProgress, 1.0);
        return result;
    }

    if (options.modelBundle.empty())
        return Error{ErrorCode::InvalidConfiguration, "No stem model bundle configured"};

    try {
        const auto candidates = discoverModelCandidates(options.modelBundle, options.backend);
        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};

        stems::NativeSeparator model;
        std::filesystem::path loadedModelPath;
        std::string lastError;
        bool loaded = false;

        for (const auto &candidate : candidates) {
            if (cancelledNow(isCancelled))
                return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
            stems::NativeSeparator::Options nativeOptions;
            nativeOptions.modelPath = candidate;
            nativeOptions.runtimeDirectory = std::filesystem::absolute(
                options.runtimeDirectory.empty() ? candidate.parent_path() / "runtime"
                                                 : options.runtimeDirectory);
            nativeOptions.provider = static_cast<stems::NativeProvider>(options.backend);
            nativeOptions.cpuThreads =
                options.cpuThreads > 0 ? options.cpuThreads : defaultCpuThreads();
            nativeOptions.gpuDevice = options.gpuDevice;
            nativeOptions.reuseInputTransforms = false;
            try {
                model.load(nativeOptions);
                loadedModelPath = candidate;
                loaded = true;
                break;
            } catch (const std::exception &error) {
                lastError = error.what();
            }
        }

        if (!loaded)
            return Error{ErrorCode::PreparationFailed,
                         lastError.empty() ? "Failed to load any stem separation model"
                                           : lastError};

        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
        reportProgress(onProgress, lastProgress, 0.05);

        const int modelRate = model.sampleRate();
        const std::size_t contextFrames = model.contextFrames();
        if (contextFrames < 4096)
            return Error{ErrorCode::PreparationFailed, "Unsupported stem model context length"};

        std::vector<float> inputPlanarStereo;
        downmixToPlanarStereo(audio, inputPlanarStereo);

        const std::size_t modelFrames =
            audio.sampleRate == modelRate
                ? inFrames
                : std::max<std::size_t>(
                      1,
                      static_cast<std::size_t>(std::llround(
                          static_cast<double>(inFrames) * modelRate / audio.sampleRate)));

        std::vector<float> mix44k;
        if (!resamplePlanarStereoZeroPhase(
                inputPlanarStereo, inFrames, audio.sampleRate, mix44k, modelFrames, modelRate, isCancelled))
            return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};

        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
        reportProgress(onProgress, lastProgress, 0.10);

        std::vector<Stem> separatedStems;
        for (const auto stem : requestedStems)
            if (stem != Stem::Mixture)
                separatedStems.push_back(stem);

        std::map<Stem, std::vector<double>> accumulators;
        for (const auto stem : separatedStems)
            accumulators.emplace(stem, std::vector<double>(2 * modelFrames, 0.0));
        std::vector<double> weightSum(modelFrames, 0.0);

        const std::size_t hop = std::max<std::size_t>(1024, ((contextFrames / 4) / 1024) * 1024);
        const std::size_t valid = std::min<std::size_t>(contextFrames, 2 * hop);
        const std::size_t margin = (contextFrames - valid) / 2;

        std::vector<float> chunkInput(2 * contextFrames, 0.0f);
        std::vector<float> chunkOutput;
        std::size_t chunkCount = 0;

        auto accumulateOutput = [&](std::int64_t outStart,
                                    std::size_t localBegin,
                                    std::size_t localEnd,
                                    std::size_t count,
                                    const std::vector<double> *windowWeights,
                                    bool nonZero) {
            for (std::size_t i = localBegin; i < localEnd; ++i) {
                const auto dst = static_cast<std::size_t>(outStart + static_cast<std::int64_t>(i));
                const double w = windowWeights ? (*windowWeights)[i] : 1.0;
                weightSum[dst] += w;
                if (!nonZero)
                    continue;
                for (const auto stem : separatedStems) {
                    auto &acc = accumulators[stem];
                    if (stem == Stem::Accompaniment) {
                        const double l =
                            static_cast<double>(chunkOutput[(0 * 2 + 0) * count + i]) +
                            static_cast<double>(chunkOutput[(1 * 2 + 0) * count + i]) +
                            static_cast<double>(chunkOutput[(2 * 2 + 0) * count + i]);
                        const double r =
                            static_cast<double>(chunkOutput[(0 * 2 + 1) * count + i]) +
                            static_cast<double>(chunkOutput[(1 * 2 + 1) * count + i]) +
                            static_cast<double>(chunkOutput[(2 * 2 + 1) * count + i]);
                        acc[dst] += l * w;
                        acc[modelFrames + dst] += r * w;
                    } else {
                        const auto srcIdx = static_cast<std::size_t>(stem);
                        acc[dst] +=
                            static_cast<double>(chunkOutput[(srcIdx * 2 + 0) * count + i]) * w;
                        acc[modelFrames + dst] +=
                            static_cast<double>(chunkOutput[(srcIdx * 2 + 1) * count + i]) * w;
                    }
                }
            }
        };

        if (modelFrames <= valid / 2) {
            if (cancelledNow(isCancelled))
                return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
            const std::size_t first = (contextFrames - modelFrames) / 2;
            std::fill(chunkInput.begin(), chunkInput.end(), 0.0f);
            bool nonZero = false;
            for (std::size_t i = 0; i < modelFrames; ++i) {
                const float l = mix44k[i];
                const float r = mix44k[modelFrames + i];
                chunkInput[first + i] = l;
                chunkInput[contextFrames + first + i] = r;
                if (l != 0.0f || r != 0.0f)
                    nonZero = true;
            }
            if (nonZero)
                model.separateRange(
                    chunkInput.data(), contextFrames, first, modelFrames, chunkOutput, sourceMask);
            if (cancelledNow(isCancelled))
                return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
            accumulateOutput(0, 0, modelFrames, modelFrames, nullptr, nonZero);
            chunkCount = 1;
            reportProgress(onProgress, lastProgress, 0.92);
        } else {
            std::vector<double> hann(valid, 1.0);
            for (std::size_t i = 0; i < valid; ++i)
                hann[i] = 0.5 - 0.5 * std::cos(TwoPi * (static_cast<double>(i) + 0.5) / valid);

            std::vector<std::int64_t> starts;
            for (std::int64_t outStart = -static_cast<std::int64_t>(hop);
                 outStart < static_cast<std::int64_t>(modelFrames);
                 outStart += static_cast<std::int64_t>(hop))
                starts.push_back(outStart);

            chunkCount = starts.size();
            for (std::size_t cIdx = 0; cIdx < starts.size(); ++cIdx) {
                if (cancelledNow(isCancelled))
                    return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};

                const std::int64_t outStart = starts[cIdx];
                const std::int64_t windowStart = outStart - static_cast<std::int64_t>(margin);

                std::fill(chunkInput.begin(), chunkInput.end(), 0.0f);
                const std::int64_t copyBegin = std::max<std::int64_t>(0, -windowStart);
                const std::int64_t copyEnd = std::min<std::int64_t>(
                    static_cast<std::int64_t>(contextFrames),
                    static_cast<std::int64_t>(modelFrames) - windowStart);
                bool nonZero = false;
                if (copyEnd > copyBegin) {
                    for (std::int64_t s = copyBegin; s < copyEnd; ++s) {
                        const auto src = static_cast<std::size_t>(windowStart + s);
                        const float l = mix44k[src];
                        const float r = mix44k[modelFrames + src];
                        chunkInput[static_cast<std::size_t>(s)] = l;
                        chunkInput[contextFrames + static_cast<std::size_t>(s)] = r;
                        if (l != 0.0f || r != 0.0f)
                            nonZero = true;
                    }
                }

                if (nonZero)
                    model.separateRange(
                        chunkInput.data(), contextFrames, margin, valid, chunkOutput, sourceMask);

                if (cancelledNow(isCancelled))
                    return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};

                const std::size_t localBegin =
                    outStart < 0 ? static_cast<std::size_t>(-outStart) : 0;
                const std::size_t localEnd = static_cast<std::size_t>(std::min<std::int64_t>(
                    static_cast<std::int64_t>(valid),
                    static_cast<std::int64_t>(modelFrames) - outStart));
                if (localEnd > localBegin)
                    accumulateOutput(outStart, localBegin, localEnd, valid, &hann, nonZero);

                reportProgress(onProgress,
                               lastProgress,
                               0.10 + 0.82 * static_cast<double>(cIdx + 1) / starts.size());
            }
        }

        OfflineStemResult result;
        result.modelPath = loadedModelPath;
        result.modelFamily = model.modelFamily();
        result.provider = model.providerName();
        result.contextFrames = contextFrames;
        result.chunkCount = chunkCount;

        if (requestedStems.count(Stem::Mixture))
            result.stems.emplace(Stem::Mixture, audio);

        std::vector<float> normalized44k(2 * modelFrames);
        std::vector<float> resampledBack;
        for (std::size_t sIdx = 0; sIdx < separatedStems.size(); ++sIdx) {
            if (cancelledNow(isCancelled))
                return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
            const Stem stem = separatedStems[sIdx];
            const auto &acc = accumulators[stem];
            for (std::size_t i = 0; i < modelFrames; ++i) {
                const double inv = weightSum[i] > 0.0 ? 1.0 / weightSum[i] : 0.0;
                const float l = static_cast<float>(acc[i] * inv);
                const float r = static_cast<float>(acc[modelFrames + i] * inv);
                normalized44k[i] = std::isfinite(l) ? l : 0.0f;
                normalized44k[modelFrames + i] = std::isfinite(r) ? r : 0.0f;
            }
            if (!resamplePlanarStereoZeroPhase(
                    normalized44k, modelFrames, modelRate, resampledBack, inFrames, audio.sampleRate, isCancelled))
                return Error{ErrorCode::Cancelled, "Offline stem separation cancelled"};
            result.stems.emplace(
                stem, packPlanarToDecoded(resampledBack, inFrames, audio.sampleRate, audio.channels));
            reportProgress(
                onProgress,
                lastProgress,
                0.92 + 0.08 * static_cast<double>(sIdx + 1) / separatedStems.size());
        }

        reportProgress(onProgress, lastProgress, 1.0);
        return result;
    } catch (const std::bad_alloc &) {
        return Error{ErrorCode::AllocationFailed, "Out of memory during offline stem separation"};
    } catch (const std::exception &error) {
        return Error{ErrorCode::PreparationFailed, error.what()};
    }
}

Result<DecodedAudio> separateStemOffline(const DecodedAudio &audio,
                                         Stem stem,
                                         const OfflineStemOptions &options,
                                         OfflineProgressCallback onProgress,
                                         OfflineCancelCallback isCancelled)
{
    OfflineStemOptions single = options;
    single.stems = {stem};
    auto separated = separateStemsOffline(audio, single, std::move(onProgress), std::move(isCancelled));
    if (!separated)
        return separated.error();
    auto it = separated.value().stems.find(stem);
    if (it == separated.value().stems.end())
        return Error{ErrorCode::PreparationFailed, "Requested stem was not produced"};
    return std::move(it->second);
}

} // namespace spectrum
