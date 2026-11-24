#include "NativeSeparatorPrivate.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int wmain(int argc, wchar_t *argv[])
{
    try {
        std::map<std::wstring, std::wstring> args;
        for (int i = 1; i + 1 < argc; i += 2)
            args[argv[i]] = argv[i + 1];
        auto required = [&](const wchar_t *name) -> std::wstring {
            const auto found = args.find(name);
            if (found == args.end())
                throw std::runtime_error("Missing required probe argument");
            return found->second;
        };
        auto number = [&](const wchar_t *name, int fallback) {
            const auto found = args.find(name);
            return found == args.end() ? fallback : std::stoi(found->second);
        };
        spectrum::stems::NativeSeparator::Options options;
        options.modelPath = required(L"--model");
        options.runtimeDirectory = required(L"--runtime");
        options.cpuThreads = number(L"--threads", 4);
        options.gpuDevice = number(L"--gpu-device", 0);
        options.graphOptimizations = number(L"--optimize", 1) != 0;
        options.directMLGraphFusion = number(L"--dml-fusion", 0) != 0;
        options.reuseInputTransforms = number(L"--fft-cache", 1) != 0;
        const auto profile = args.find(L"--profile");
        if (profile != args.end())
            options.profilePrefix = profile->second;
        const auto dependencyDirectory = args.find(L"--dependency-dir");
        if (dependencyDirectory != args.end()) {
            auto directory = std::filesystem::absolute(dependencyDirectory->second);
            directory.make_preferred();
            if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) ||
                !AddDllDirectory(directory.c_str()))
                throw std::runtime_error("Cannot register the native dependency directory");
        }
        const auto provider = required(L"--provider");
        if (provider == L"dml")
            options.provider = spectrum::stems::NativeSeparator::Provider::DirectML;
        else if (provider == L"cuda")
            options.provider = spectrum::stems::NativeSeparator::Provider::Cuda;
        else if (provider != L"cpu")
            throw std::runtime_error("Unknown probe provider");
        spectrum::stems::NativeSeparator model;
        const auto beforeLoad = std::chrono::steady_clock::now();
        model.load(options);
        const auto afterLoad = std::chrono::steady_clock::now();
        const auto inputPath = std::filesystem::path(required(L"--input"));
        const auto bytes = 2 * model.contextFrames() * sizeof(float);
        if (std::filesystem::file_size(inputPath) != bytes)
            throw std::runtime_error("Input file does not contain one planar stereo context");
        std::vector<float> input(2 * model.contextFrames());
        std::ifstream stream(inputPath, std::ios::binary);
        stream.read(reinterpret_cast<char *>(input.data()), static_cast<std::streamsize>(bytes));
        if (!stream)
            throw std::runtime_error("Cannot read input PCM");
        std::vector<float> output;
        const int warmup = number(L"--warmup", 0);
        const int iterations = number(L"--iterations", 1);
        const int periodMs = number(L"--period-ms", 0);
        if (warmup < 0 || iterations < 1 || periodMs < 0)
            throw std::runtime_error("Invalid probe iteration count or period");
        const auto first = static_cast<std::size_t>(number(L"--first", 0));
        const auto count =
            static_cast<std::size_t>(number(L"--count", static_cast<int>(model.contextFrames())));
        auto separate = [&] {
            model.separateRange(input.data(), model.contextFrames(), first, count, output);
        };
        for (int i = 0; i < warmup; ++i)
            separate();
        std::vector<double> milliseconds;
        std::vector<spectrum::stems::NativeSeparator::Timings> timings;
        auto next = std::chrono::steady_clock::now();
        for (int i = 0; i < iterations; ++i) {
            const auto started = std::chrono::steady_clock::now();
            separate();
            timings.push_back(model.lastTimings());
            milliseconds.push_back(std::chrono::duration<double, std::milli>(
                                       std::chrono::steady_clock::now() - started)
                                       .count());
            if (periodMs && i + 1 < iterations) {
                next += std::chrono::milliseconds(periodMs);
                std::this_thread::sleep_until(next);
            }
        }
        const auto outputPath = args.find(L"--output");
        if (outputPath != args.end()) {
            std::ofstream target(std::filesystem::path(outputPath->second), std::ios::binary);
            target.write(reinterpret_cast<const char *>(output.data()),
                         static_cast<std::streamsize>(output.size() * sizeof(float)));
            if (!target)
                throw std::runtime_error("Cannot write output PCM");
        }
        std::cout << "{\"provider\":\"" << model.providerName()
                  << "\",\"contextFrames\":" << model.contextFrames() << ",\"loadMs\":"
                  << std::chrono::duration<double, std::milli>(afterLoad - beforeLoad).count()
                  << ",\"latencyMs\":[";
        for (std::size_t i = 0; i < milliseconds.size(); ++i)
            std::cout << (i ? "," : "") << milliseconds[i];
        std::cout << "],\"stftMs\":[";
        for (std::size_t i = 0; i < timings.size(); ++i)
            std::cout << (i ? "," : "") << timings[i].stftMs;
        std::cout << "],\"inferenceMs\":[";
        for (std::size_t i = 0; i < timings.size(); ++i)
            std::cout << (i ? "," : "") << timings[i].inferenceMs;
        std::cout << "],\"istftMs\":[";
        for (std::size_t i = 0; i < timings.size(); ++i)
            std::cout << (i ? "," : "") << timings[i].istftMs;
        std::cout << "]}" << std::endl;
        const int holdMs = number(L"--hold-ms", 0);
        if (holdMs > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(holdMs));
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
