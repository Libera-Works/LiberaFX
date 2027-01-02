#pragma once

#include "liberafx/engine/Math/LbSeeds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace liberafx::gpu {

struct Fluid2DForceNode {
    std::uint32_t kind = 0;
    float x = 0, y = 0, strength = 1, frequency = 1;
    std::uint32_t seed = 0, octaves = 3;
    std::uint32_t inputA = 0, inputB = 0;
    float roughness = 0.5f, animationSpeed = 0;
    std::uint32_t eachPlay = 0; // 1, for a noise: seed is added to the seed of the effect instance (docs/design/game-seed.md)
};

// What the noise of a force starts from. The shaders hold it in a float, so it has 24 bits.
template <typename Node>
constexpr auto fluidNoiseSeed(const Node& node, std::uint32_t instanceSeed) noexcept -> std::uint32_t
{
    return node.eachPlay == 0 ? node.seed : (node.seed + math::domainSeed(instanceSeed, math::kLbFluidDomain)) & 0xffffffu;
}

// The fluids of an effect have at most this many steps one after the other (stepOrder).
inline constexpr std::uint32_t kLbFluidSteps = 256;

struct Fluid2DSettings {
    std::uint32_t version = 1;
    std::uint32_t width = 128;
    std::uint32_t height = 128;
    float domainWidth = 1;
    float domainHeight = 1;
    std::uint32_t pressureIterations = 40;
    float maximumStep = 1.0f / 60.0f;
    std::uint32_t maximumSubsteps = 4;
    float velocityDissipation = 0.1f;
    float densityDissipation = 0.2f;
    bool sourceEnabled = true;
    bool sourceSetsSpeed = true; // what is inside the source has its velocity; else it only pours
    float sourceX = 0.5f;
    float sourceY = 0.12f;
    float sourceRadius = 0.08f;
    float sourceDensity = 10;
    float sourceVelocityX = 0;
    float sourceVelocityY = 0.5f;
    float buoyancy = 1;
    float vorticity = 0;
    std::uint32_t model = 0; // Smoke, FreeSurface, ShallowWater, Combustion, FlowMap (no simulation: a texture is the velocity, #455).
    float gravity = 9.81f;
    float initialWaterDepth = 0.25f;
    float maximumWaterSpeed = 4;
    float fuelBurnRate = 4;
    float ignitionTemperature = 0.5f;
    float heatYield = 2;
    float coolingRate = 1;
    float sourceTemperature = 1;
    std::uint32_t forceCount = 0;
    std::array<Fluid2DForceNode, 8> forces{};
    // The Field that pushes the fluid (docs/design/fluid-fields.md section 6): its index in the Field table, -1 for none.
    std::int32_t pushedBy = -1;
    std::uint32_t stepOrder = 0; // the fluids of an effect step by this number, so a fluid comes after those that push it.
    std::uint32_t inLoop = 0;    // 1: it pushes itself, also through others. It reads the grids of the frame before.
    float colorR = 1;
    float colorG = 1;
    float colorB = 1;
    float colorA = 1;
    // 0 follows the camera's exposure, 1 looks the same at every exposure (docs/design/fluid-3d.md §5.3).
    float exposureCompensation = 0;
    // How thick the fluid is for those who read it as a Field, across its plane in domain metres; 0: at any distance (#455).
    float fieldDepth = 0;
    // The source pours on a ring with this radius (metres), sourceRadius to both sides of it; 0: in a circle.
    float sourceRing = 0;
    // The drain takes drainStrength of the fluid in its middle away in a second, and the flow runs there; 0: none.
    float drainX = 0.5f, drainY = 0.5f, drainRadius = 0.1f, drainStrength = 0;
    std::uint32_t instanceSeed = 0; // of the effect instance; the engine fills it in once, before the first step. For eachPlay.
};

