#pragma once
#include <mutex>

namespace spectrum::detail {
std::mutex &fftPlanningMutex();
}
