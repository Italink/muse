#include "OrtRuntimePrivate.h"

#ifndef NOMINMAX
#    define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mutex>
#include <stdexcept>

namespace spectrum::stems::detail {
namespace {

struct Runtime {
    HMODULE module = nullptr;
    HMODULE directML = nullptr;
    std::filesystem::path directory;

    ~Runtime()
    {
        if (module)
            FreeLibrary(module);
        if (directML)
            FreeLibrary(directML);
    }
};

Runtime &runtime(const std::filesystem::path &directory)
{
    static std::mutex mutex;
    static Runtime *loaded = nullptr;
    std::lock_guard<std::mutex> lock(mutex);
    const auto absolute = std::filesystem::weakly_canonical(directory);
    if (loaded) {
        std::error_code error;
        if (loaded->directory != absolute &&
            !std::filesystem::equivalent(loaded->directory, absolute, error))
            throw std::runtime_error(
                "Changing the ONNX Runtime directory requires an application restart");
        return *loaded;
    }
    auto candidate = std::make_unique<Runtime>();
    candidate->directory = absolute;
    const auto directML = absolute / L"DirectML.dll";
    constexpr DWORD flags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
    if (std::filesystem::exists(directML))
        candidate->directML = LoadLibraryExW(directML.c_str(), nullptr, flags);
    candidate->module = LoadLibraryExW((absolute / L"onnxruntime.dll").c_str(), nullptr, flags);
    if (!candidate->module) {
        const auto error = GetLastError();
        throw std::runtime_error(
            "Cannot load onnxruntime.dll or a native dependency (Windows error " +
            std::to_string(error) + ")");
    }
    using GetApiBase = const OrtApiBase *(ORT_API_CALL *)();
    const auto getApiBase =
        reinterpret_cast<GetApiBase>(GetProcAddress(candidate->module, "OrtGetApiBase"));
    if (!getApiBase)
        throw std::runtime_error("The selected DLL does not export OrtGetApiBase");
    const auto api = getApiBase()->GetApi(ORT_API_VERSION);
    if (!api)
        throw std::runtime_error("The ONNX Runtime DLL is older than the build headers");
    Ort::InitApi(api);
    // ORT's C++ API pointer is process-global, so retain this DLL until process exit.
    loaded = candidate.release();
    return *loaded;
}

} // namespace

OrtRuntimeSession::OrtRuntimeSession(const NativeInferenceOptions &options)
{
    if (options.cpuThreads < 1 || options.cpuThreads > 256 || options.gpuDevice < 0)
        throw std::invalid_argument("Invalid ONNX Runtime options");
    if (options.modelPath.empty() || options.runtimeDirectory.empty())
        throw std::invalid_argument("Model and runtime paths must be explicit");
    auto &library = runtime(options.runtimeDirectory);
    env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "muse.Stems");
    Ort::SessionOptions sessionOptions;
    if (!options.profilePrefix.empty())
        sessionOptions.EnableProfiling(options.profilePrefix.c_str());
    sessionOptions.SetIntraOpNumThreads(options.cpuThreads);
    sessionOptions.SetInterOpNumThreads(1);
    sessionOptions.SetGraphOptimizationLevel(options.graphOptimizations
                                                 ? GraphOptimizationLevel::ORT_ENABLE_ALL
                                                 : GraphOptimizationLevel::ORT_DISABLE_ALL);
    sessionOptions.AddConfigEntry("session.intra_op.allow_spinning", "0");
    sessionOptions.AddConfigEntry("session.inter_op.allow_spinning", "0");
    if (options.provider == NativeProvider::DirectML) {
        using AppendDml = OrtStatus *(ORT_API_CALL *)(OrtSessionOptions *, int);
        const auto append = reinterpret_cast<AppendDml>(
            GetProcAddress(library.module, "OrtSessionOptionsAppendExecutionProvider_DML"));
        if (!append)
            throw std::runtime_error("The selected ONNX Runtime DLL does not include DirectML");
        sessionOptions.DisableMemPattern();
        sessionOptions.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        if (!options.directMLGraphFusion)
            sessionOptions.AddConfigEntry("ep.dml.disable_graph_fusion", "1");
        Ort::ThrowOnError(append(sessionOptions, options.gpuDevice));
        provider = "DirectML";
    } else if (options.provider == NativeProvider::Cuda) {
        OrtCUDAProviderOptions cudaOptions{};
        cudaOptions.device_id = options.gpuDevice;
        cudaOptions.cudnn_conv_algo_search = OrtCudnnConvAlgoSearchHeuristic;
        sessionOptions.AppendExecutionProvider_CUDA(cudaOptions);
        provider = "CUDA";
    }
    session = std::make_unique<Ort::Session>(*env, options.modelPath.c_str(), sessionOptions);
}

std::string OrtRuntimeSession::metadata(const char *key) const
{
    Ort::AllocatorWithDefaultOptions allocator;
    const auto value = session->GetModelMetadata().LookupCustomMetadataMapAllocated(key, allocator);
    return value ? std::string(value.get()) : std::string();
}

} // namespace spectrum::stems::detail