enum class Fluid2DField : std::int32_t {
    None = -1, Velocity, VelocityScratch, Dye, DyeScratch, Divergence, Pressure, PressureScratch
};
enum class Fluid2DPass {
    Clear, AdvectVelocity, ApplyForces, Divergence, Jacobi, ProjectVelocity, AdvectDye, Publish, RenderDye,
    InitializeWater, ShallowWater, RenderFields, RenderColor,
    FieldGrid, // after a frame's steps while a Fluid Field reads it on the CPU (LbFluidField.h)
    FieldGridGpu, // and on the GPU
    FlowMap, // model 4: the texture into the velocity
    MoveWater, WaterNormal, SharpenWater // model 1, in place of AdvectDye (docs/design/fluid-water.md)
};
struct Fluid2DDispatch {
    Fluid2DPass pass = Fluid2DPass::Clear;
    Fluid2DField read0 = Fluid2DField::None;
    Fluid2DField read1 = Fluid2DField::None;
    Fluid2DField write0 = Fluid2DField::None;
    Fluid2DField write1 = Fluid2DField::None;
};
struct Fluid2DPlan {
    std::array<Fluid2DDispatch, 144> passes{};
    std::uint32_t count = 0;
};
struct Fluid2DFrame {
    std::uint32_t substeps = 0;
    float stepDelta = 0;
    double discardedDelta = 0;
};
struct alignas(16) Fluid2DUniforms {
    std::array<float, 4> grid{};
    std::array<float, 4> domain{};
    std::array<float, 4> source{};
    std::array<float, 4> force{};
    std::array<float, 4> color{};
    std::array<float, 4> model{};
    std::array<float, 4> reaction{};
    std::array<std::array<float, 4>, 25> forceNodes{};
    // [0..2] domain metres to effect rows, [3..4] effect axes to domain axes rows. forceNodes[0][2] is the Field that
    // pushes the fluid, plus 1 (0: none).
    std::array<std::array<float, 4>, 5> placement{};
    std::array<float, 4> drain{};
    std::uint32_t worldFieldWordCount = 0;
    float sourceRing = 0;
    std::uint32_t padding[2]{};
};
static_assert(sizeof(Fluid2DUniforms) == 624, "Fluid uniforms: 32 float4 model slots, five placement float4, the drain, the word count and the ring.");

// Rows of the Fluid 2D domain (centred metres, z = 0) to effect space, from a column-major
// 4x4 domain-to-effect matrix; the inverse linear rows map effect forces to domain axes.
inline auto setFluid2DDomainToEffect(Fluid2DUniforms& uniforms, const double (&domainToEffect)[16]) noexcept -> bool
{
    const auto m = [&](int row, int column) { return domainToEffect[column * 4 + row]; };
    for (auto row = 0; row < 3; ++row)
        uniforms.placement[row] = {static_cast<float>(m(row, 0)), static_cast<float>(m(row, 1)),
            static_cast<float>(m(row, 2)), static_cast<float>(m(row, 3))};
    const double a = m(0, 0), b = m(0, 1), c = m(0, 2), d = m(1, 0), e = m(1, 1), f = m(1, 2), g = m(2, 0), h = m(2, 1), i = m(2, 2);
    const auto det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!std::isfinite(det) || std::abs(det) < 1e-12)
    {
        uniforms.placement[3] = uniforms.placement[4] = {0, 0, 0, 0};
        return false;
    }
    uniforms.placement[3] = {static_cast<float>((e * i - f * h) / det), static_cast<float>((c * h - b * i) / det),
        static_cast<float>((b * f - c * e) / det), 0};
    uniforms.placement[4] = {static_cast<float>((f * g - d * i) / det), static_cast<float>((a * i - c * g) / det),
        static_cast<float>((c * d - a * f) / det), 0};
    return true;
}

inline auto validFluid2DSettings(const Fluid2DSettings& settings) noexcept -> bool
{
    const auto range = [](float value, float minimum, float maximum) {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    };
    if (settings.forceCount > settings.forces.size())
    {
        return false;
    }
    if (settings.pushedBy < -1 || settings.pushedBy > 255 || settings.stepOrder >= kLbFluidSteps || settings.inLoop > 1) return false;
    for (auto index = 0u; index < settings.forceCount; ++index)
    {
        const auto& node = settings.forces[index];
        if (node.kind > 11 || node.inputA > index || node.inputB > index || !range(node.x, -1000, 1000) || !range(node.y, -1000, 1000) ||
            !range(node.strength, 0, 100) || !range(node.frequency, .001f, 1000) || node.seed > 16777215 ||
            node.octaves < 1 || node.octaves > 8 || !range(node.roughness, 0, 1) || !range(node.animationSpeed, -100, 100) || node.eachPlay > 1)
        {
            return false;
        }
    }
    return settings.version == 1 && settings.width >= 8 && settings.width <= 1024 &&
        settings.height >= 8 && settings.height <= 1024 &&
        settings.pressureIterations >= 1 && settings.pressureIterations <= 128 &&
        settings.maximumSubsteps >= 1 && settings.maximumSubsteps <= 64 && settings.model <= 4 &&
        range(settings.gravity, 0.001f, 100) && range(settings.initialWaterDepth, 0.0001f, 1000) &&
        range(settings.maximumWaterSpeed, 0.001f, 1000) && range(settings.fuelBurnRate, 0, 100) &&
        range(settings.ignitionTemperature, 0.001f, 100) && range(settings.heatYield, 0, 100) &&
        range(settings.coolingRate, 0, 100) && range(settings.sourceTemperature, 0, 100) &&
        range(settings.maximumStep, 0.0001f, 0.05f) &&
        range(settings.domainWidth, 0.001f, 10000) && range(settings.domainHeight, 0.001f, 10000) &&
        range(settings.velocityDissipation, 0, 100) && range(settings.densityDissipation, 0, 100) &&
        range(settings.sourceX, 0, 1) && range(settings.sourceY, 0, 1) &&
        range(settings.sourceRadius, 0.0001f, 10000) && range(settings.sourceDensity, 0, 1000) &&
        range(settings.sourceVelocityX, -1000, 1000) && range(settings.sourceVelocityY, -1000, 1000) &&
        range(settings.buoyancy, -100, 100) && range(settings.vorticity, 0, 100) && range(settings.colorR, 0, 1) &&
        range(settings.colorG, 0, 1) && range(settings.colorB, 0, 1) && range(settings.colorA, 0, 1) &&
        range(settings.exposureCompensation, 0, 1) && range(settings.fieldDepth, 0, 10000) &&
        range(settings.sourceRing, 0, 10000) && range(settings.drainX, 0, 1) && range(settings.drainY, 0, 1) &&
        range(settings.drainRadius, 0.0001f, 10000) && range(settings.drainStrength, 0, 100);
}

