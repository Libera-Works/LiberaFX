#pragma once

// How a Fluid 3D is lit (docs/design/fluid-3d-light.md, #349): the size of its light grid and the constants of the SDK modules
// fluid-3d-light (the grid) and fluid-3d-volume-lit (the draw). An engine only finds the scene's light; the numbers are made here.

#include "liberafx/engine/Fields/LbFluid3D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace liberafx::gpu {

// The light of the engine's scene, once per frame. Colours are linear: what a white matte surface that faces the light shows.
inline constexpr std::uint32_t kLbFluid3DSunKnown = 1, kLbFluid3DAmbientKnown = 2;
struct Fluid3DSceneLight {
    std::uint32_t known = 0;         // kLbFluid3DSunKnown | kLbFluid3DAmbientKnown; what is not known comes from the fluid's own light
    float towards[3] = {0, 1, 0};    // to the light, along the axes of the fluid's box (any length)
    float sun[3] = {0, 0, 0};        // 0 0 0: the scene has no directional light
    float ambient[3] = {0, 0, 0};    // the light from all around
};

struct Fluid3DLightPlan {
    std::uint32_t cells[3] = {0, 0, 0}; // texels of LightGrid (and Embers), RGBA16F
    std::uint32_t embers = 0;           // 1: dispatch the Embers kernel before Light; 0: bind a stand-in as Embers
    // fluid-3d-light: Grid, Domain, LightCells, LightDirection, Look, FireColor, Glow.
    std::array<std::array<float, 4>, 7> grid{};
    // What fluid-3d-volume-lit has after the constants of fluid-3d-volume: SunDirection, Sun, Ambient, ShadowColor, SmokeColor.
    std::array<std::array<float, 4>, 5> draw{};
};
static_assert(sizeof(Fluid3DLightPlan) == 16 + 12 * 16, "The light plan has no padding.");

inline constexpr std::uint32_t kLbFluid3DLightAxis = 64, kLbFluid3DLightCells = 32768;
inline constexpr float kLbFluid3DShadowSteps = 32, kLbFluid3DFireLightSteps = 6;

// Water keeps its own look.
inline auto fluid3DLit(const Fluid3DSettings& s) noexcept -> bool { return s.light.source != 0 && s.model != 2; }

inline auto fluid3DWantsSceneLight(const Fluid3DSettings& s) noexcept -> bool { return fluid3DLit(s) && s.light.source == 1; }

// Fine: the smallest whole divisor from 2 up that keeps 64 cells an axis and 32,768 in all. Coarse: twice that divisor.
inline auto fluid3DLightCells(const Fluid3DSettings& s) noexcept -> std::array<std::uint32_t, 3>
{
    const auto cells = [&](std::uint32_t f) {
        return std::array<std::uint32_t, 3>{(s.width + f - 1) / f, (s.height + f - 1) / f, (s.depth + f - 1) / f};
    };
    auto f = 2u;
    for (auto c = cells(f); std::max({c[0], c[1], c[2]}) > kLbFluid3DLightAxis || c[0] * c[1] * c[2] > kLbFluid3DLightCells; c = cells(f)) ++f;
    return cells(s.light.coarse ? f * 2 : f);
}

// The memory a lit fluid adds: LightGrid, and Embers when a fire lights its smoke.
inline auto fluid3DLightBytes(const Fluid3DSettings& s) noexcept -> std::uint64_t
{
    if (!fluid3DLit(s)) return 0;
    const auto c = fluid3DLightCells(s);
    return std::uint64_t{8} * c[0] * c[1] * c[2] * (s.model == 1 && s.light.fireStrength > 0 ? 2 : 1);
}

inline auto makeFluid3DLight(const Fluid3DSettings& s, const Fluid3DSceneLight& scene, Fluid3DLightPlan& out) noexcept -> bool
{
    if (!validFluid3DSettings(s) || !fluid3DLit(s)) return false;
    const auto& light = s.light;
    auto from = scene;
    const auto known = light.source == 2 ? 0u : scene.known;
    const float own[3] = {light.directionX, light.directionY, light.directionZ};
    const float ownSun[3] = {light.colorR, light.colorG, light.colorB};
    const float ownAmbient[3] = {light.ambientR, light.ambientG, light.ambientB};
    // The fluid's own light from all around stands next to a light of brightness 1. Next to a brighter light of the scene
    // (daylight in physical units) it grows with it, or the shadow would be black.
    const auto brightest = std::max({scene.sun[0], scene.sun[1], scene.sun[2]});
    const auto around = known & kLbFluid3DSunKnown && brightest > 1 ? brightest : 1.0f;
    for (auto k = 0; k < 3; ++k)
    {
        if (!(known & kLbFluid3DSunKnown)) from.towards[k] = own[k], from.sun[k] = ownSun[k] * light.strength;
        if (!(known & kLbFluid3DAmbientKnown)) from.ambient[k] = ownAmbient[k] * around;
    }
    for (auto k = 0; k < 3; ++k)
    {
        if (!std::isfinite(from.towards[k]) || !std::isfinite(from.sun[k]) || !std::isfinite(from.ambient[k])) return false;
        from.sun[k] = std::max(from.sun[k], 0.0f);
        from.ambient[k] = std::max(from.ambient[k], 0.0f);
    }
    const auto length = std::sqrt(from.towards[0] * from.towards[0] + from.towards[1] * from.towards[1] + from.towards[2] * from.towards[2]);
    const auto shines = length > 1e-6f && std::max({from.sun[0], from.sun[1], from.sun[2]}) > 0;
    const auto towards = [&](int k) { return length > 1e-6f ? from.towards[k] / length : (k == 1 ? 1.0f : 0.0f); };
    if (!shines) from.sun[0] = from.sun[1] = from.sun[2] = 0;

    auto plan = Fluid3DLightPlan{};
    const auto cells = fluid3DLightCells(s);
    for (auto k = 0; k < 3; ++k) plan.cells[k] = cells[k];
    plan.embers = s.model == 1 && light.fireStrength > 0 ? 1u : 0u;
    const auto reach = light.fireReach * std::min({s.domainWidth, s.domainHeight, s.domainDepth});
    plan.grid[0] = {static_cast<float>(s.width), static_cast<float>(s.height), static_cast<float>(s.depth), 0};
    plan.grid[1] = {s.domainWidth, s.domainHeight, s.domainDepth, s.absorption};
    plan.grid[2] = {static_cast<float>(cells[0]), static_cast<float>(cells[1]), static_cast<float>(cells[2]), kLbFluid3DShadowSteps};
    plan.grid[3] = {towards(0), towards(1), towards(2), shines ? 1.0f : 0.0f};
    plan.grid[4] = {static_cast<float>(s.model), std::max(s.sourceTemperature, 0.001f), s.emission, 0};
    plan.grid[5] = {s.colorR, s.colorG, s.colorB, 0};
    plan.grid[6] = {reach, light.fireStrength, plan.embers ? kLbFluid3DFireLightSteps : 0.0f, 0};
    plan.draw[0] = {towards(0), towards(1), towards(2), light.through};
    plan.draw[1] = {from.sun[0], from.sun[1], from.sun[2], light.shadowStrength};
    plan.draw[2] = {from.ambient[0], from.ambient[1], from.ambient[2], 0};
    plan.draw[3] = {light.shadowR, light.shadowG, light.shadowB, 0};
    plan.draw[4] = {light.smokeR, light.smokeG, light.smokeB, 0};
    out = plan;
    return true;
}

}
