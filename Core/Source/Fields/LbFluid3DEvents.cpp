#include "liberafx/engine/Fields/LbFluid3DEvents.h"

#include "../Math/LbRandomMath.h"

#include <algorithm>
#include <cmath>

namespace liberafx::gpu {

auto makeFluid3DEvents(const Fluid3DSettings& settings, const Fluid3DEvents& events, const std::array<float, 16>& domainToEffect,
    double seconds, std::uint32_t instanceSeed, std::uint32_t step, Fluid3DEventConstants& out) noexcept -> bool
{
    if (!validFluid3DSettings(settings) || !validFluid3DEvents(settings, events) || !std::isfinite(seconds) || seconds < 0) return false;
    for (const auto value : domainToEffect)
        if (!std::isfinite(value)) return false;
    auto constants = Fluid3DEventConstants{};
    constants.domainToEffect = domainToEffect;
    constants.cells = {settings.width, settings.height, settings.depth, math::randomWord(instanceSeed, step, events.set)};
    constants.domain = {settings.domainWidth, settings.domainHeight, settings.domainDepth, events.fromSpeed};
    constants.color = {settings.colorR, settings.colorG, settings.colorB, settings.colorA};
    auto placed = Fluid3DConstants{};
    const auto thrown = setFluid3DDomainToEffect(placed, domainToEffect) ? events.amount * seconds : 0.0;
    constants.rule = {static_cast<float>(thrown),
        kLbFluid3DEventReach * std::min({settings.domainWidth, settings.domainHeight, settings.domainDepth}), static_cast<float>(events.foam), 0};
    out = constants;
    return true;
}

} // namespace liberafx::gpu