inline auto makeFluid2DPlan(const Fluid2DSettings& settings, Fluid2DPlan& out) noexcept -> bool
{
    if (!validFluid2DSettings(settings))
    {
        return false;
    }
    auto plan = Fluid2DPlan{};
    using Field = Fluid2DField;
    using Pass = Fluid2DPass;
    const auto add = [&](Pass pass, Field read0 = Field::None, Field read1 = Field::None,
                         Field write0 = Field::None, Field write1 = Field::None) {
        plan.passes[plan.count++] = {pass, read0, read1, write0, write1};
    };
    if (settings.model == 4)
    {
        add(Pass::FlowMap, Field::None, Field::None, Field::Velocity, Field::Dye);
        out = plan;
        return true;
    }
    if (settings.model == 2)
    {
        add(Pass::ShallowWater, Field::Dye, Field::None, Field::DyeScratch);
        add(Pass::Publish, Field::DyeScratch, Field::DyeScratch, Field::Velocity, Field::Dye);
        add(Pass::RenderDye, Field::Dye);
        add(Pass::RenderFields, Field::Velocity, Field::Dye);
        add(Pass::RenderColor, Field::Dye);
        out = plan;
        return true;
    }
    add(Pass::AdvectVelocity, Field::Velocity, Field::None, Field::VelocityScratch);
    add(Pass::ApplyForces, Field::VelocityScratch, Field::Dye, Field::Velocity);
    add(Pass::Divergence, Field::Velocity, Field::Dye, Field::Divergence);
    if (settings.model != 1)
    {
        add(Pass::Clear, Field::None, Field::None, Field::Pressure);
    }
    auto pressure = Field::Pressure;
    auto scratch = Field::PressureScratch;
    for (auto index = std::uint32_t{0}; index < settings.pressureIterations; index++)
    {
        add(Pass::Jacobi, pressure, Field::Divergence, scratch);
        std::swap(pressure, scratch);
    }
    add(Pass::ProjectVelocity, Field::Velocity, pressure, Field::VelocityScratch);
    if (settings.model == 1)
    {
        add(Pass::MoveWater, Field::Dye, Field::VelocityScratch, Field::DyeScratch);
        add(Pass::WaterNormal, Field::DyeScratch, Field::VelocityScratch, Field::Dye);
        add(Pass::SharpenWater, Field::Dye, Field::None, Field::DyeScratch);
    }
    else add(Pass::AdvectDye, Field::Dye, Field::VelocityScratch, Field::DyeScratch);
    add(Pass::Publish, Field::VelocityScratch, Field::DyeScratch, Field::Velocity, Field::Dye);
    add(Pass::RenderDye, Field::Dye);
    add(Pass::RenderFields, Field::Velocity, Field::Dye);
    add(Pass::RenderColor, Field::Dye);
    out = plan;
    return true;
}

inline auto maximumStableFluid2DStep(const Fluid2DSettings& settings) noexcept -> double
{
    auto step = static_cast<double>(settings.maximumStep);
    if (settings.model != 1 && settings.model != 2)
    {
        return step;
    }
    auto speed = static_cast<double>(settings.maximumWaterSpeed);
    if (settings.model == 2)
    {
        speed += std::sqrt(static_cast<double>(settings.gravity) * settings.initialWaterDepth * 16);
    }
    return std::min(step, 0.4 / (speed * (settings.width / static_cast<double>(settings.domainWidth) +
        settings.height / static_cast<double>(settings.domainHeight))));
}

