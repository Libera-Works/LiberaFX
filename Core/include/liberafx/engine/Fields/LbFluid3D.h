#pragma once

// Fluid 3D (docs/design/fluid-3d.md). Mirrors Converter/Gpu/Fluid3D/Fluid3DSettings.cs:
// settings validation, the per-substep pass plan, stepping and the constant/node layouts of
// the SDK module Core/Shared/Shaders/Fluid3D.

#include "liberafx/engine/Fields/LbFluid2D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace liberafx::gpu {

struct Fluid3DForceNode {
    std::uint32_t kind = 0; // Fluid2DForceKind values.
    float x = 0, y = 0, z = 0, strength = 1, frequency = 1;
    std::uint32_t seed = 0, octaves = 3;
    std::uint32_t inputA = 0, inputB = 0; // 1-based earlier node, 0 = none.
    float roughness = 0.5f, animationSpeed = 0;
    std::uint32_t eachPlay = 0; // as Fluid2DForceNode's
};

// The light on smoke and fire (docs/design/fluid-3d-light.md, LbFluid3DLight.h).
struct Fluid3DLight {
    std::uint32_t source = 0; // 0 not lit, 1 the scene's light, 2 its own light.
    std::uint32_t coarse = 0; // 1: the light grid has half the cells per axis.
    // Its own light, also used when the renderer gives no values: towards it, along the axes of the box.
    float directionX = 0.5f, directionY = 1, directionZ = -0.3f;
    float colorR = 1, colorG = 1, colorB = 1, strength = 1;
    float ambientR = 0.2f, ambientG = 0.24f, ambientB = 0.3f;
    float shadowStrength = 1;
    float shadowR = 0, shadowG = 0, shadowB = 0; // the part of the light that every shadow keeps.
    float through = 0.3f; // how much brighter smoke gets with the light behind it.
    float smokeR = 0.18f, smokeG = 0.17f, smokeB = 0.16f; // the smoke of a fire.
    float fireStrength = 3, fireReach = 0.4f; // reach: part of the shortest side of the box.
    std::uint32_t effectLights = 0; // 1: the lights of Light Renderers near it light it too (LbWorldLights.h).
};

struct Fluid3DSettings {
    std::uint32_t version = 1;
    std::uint32_t model = 0; // Smoke, Combustion, Water.
    std::uint32_t width = 64, height = 64, depth = 64;
    float domainWidth = 1, domainHeight = 1, domainDepth = 1;
    std::uint32_t pressureIterations = 30;
    float maximumStep = 1.0f / 60.0f;
    std::uint32_t maximumSubsteps = 4;
    float velocityDissipation = 0.1f, densityDissipation = 0.2f, buoyancy = 1, vorticity = 0;
    bool sourceEnabled = true;
    bool sourceSetsSpeed = true; // what is inside the source has its velocity; else it only pours
    float sourceX = 0.5f, sourceY = 0.12f, sourceZ = 0.5f, sourceRadius = 0.08f, sourceAmount = 10;
    float sourceVelocityX = 0, sourceVelocityY = 2, sourceVelocityZ = 0;
    float fuelBurnRate = 4, ignitionTemperature = 0.5f, heatYield = 2, coolingRate = 1, sourceTemperature = 1;
    float gravity = 9.81f, initialWaterLevel = 0.3f, maximumWaterSpeed = 4;
    float colorR = 1, colorG = 1, colorB = 1, colorA = 1;
    float absorption = 20;
    std::uint32_t marchSteps = 128;
    float emission = 1, foam = 1, publishThreshold = 0.1f;
    // 0 follows the camera's exposure, 1 looks the same at every exposure (docs/design/fluid-3d.md §5.3).
    float exposureCompensation = 0;
    std::uint32_t forceCount = 0;
    std::array<Fluid3DForceNode, 8> forces{};
    // The Field that pushes the fluid (docs/design/fluid-fields.md section 6): its index in the Field table, -1 for none.
    std::int32_t pushedBy = -1;
    std::uint32_t stepOrder = 0; // the fluids of an effect step by this number, so a fluid comes after those that push it.
    std::uint32_t inLoop = 0;    // 1: it pushes itself, also through others. It reads the grids of the frame before.
    Fluid3DLight light{};
    float sourceSeconds = 0; // the source stops after this time of the simulation; 0: never.
    // Smoke with the shape of a Field (docs/design/fluid-fill.md): the Field that fills it (-1 for none), the density where the Field is 1,
    // how much noise eats from the edge (0 to 1), and the size of the noise in metres.
    std::int32_t filledBy = -1;
    float fillAmount = 1, fillErosion = 0, fillErosionSize = 0.2f;
    std::uint32_t still = 0; // 1: it is only that shape. Nothing moves, and it is made again only when the shape changes.
    std::uint32_t instanceSeed = 0; // as Fluid2DSettings'
};

