#pragma once

// #144 helpers shared by LbTypedMath.cpp and LbTypedRotation.cpp. Include after LbFloatPolicy.h.

#include "liberafx/math/LbTypedMath.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace liberafx::math::typed::typed_math_detail
{
template <std::size_t size>
inline auto finite(const std::array<float, size>& values) noexcept -> bool
{
    for (auto value : values)
    {
        if (!std::isfinite(value)) return false;
    }
    return true;
}

// 2^-e for the exponent e of the largest magnitude, so scaled values are below 1 and products cannot overflow.
// Multiplying by a power of two is exact (unless a value becomes subnormal).
template <std::size_t size>
inline auto powerOfTwoScale(const std::array<float, size>& values, int& exponent) noexcept -> bool
{
    auto largest = 0.0f;
    for (auto value : values)
    {
        const auto magnitude = std::fabs(value);
        if (magnitude > largest) largest = magnitude;
    }
    if (largest == 0) return false;
    static_cast<void>(std::frexp(largest, &exponent));
    return true;
}

inline auto rowLength3(float a, float b, float c) noexcept -> float
{
    return std::sqrt((a * a + b * b) + c * c);
}

inline auto rowLength4(float a, float b, float c, float d) noexcept -> float
{
    return std::sqrt(((a * a + b * b) + c * c) + d * d);
}

template <std::size_t size>
inline auto scaleValues(const std::array<float, size>& values, float factor) noexcept -> std::array<float, size>
{
    auto result = values;
    for (auto& value : result) value *= factor;
    return result;
}

template <std::size_t size>
inline auto finiteOrClear(std::array<float, size>& result) noexcept -> bool
{
    if (finite(result)) return true;
    result.fill(0);
    return false;
}
} // namespace liberafx::math::typed::typed_math_detail