// Water takes the step above while the frame's budget lasts. A longer frame takes longer steps instead of losing time, up to the
// limit of its transport. Side-view water moves amounts through the sides of the cells: no cell may send out more than it has in one
// step, and the fastest water leaves a cell soonest along its diagonal. Shallow water adds waves to that: twice the step above is
// 0.8 of what its scheme allows.
inline auto longestFluid2DStep(const Fluid2DSettings& settings) noexcept -> double
{
    const auto step = maximumStableFluid2DStep(settings);
    if (settings.model != 1 && settings.model != 2) return step;
    const auto longest = settings.model == 2 ? step * 2 : 1 / (settings.maximumWaterSpeed *
        std::hypot(settings.width / static_cast<double>(settings.domainWidth), settings.height / static_cast<double>(settings.domainHeight)));
    return std::min(static_cast<double>(settings.maximumStep), std::max(step, longest));
}

// #144 stage 5: frame deltas are differences of tick-grid times, so one equal to the maximum step can come out a tick
// (about 1.4 ns) above it; a relative excess below this does not add a substep.
inline constexpr double kLbFluid2DStepTolerance = 1e-6;

inline auto makeFluid2DFrame(const Fluid2DSettings& settings, double delta, Fluid2DFrame& out) noexcept -> bool
{
    if (!validFluid2DSettings(settings) || !std::isfinite(delta) || delta < 0)
    {
        return false;
    }
    auto frame = Fluid2DFrame{};
    if (delta > 0)
    {
        const auto step = maximumStableFluid2DStep(settings);
        const auto duration = std::min(delta, longestFluid2DStep(settings) * settings.maximumSubsteps);
        frame.substeps = static_cast<std::uint32_t>(std::clamp(std::ceil(duration / step - kLbFluid2DStepTolerance),
            1.0, static_cast<double>(settings.maximumSubsteps)));
        frame.stepDelta = static_cast<float>(duration / frame.substeps);
        frame.discardedDelta = delta - duration;
    }
    out = frame;
    return true;
}

inline auto makeFluid2DUniforms(const Fluid2DSettings& settings, float delta, double time = 0) noexcept -> Fluid2DUniforms
{
    auto uniforms = Fluid2DUniforms{
        {static_cast<float>(settings.width), static_cast<float>(settings.height), delta, settings.vorticity},
        {settings.domainWidth, settings.domainHeight, settings.velocityDissipation, settings.densityDissipation},
        {settings.sourceX, settings.sourceY, settings.sourceRadius, settings.sourceDensity},
        {settings.sourceVelocityX, settings.sourceVelocityY, settings.buoyancy, settings.sourceEnabled ? settings.sourceSetsSpeed ? 1.0f : 2.0f : 0.0f},
        {settings.colorR, settings.colorG, settings.colorB, settings.colorA},
        {static_cast<float>(settings.model), settings.gravity, settings.initialWaterDepth,
            settings.model == 3 ? settings.sourceTemperature : settings.maximumWaterSpeed},
        {settings.fuelBurnRate, settings.ignitionTemperature, settings.heatYield, settings.coolingRate}
    };
    if (settings.model == 4) uniforms.reaction = {}; // its x turns the picture (Fluid2D.lsl)
    uniforms.forceNodes[0] = {static_cast<float>(settings.forceCount), static_cast<float>(std::fmod(time, 4096)),
        static_cast<float>(settings.pushedBy + 1), 0};
    uniforms.drain = {settings.drainX, settings.drainY, settings.drainRadius, settings.drainStrength};
    uniforms.sourceRing = settings.sourceRing;
    // Identity until the engine sets the domain placement (setFluid2DDomainToEffect).
    uniforms.placement[0] = {1, 0, 0, 0};
    uniforms.placement[1] = {0, 1, 0, 0};
    uniforms.placement[2] = {0, 0, 1, 0};
    uniforms.placement[3] = {1, 0, 0, 0};
    uniforms.placement[4] = {0, 1, 0, 0};
    for (auto index = 0u; index < std::min<std::uint32_t>(settings.forceCount, 8); ++index)
    {
        const auto& node = settings.forces[index];
        uniforms.forceNodes[1 + index * 3] = {static_cast<float>(node.kind), node.x, node.y, node.strength};
        uniforms.forceNodes[2 + index * 3] = {node.frequency, static_cast<float>(fluidNoiseSeed(node, settings.instanceSeed)), static_cast<float>(node.octaves), node.roughness};
        auto output = node.kind < 3 || node.kind >= 7;
        for (auto other = 0u; other < settings.forceCount; ++other)
        {
            if (settings.forces[other].inputA == index + 1 || settings.forces[other].inputB == index + 1)
            {
                output = false;
            }
        }
        uniforms.forceNodes[3 + index * 3] = {node.animationSpeed, static_cast<float>(node.inputA),
            static_cast<float>(node.inputB), output ? 1.0f : 0.0f};
    }
    return uniforms;
}

}
