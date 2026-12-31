#include "../LbRandomMath.h"
#include "../LbDeterministicMath.h"
#include <algorithm>
#include <cmath>

namespace liberafx::math
{
auto instanceSystemSeed(std::uint32_t systemSeed, std::uint32_t instanceSeed) noexcept -> std::uint32_t
{
    return random_rule::LiberaInstanceSystemSeed(systemSeed, instanceSeed);
}

auto randomInteger(std::uint32_t seed, std::uint32_t sampleIndex, std::int32_t low, std::int32_t high,
    std::uint32_t streamBase) noexcept -> std::int32_t
{
    return random_rule::LiberaRandomInteger(seed, sampleIndex, streamBase, low, high);
}

auto randomSphereDirection(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t streamBase) noexcept -> LbVector
{
    auto z = 2 * randomUnit(seed, sampleIndex, streamBase) - 1;
    auto angle = 6.283185307179586476925286766559 * randomUnit(seed, sampleIndex, streamBase + 1);
    auto radius = std::sqrt(std::max(0.0, 1 - z * z));
    return {radius * liberafx::math::deterministic::cos(angle), radius * liberafx::math::deterministic::sin(angle), z};
}

auto randomSpherePoint(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t streamBase) noexcept -> LbVector
{
    auto direction = randomSphereDirection(seed, sampleIndex, streamBase);
    auto radius = liberafx::math::deterministic::cbrt(randomUnit(seed, sampleIndex, streamBase + 2));
    for (auto& component : direction)
    {
        component *= radius;
    }
    return direction;
}
}
