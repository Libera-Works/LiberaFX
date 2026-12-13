#include "liberafx/LbParticleSort.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace liberafx {

bool parseParticleSortMode(const char* text, ParticleSortMode& out) noexcept
{
    if (text == nullptr) return false;
    static constexpr const char* names[kLbParticleSortModeCount]{"none", "viewDepth", "distance", "oldestFirst", "youngestFirst"};
    for (std::uint32_t index = 0; index < kLbParticleSortModeCount; ++index)
        if (std::strcmp(text, names[index]) == 0)
        {
            out = static_cast<ParticleSortMode>(index);
            return true;
        }
    return false;
}

float particleSortKey(ParticleSortMode mode, const double cameraToWorld[16], const double position[3], double age) noexcept
{
    // Columns of the view matrix (row-major, column vectors): 2 = Forward, 3 = Position.
    double value = 0;
    switch (mode)
    {
    case ParticleSortMode::ViewDepth:
    case ParticleSortMode::Distance:
    {
        const double d[3]{position[0] - cameraToWorld[3], position[1] - cameraToWorld[7], position[2] - cameraToWorld[11]};
        value = mode == ParticleSortMode::ViewDepth
            ? d[0] * cameraToWorld[2] + d[1] * cameraToWorld[6] + d[2] * cameraToWorld[10]
            : d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        value = -value; // farthest first
        break;
    }
    case ParticleSortMode::OldestFirst: value = -age; break;
    case ParticleSortMode::YoungestFirst: value = age; break;
    case ParticleSortMode::None: return 0;
    }
    const auto key = static_cast<float>(value);
    return std::isfinite(key) ? key : std::numeric_limits<float>::infinity();
}

Result sortParticles(ParticleSortMode mode, const double cameraToWorld[16], const double* outputs, std::size_t stride,
    std::size_t positionOffset, const RenderParticle* particles, std::size_t count, float* keys, std::uint32_t* order) noexcept
{
    if (count == 0) return Result::Ok;
    if (order == nullptr || static_cast<std::uint32_t>(mode) >= kLbParticleSortModeCount ||
        count > std::numeric_limits<std::uint32_t>::max())
        return Result::InvalidArgument;
    std::iota(order, order + count, 0u);
    if (mode == ParticleSortMode::None) return Result::Ok;
    const auto byPosition = mode == ParticleSortMode::ViewDepth || mode == ParticleSortMode::Distance;
    if (keys == nullptr || particles == nullptr || cameraToWorld == nullptr ||
        (byPosition && (outputs == nullptr || positionOffset + 3 > stride)))
        return Result::InvalidArgument;
    for (std::size_t index = 0; index < count; ++index)
        keys[index] = particleSortKey(mode, cameraToWorld, byPosition ? outputs + index * stride + positionOffset : nullptr,
            particles[index].age);
    // Ascending key; equal keys by ascending particle id, then index (ids are unique in a system).
    std::sort(order, order + count, [&](std::uint32_t a, std::uint32_t b) {
        if (keys[a] != keys[b]) return keys[a] < keys[b];
        if (particles[a].id != particles[b].id) return particles[a].id < particles[b].id;
        return a < b;
    });
    return Result::Ok;
}

} // namespace liberafx
