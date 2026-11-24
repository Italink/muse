#pragma once

#include "NativeInferencePrivate.h"
#ifndef ORT_API_MANUAL_INIT
#    define ORT_API_MANUAL_INIT
#endif
#include <onnxruntime_cxx_api.h>
#include <memory>
#include <string>

namespace spectrum::stems::detail {

class OrtRuntimeSession final {
public:
    explicit OrtRuntimeSession(const NativeInferenceOptions &options);
    std::string metadata(const char *key) const;

    std::unique_ptr<Ort::Env> env;
    std::unique_ptr<Ort::Session> session;
    const char *provider = "CPU";
};

} // namespace spectrum::stems::detail
