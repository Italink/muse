#pragma once
#include <cstdint>

namespace spectrum {
enum class Feature : std::uint32_t {
    None = 0,
    Level = 1,
    Spectrum = 2,
    Energy = 4,
    Onset = 8,
    Accent = 16,
    Beat = 32,
    All = 63
};
constexpr Feature operator|(Feature a, Feature b) noexcept
{
    return Feature(std::uint32_t(a) | std::uint32_t(b));
}
constexpr Feature operator&(Feature a, Feature b) noexcept
{
    return Feature(std::uint32_t(a) & std::uint32_t(b));
}
inline Feature &operator|=(Feature &a, Feature b) noexcept
{
    return a = a | b;
}
constexpr bool any(Feature value) noexcept
{
    return std::uint32_t(value) != 0;
}
constexpr bool hasFeature(Feature values, Feature value) noexcept
{
    return (values & value) == value;
}
constexpr bool validFeatures(Feature value) noexcept
{
    return (std::uint32_t(value) & ~std::uint32_t(Feature::All)) == 0;
}
enum class FeatureState { NotRequested, WarmingUp, Ready, Failed };
struct FeatureAvailability {
    Feature requested = Feature::All, ready = Feature::None;
};
} // namespace spectrum
