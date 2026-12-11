#pragma once

#include <cmath>

namespace liberafx {

inline constexpr double kLbOpaqueDeterminantThreshold = 1e-8;

inline auto hasSafePositiveDeterminant(double worldDeterminant, double relativeDeterminant) noexcept -> bool
{
    return std::isfinite(worldDeterminant) &&
        std::isfinite(relativeDeterminant) &&
        worldDeterminant > kLbOpaqueDeterminantThreshold &&
        relativeDeterminant > kLbOpaqueDeterminantThreshold;
}

inline auto isValidAtlasGridValue(double value) noexcept -> bool
{
    return std::isfinite(value) &&
        value >= 0.0 &&
        value <= 256.0 &&
        std::floor(value) == value;
}

} // namespace liberafx
