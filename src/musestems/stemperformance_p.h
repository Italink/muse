#pragma once
#include <spectrum/Stems.h>
#include <stdexcept>

namespace spectrum::stems::detail {
struct PerformancePreset {
    const wchar_t *modelFile;
    int hops;
    double inputQueueLimitMs;
};
inline PerformancePreset performancePreset(StemPerformance performance)
{
    switch (performance) {
    case StemPerformance::LowLatency:
        return {L"scnet-0.4875-fp16.onnx", 1, 60};
    case StemPerformance::Balanced:
        return {L"scnet-0.975-fp16.onnx", 2, 120};
    case StemPerformance::Quality:
        return {L"scnet-1.95-fp16.onnx", 2, 120};
    }
    throw std::invalid_argument("Invalid stem performance preset");
}
} // namespace spectrum::stems::detail