enum class Fluid3DField : std::int32_t {
    None = -1, Velocity, VelocityScratch, State, StateScratch, Divergence, Pressure, PressureScratch, Published
};
// Published holds two float4 per cell (field, then heat at offset cells); the others one.
inline constexpr std::int32_t kLbFluid3DFieldCount = 8;

enum class Fluid3DPass {
    Clear, InitializeWater, AdvectVelocity, ApplyForces, Divergence, Jacobi, ProjectVelocity, AdvectState, Publish, Output,
    // The kernel index: 10 is Collect (dispatched by the engines, never in a plan). See LbFluidField.h.
    FieldGrid = 11, FieldGridGpu,
    WaterSides, MoveWater, WaterNormal, SharpenWater, // water, in place of AdvectState (docs/design/fluid-water.md)
    Fill // never in a plan: the shape of a Field, before the first step (docs/design/fluid-fill.md)
};

struct Fluid3DDispatch {
    Fluid3DPass pass = Fluid3DPass::Clear;
    Fluid3DField read0 = Fluid3DField::None;
    Fluid3DField read1 = Fluid3DField::None;
    Fluid3DField write0 = Fluid3DField::None;
    Fluid3DField write1 = Fluid3DField::None;
};

struct Fluid3DPlan {
    std::array<Fluid3DDispatch, 144> passes{};
    std::uint32_t count = 0;
};

struct Fluid3DFrame {
    // 0: no time passes (a paused effect). A fluid that has started then runs no pass and asks for no read-back; one that is on its way
    // still arrives, and the points of "Spray of water" are taken away.
    std::uint32_t substeps = 0;
    float stepDelta = 0;
    double discardedDelta = 0;
};

