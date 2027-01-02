#pragma once

// How a Fluid 3D is lit (docs/design/fluid-3d-light.md, #349): the size of its light grid and the constants of the SDK modules
// fluid-3d-light (the grid) and fluid-3d-volume-lit (the draw). An engine only finds the scene's light and says where
// the box stands; the numbers, and whether the grid must be made again, are answered here.

#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Renderer/LbBoxLights.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace liberafx::gpu {

// The light of the engine's scene, once per frame. Colours are linear: what a white matte surface that faces the light shows.
inline constexpr std::uint32_t kLbFluid3DSunKnown = 1, kLbFluid3DAmbientKnown = 2;
struct Fluid3DSceneLight {
    std::uint32_t known = 0;         // kLbFluid3DSunKnown | kLbFluid3DAmbientKnown; what is not known comes from the fluid's own light
    float towards[3] = {0, 1, 0};    // to the light, any length: along the world's axes for updateFluid3DLight, the box's for makeFluid3DLight
    float sun[3] = {0, 0, 0};        // 0 0 0: the scene has no directional light
    float ambient[3] = {0, 0, 0};    // the light from all around
};

struct Fluid3DLightPlan {
    std::uint32_t version = 0;          // of the grid: another number when it must be made again; 0: never given out
    std::uint32_t cells[3] = {0, 0, 0}; // texels of LightGrid (and Embers), RGBA16F
    std::uint32_t embers = 0;           // 1: dispatch the Embers kernel before Light; 0: bind a stand-in as Embers
    std::uint32_t lights = 0;           // lights of Light Renderers that reach it, at most kLbBoxLights; 0: the module without them runs
    // fluid-3d-light: Grid, Domain, LightCells, LightDirection, Look, FireColor, Glow. fluid-3d-light-points has after them
    // Place0 .. Place3 (xyz metres in the box, w radius) and Color0 .. Color3 (rgb at one metre).
    std::array<std::array<float, 4>, 7> grid{};
    std::array<std::array<float, 4>, 2 * draw::kLbBoxLights> points{};
    // What fluid-3d-volume-lit has after the constants of fluid-3d-volume: SunDirection, Sun, Ambient, ShadowColor, SmokeColor.
    std::array<std::array<float, 4>, 5> draw{};
};
static_assert(sizeof(Fluid3DLightPlan) == 24 + 20 * 16 && offsetof(Fluid3DLightPlan, points) == offsetof(Fluid3DLightPlan, grid) + 7 * 16, "The light plan has no padding.");

inline constexpr std::uint32_t kLbFluid3DLightAxis = 64, kLbFluid3DLightCells = 32768;
inline constexpr float kLbFluid3DShadowSteps = 32, kLbFluid3DFireLightSteps = 6;

// Water keeps its own look.
inline auto fluid3DLit(const Fluid3DSettings& s) noexcept -> bool { return s.light.source != 0 && s.model != 2; }

inline auto fluid3DWantsSceneLight(const Fluid3DSettings& s) noexcept -> bool { return fluid3DLit(s) && s.light.source == 1; }

// Whether the engine asks for the lights of Light Renderers (draw::BoxLightSelection); one that does not costs nothing.
inline auto fluid3DWantsEffectLights(const Fluid3DSettings& s) noexcept -> bool { return fluid3DLit(s) && s.light.effectLights != 0; }

// Whether the fire of this fluid lights its smoke by itself.
inline auto fluid3DLightsItself(const Fluid3DSettings& s) noexcept -> bool { return fluid3DLit(s) && s.model == 1 && s.light.fireStrength > 0; }

// For draw::BoxLightSelection: a fire leaves out the Light Renderers of its own play, which stand for the same light; else 0, nothing.
inline auto fluid3DLeavesOut(const Fluid3DSettings& s, std::uint64_t play) noexcept -> std::uint64_t { return fluid3DLightsItself(s) ? play : 0; }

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
    plan.embers = fluid3DLightsItself(s) ? 1u : 0u;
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

// The light of a fluid for this frame; `plan` is the fluid's own and holds what the last call answered. A grid stays good while
// plan.version is the one it was made from and the smoke has not moved. boxToWorld: 4 x 4, row-major, column vectors.
// lights: of this box, when fluid3DWantsEffectLights; null: none.
// False: this fluid is not lit (an empty plan), or a value is no number or the box is flat (the plan stays as it was).
inline auto updateFluid3DLight(const Fluid3DSettings& s, const Fluid3DSceneLight& scene, const double* boxToWorld, Fluid3DLightPlan& plan,
    const draw::BoxLights* lights = nullptr) noexcept -> bool
{
    if (!fluid3DLit(s))
    {
        if (plan.version != 0) plan = {};
        return false;
    }
    auto from = scene;
    if (s.light.source == 1 && scene.known & kLbFluid3DSunKnown)
    {
        const auto* m = boxToWorld;
        const auto cofactor = [&](int row, int column) {
            const auto r1 = (row + 1) % 3, r2 = (row + 2) % 3, c1 = (column + 1) % 3, c2 = (column + 2) % 3;
            return m[r1 * 4 + c1] * m[r2 * 4 + c2] - m[r1 * 4 + c2] * m[r2 * 4 + c1];
        };
        const auto determinant = m[0] * cofactor(0, 0) + m[1] * cofactor(0, 1) + m[2] * cofactor(0, 2);
        if (!std::isfinite(determinant) || determinant == 0) return false;
        for (auto k = 0; k < 3; ++k)
            from.towards[k] = static_cast<float>((cofactor(0, k) * scene.towards[0] + cofactor(1, k) * scene.towards[1] + cofactor(2, k) * scene.towards[2]) / determinant);
    }
    auto next = Fluid3DLightPlan{};
    if (!makeFluid3DLight(s, from, next)) return false;
    if (lights && fluid3DWantsEffectLights(s))
    {
        next.lights = std::min(lights->count, draw::kLbBoxLights);
        for (auto index = std::size_t{}; index < next.lights; ++index)
        {
            for (auto lane = std::size_t{}; lane < 4; ++lane)
                if (!std::isfinite(lights->places[index][lane]) || !std::isfinite(lights->colors[index][lane])) return false;
            next.points[index] = lights->places[index];
            next.points[draw::kLbBoxLights + index] = lights->colors[index];
        }
    }
    const auto same = plan.version != 0 && next.grid == plan.grid && next.points == plan.points && next.embers == plan.embers && std::equal(next.cells, next.cells + 3, plan.cells);
    next.version = same ? plan.version : std::max(plan.version + 1, 1u);
    plan = next;
    return true;
}

}