// Module constants in declaration order (float4 each, then two column-major float4x4).
struct alignas(16) Fluid3DConstants {
    std::array<float, 4> grid{}, domain{}, motion{}, source{}, sourceVelocity{}, model{}, reaction{}, color{}, time{}, fill{};
    std::array<float, 16> domainToEffect{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::array<float, 16> effectToDomain{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};
static_assert(sizeof(Fluid3DConstants) == 72 * 4, "Fluid3D constants are 10 float4 and two float4x4.");

// The placement of the domain in effect space (column-major), as setFluid2DDomainToEffect. False: the box has no volume, as that of a
// fluid that grows from scale 0. It is simulated on, but no Field pushes it (the way back is all zeros), and the engines give none of its
// cells to World Fields; makeFluid3DDraw draws nothing of it, makeFluid3DEvents throws no spray.
inline auto setFluid3DDomainToEffect(Fluid3DConstants& constants, const std::array<float, 16>& domainToEffect) noexcept -> bool
{
    constants.domainToEffect = domainToEffect;
    constants.effectToDomain = {};
    const auto m = [&](std::size_t row, std::size_t column) { return static_cast<double>(domainToEffect[column * 4 + row]); };
    const auto cofactor = [&](std::size_t row, std::size_t column) {
        const auto r0 = (row + 1) % 3, r1 = (row + 2) % 3, c0 = (column + 1) % 3, c1 = (column + 2) % 3;
        return m(r0, c0) * m(r1, c1) - m(r0, c1) * m(r1, c0);
    };
    const auto determinant = m(0, 0) * cofactor(0, 0) + m(0, 1) * cofactor(0, 1) + m(0, 2) * cofactor(0, 2);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12) return false;
    for (std::size_t row = 0; row < 3; ++row)
    {
        auto offset = 0.0;
        for (std::size_t column = 0; column < 3; ++column)
        {
            const auto value = cofactor(column, row) / determinant;
            constants.effectToDomain[column * 4 + row] = static_cast<float>(value);
            offset -= value * m(column, 3);
        }
        constants.effectToDomain[12 + row] = static_cast<float>(offset);
    }
    constants.effectToDomain[15] = 1;
    return true;
}

// The 256 MiB owned-buffer budget at 144 bytes per cell (Fluid3DCompiler.MaximumCells).
inline constexpr std::uint32_t kLbFluid3DMaximumCells = 256u * 1024u * 1024u / 144u; // 1864135
inline constexpr std::uint32_t kLbFluid3DNodeVectors = 8 * 4;
using Fluid3DNodes = std::array<std::array<float, 4>, kLbFluid3DNodeVectors>;

inline auto fluid3DCellCount(const Fluid3DSettings& s) noexcept -> std::uint64_t
{
    return static_cast<std::uint64_t>(s.width) * s.height * s.depth;
}

inline auto validFluid3DLight(const Fluid3DLight& l) noexcept -> bool
{
    for (const auto part : {l.colorR, l.colorG, l.colorB, l.ambientR, l.ambientG, l.ambientB, l.shadowR, l.shadowG, l.shadowB, l.through,
             l.smokeR, l.smokeG, l.smokeB, l.fireReach})
        if (!(part >= 0 && part <= 1)) return false;
    for (const auto axis : {l.directionX, l.directionY, l.directionZ})
        if (!(axis >= -1000 && axis <= 1000)) return false;
    const auto length = std::fabs(l.directionX) + std::fabs(l.directionY) + std::fabs(l.directionZ);
    return l.source <= 2 && l.coarse <= 1 && l.effectLights <= 1 && length >= .001f && l.strength >= 0 && l.strength <= 100 && l.shadowStrength >= 0 &&
        l.shadowStrength <= 4 && l.fireStrength >= 0 && l.fireStrength <= 100;
}

inline auto validFluid3DSettings(const Fluid3DSettings& s) noexcept -> bool
{
    const auto range = [](float value, float minimum, float maximum) {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    };
    if (s.forceCount > s.forces.size()) return false;
    for (auto index = 0u; index < s.forceCount; ++index)
    {
        const auto& node = s.forces[index];
        if (node.kind > 11 || node.inputA > index || node.inputB > index || !range(node.x, -1000, 1000) ||
            !range(node.y, -1000, 1000) || !range(node.z, -1000, 1000) || !range(node.strength, 0, 100) ||
            !range(node.frequency, .001f, 1000) || node.seed > 16777215 || node.octaves < 1 || node.octaves > 8 ||
            !range(node.roughness, 0, 1) || !range(node.animationSpeed, -100, 100) || node.eachPlay > 1)
            return false;
    }
    if (s.pushedBy < -1 || s.pushedBy > 255 || s.stepOrder >= kLbFluidSteps || s.inLoop > 1) return false;
    if (s.filledBy < -1 || s.filledBy > 255 || s.still > 1 || (s.model != 0 && (s.filledBy >= 0 || s.still != 0))) return false;
    if (!range(s.fillAmount, 0, 1000) || !range(s.fillErosion, 0, 1) || !range(s.fillErosionSize, .001f, 10000)) return false;
    const auto size = [](std::uint32_t n) { return n >= 8 && n <= 256; };
    return s.version == 1 && s.model <= 2 && size(s.width) && size(s.height) && size(s.depth) &&
        fluid3DCellCount(s) <= kLbFluid3DMaximumCells &&
        s.pressureIterations >= 1 && s.pressureIterations <= 128 && s.maximumSubsteps >= 1 && s.maximumSubsteps <= 64 &&
        range(s.maximumStep, .0001f, .05f) && range(s.domainWidth, .001f, 10000) && range(s.domainHeight, .001f, 10000) &&
        range(s.domainDepth, .001f, 10000) && range(s.velocityDissipation, 0, 100) && range(s.densityDissipation, 0, 100) &&
        range(s.buoyancy, -100, 100) && range(s.vorticity, 0, 100) &&
        range(s.sourceX, 0, 1) && range(s.sourceY, 0, 1) && range(s.sourceZ, 0, 1) &&
        range(s.sourceRadius, .0001f, 10000) && range(s.sourceAmount, 0, 1000) &&
        range(s.sourceVelocityX, -1000, 1000) && range(s.sourceVelocityY, -1000, 1000) && range(s.sourceVelocityZ, -1000, 1000) &&
        range(s.fuelBurnRate, 0, 100) && range(s.ignitionTemperature, .001f, 100) && range(s.heatYield, 0, 100) &&
        range(s.coolingRate, 0, 100) && range(s.sourceTemperature, 0, 100) &&
        range(s.gravity, .001f, 100) && range(s.initialWaterLevel, 0, 1) && range(s.maximumWaterSpeed, .001f, 1000) &&
        range(s.colorR, 0, 1) && range(s.colorG, 0, 1) && range(s.colorB, 0, 1) && range(s.colorA, 0, 1) &&
        range(s.absorption, 0, 10000) && s.marchSteps >= 8 && s.marchSteps <= 512 && range(s.emission, 0, 100) &&
        range(s.foam, 0, 10) && range(s.publishThreshold, 0, 1000) &&
        range(s.exposureCompensation, 0, 1) && validFluid3DLight(s.light) &&
        range(s.sourceSeconds, 0, 10000);
}

inline auto makeFluid3DPlan(const Fluid3DSettings& settings, Fluid3DPlan& out) noexcept -> bool
{
    if (!validFluid3DSettings(settings)) return false;
    auto plan = Fluid3DPlan{};
    using Field = Fluid3DField;
    using Pass = Fluid3DPass;
    const auto add = [&](Pass pass, Field read0 = Field::None, Field read1 = Field::None,
                         Field write0 = Field::None, Field write1 = Field::None) {
        plan.passes[plan.count++] = {pass, read0, read1, write0, write1};
    };
    const auto water = settings.model == 2;
    add(Pass::AdvectVelocity, Field::Velocity, Field::None, Field::VelocityScratch);
    add(Pass::ApplyForces, Field::VelocityScratch, Field::State, Field::Velocity);
    add(Pass::Divergence, Field::Velocity, Field::State, Field::Divergence);
    if (!water) add(Pass::Clear, Field::None, Field::None, Field::Pressure);
    auto pressure = Field::Pressure;
    auto scratch = Field::PressureScratch;
    // Water warm-starts from Pressure, so its count is rounded up to end there.
    const auto iterations = water ? (settings.pressureIterations + 1) & ~1u : settings.pressureIterations;
    for (auto index = std::uint32_t{0}; index < iterations; ++index)
    {
        add(Pass::Jacobi, pressure, Field::Divergence, scratch);
        std::swap(pressure, scratch);
    }
    add(Pass::ProjectVelocity, Field::Velocity, pressure, Field::VelocityScratch);
    if (water)
    {
        add(Pass::WaterSides, Field::Velocity, pressure, Field::Divergence);
        add(Pass::MoveWater, Field::State, Field::Divergence, Field::StateScratch);
        add(Pass::WaterNormal, Field::StateScratch, Field::None, Field::State);
        add(Pass::SharpenWater, Field::State, Field::Divergence, Field::StateScratch);
    }
    else add(Pass::AdvectState, Field::State, Field::VelocityScratch, Field::StateScratch);
    add(Pass::Publish, Field::VelocityScratch, Field::StateScratch, Field::Velocity, Field::State);
    add(Pass::Output, Field::Velocity, Field::State, Field::Published);
    out = plan;
    return true;
}

inline auto maximumStableFluid3DStep(const Fluid3DSettings& s) noexcept -> double
{
    auto step = static_cast<double>(s.maximumStep);
    if (s.model != 2) return step;
    return std::min(step, 0.4 / (s.maximumWaterSpeed * (s.width / static_cast<double>(s.domainWidth) +
        s.height / static_cast<double>(s.domainHeight) + s.depth / static_cast<double>(s.domainDepth))));
}

// #477: water takes the step above while the frame's budget lasts. A longer frame takes longer steps instead of losing time, up to
// the one in which the fastest water crosses one cell. The transport looks back along the flow, so it stays stable.
inline auto longestFluid3DStep(const Fluid3DSettings& s) noexcept -> double
{
    const auto step = maximumStableFluid3DStep(s);
    if (s.model != 2) return step;
    const auto cells = std::max({s.width / static_cast<double>(s.domainWidth), s.height / static_cast<double>(s.domainHeight),
        s.depth / static_cast<double>(s.domainDepth)});
    return std::min(static_cast<double>(s.maximumStep), std::max(step, 1 / (s.maximumWaterSpeed * cells)));
}

// #144 stage 5: frame deltas are differences of tick-grid times, so one equal to the maximum step can come out a tick
// (about 1.4 ns) above it; a relative excess below this does not add a substep.
inline constexpr double kLbFluid3DStepTolerance = 1e-6;

inline auto makeFluid3DFrame(const Fluid3DSettings& settings, double delta, Fluid3DFrame& out) noexcept -> bool
{
    if (!validFluid3DSettings(settings) || !std::isfinite(delta) || delta < 0) return false;
    auto frame = Fluid3DFrame{};
    if (delta > 0)
    {
        const auto step = maximumStableFluid3DStep(settings);
        const auto duration = std::min(delta, longestFluid3DStep(settings) * settings.maximumSubsteps);
        frame.substeps = static_cast<std::uint32_t>(std::clamp(std::ceil(duration / step - kLbFluid3DStepTolerance), 1.0,
            static_cast<double>(settings.maximumSubsteps)));
        frame.stepDelta = static_cast<float>(duration / frame.substeps);
        frame.discardedDelta = delta - duration;
    }
    out = frame;
    return true;
}

// Whether the source runs in the step that starts at `time`; the tolerance keeps a stop on a step's start from adding one.
inline auto fluid3DSourceRuns(const Fluid3DSettings& s, double time) noexcept -> bool
{
    return s.sourceEnabled && (s.sourceSeconds <= 0 || time < s.sourceSeconds - 1e-5);
}

inline auto makeFluid3DConstants(const Fluid3DSettings& s, float delta, double time = 0) noexcept -> Fluid3DConstants
{
    auto c = Fluid3DConstants{};
    c.grid = {static_cast<float>(s.width), static_cast<float>(s.height), static_cast<float>(s.depth), delta};
    c.domain = {s.domainWidth, s.domainHeight, s.domainDepth, s.vorticity};
    c.motion = {s.velocityDissipation, s.densityDissipation, s.buoyancy, fluid3DSourceRuns(s, time) ? s.sourceSetsSpeed ? 1.0f : 2.0f : 0.0f};
    c.source = {s.sourceX, s.sourceY, s.sourceZ, s.sourceRadius};
    c.sourceVelocity = {s.sourceVelocityX, s.sourceVelocityY, s.sourceVelocityZ, s.sourceAmount};
    c.model = {static_cast<float>(s.model), s.gravity, s.initialWaterLevel, s.sourceTemperature};
    c.reaction = {s.fuelBurnRate, s.ignitionTemperature, s.heatYield, s.coolingRate};
    c.color = {s.colorR, s.colorG, s.colorB, s.colorA};
    c.time = {static_cast<float>(std::fmod(std::max(time, 0.0), 4096.0)), static_cast<float>(s.forceCount),
        static_cast<float>(s.pushedBy + 1), s.maximumWaterSpeed};
    c.fill = {static_cast<float>(s.filledBy + 1), s.fillAmount, s.fillErosion, s.fillErosionSize};
    return c;
}

inline auto makeFluid3DNodes(const Fluid3DSettings& s) noexcept -> Fluid3DNodes
{
    auto nodes = Fluid3DNodes{};
    const auto count = std::min<std::uint32_t>(s.forceCount, 8);
    for (auto index = 0u; index < count; ++index)
    {
        const auto& node = s.forces[index];
        auto output = node.kind < 3 || node.kind >= 7;
        for (auto other = 0u; other < count; ++other)
            if (s.forces[other].inputA == index + 1 || s.forces[other].inputB == index + 1) output = false;
        nodes[index * 4] = {static_cast<float>(node.kind), node.x, node.y, node.z};
        nodes[index * 4 + 1] = {node.frequency, static_cast<float>(fluidNoiseSeed(node, s.instanceSeed)), static_cast<float>(node.octaves), node.roughness};
        nodes[index * 4 + 2] = {node.animationSpeed, static_cast<float>(node.inputA), static_cast<float>(node.inputB), output ? 1.0f : 0.0f};
        nodes[index * 4 + 3] = {node.strength, 0, 0, 0};
    }
    return nodes;
}

}
