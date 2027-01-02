#pragma once

// Fluid 2D on the CPU, without an engine: Fluid2D.lsl, the shader's own text as C++ (Fluid2DReference.cmake), run by the plan and with the
// constants of the header that the engines use. For tests. One fluid at a time: the resources are globals, as in a shader.

#include "../Math/LbFloatPolicy.h"
#include "LbKernelDispatch.h"
#include "LbLslCpp.h"
#include "liberafx/engine/Fields/LbFluid2D.h"

#include <array>
#include <cstddef>
#include <vector>

// The parts of the shader language that LbLslCpp.h does not have and only this shader uses.
namespace liberafx::gpu_reference::fluid2d_simulation
{
inline int2 operator-(const int2& a, const int2& b) { return {a.x - b.x, a.y - b.y}; }
inline int2 operator*(const int2& a, int s) { return {a.x * s, a.y * s}; }
inline int2 operator/(const int2& a, int s) { return {a.x / s, a.y / s}; }
inline int2 clamp(const int2& v, const int2& lo, const int2& hi) { return {gpu_reference::clamp(v.x, lo.x, hi.x), gpu_reference::clamp(v.y, lo.y, hi.y)}; }
inline float2 clamp(const float2& v, float lo, float hi) { return {gpu_reference::clamp(v.x, lo, hi), gpu_reference::clamp(v.y, lo, hi)}; }
inline float3 clamp(const float3& v, const float3& lo, const float3& hi)
{
    return {gpu_reference::clamp(v.x, lo.x, hi.x), gpu_reference::clamp(v.y, lo.y, hi.y), gpu_reference::clamp(v.z, lo.z, hi.z)};
}
inline float3 max(const float3& a, const float3& b)
{
    return {gpu_reference::max(a.x, b.x), gpu_reference::max(a.y, b.y), gpu_reference::max(a.z, b.z)};
}
inline float2 operator/(float s, const float2& a) { return {s / a.x, s / a.y}; }
inline float2& operator*=(float2& a, float s) { return a = a * s; }
inline auto operator+=(float2Ref&& a, const float2& b) -> void { a = static_cast<float2>(a) + b; }
inline auto operator*=(float2Ref&& a, float s) -> void { a = static_cast<float2>(a) * s; }
inline auto operator/=(float3Ref&& a, float s) -> void { a = static_cast<float3>(a) / s; }
using gpu_reference::clamp;
using gpu_reference::max;
using gpu_reference::operator*;
using gpu_reference::operator/;
using gpu_reference::operator+=;
using gpu_reference::operator*=;

using Cells = std::vector<float4>;

struct Picture final
{
    Cells texels;
    int width = 0;
};

struct Buffers final
{
    float4 Grid, Domain, Source, Force, Color, Model, Reaction;
    std::array<float4, 25> ForceNodes;
    std::array<float4, 5> Placement;
    float4 Drain;
    uint WorldFieldWordCount = 0;
    float SourceRing = 0;
    float4* Read0 = nullptr;
    float4* Read1 = nullptr;
    float4* Write0 = nullptr;
    float4* Write1 = nullptr;
    Picture Output;
};
inline Buffers bound;
inline auto store(float4* to, uint index, const float4& value) -> void { to[index] = value; }
inline auto store(Picture& to, const int2& cell, const float4& value) -> void { to.texels[std::size_t(cell.x) + std::size_t(to.width) * std::size_t(cell.y)] = value; }
inline auto LiberaWorldFieldRead(uint, uint, const float3&) -> float4 { return {}; }
inline auto LiberaWorldFieldPackDensity(float density, float) -> float { return density; }

#define LIBERA_DECLARATIONS
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_UNROLL
#define LIBERA_CONST(name) (bound.name)
#define LIBERA_LOAD(resource, index) (bound.resource[index])
#define LIBERA_STORE(resource, index, value) store(bound.resource, (index), (value))
#define LIBERA_SAMPLE_LEVEL(resource, uv, level) (float4(0.5f, 0.5f, 0.0f, 0.0f)) // the picture of a Flow Map
#include "LiberaMath.lsl.inl"
#include "Random.lsl.inl"
#include "Fluid2D.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS
#undef LIBERA_LOOP
#undef LIBERA_UNROLL
#undef LIBERA_CONST
#undef LIBERA_LOAD
#undef LIBERA_STORE
#undef LIBERA_SAMPLE_LEVEL

struct Simulation final
{
    liberafx::gpu::Fluid2DSettings settings;
    liberafx::gpu::Fluid2DPlan plan;
    std::array<Cells, 7> fields;
    std::array<Cells, 3> pictures; // what RenderDye, RenderFields and RenderColor wrote
    double time = 0;

    explicit Simulation(const liberafx::gpu::Fluid2DSettings& s) : settings(s)
    {
        for (auto& field : fields) field.resize(std::size_t(s.width) * s.height);
        (void)makeFluid2DPlan(s, plan);
        if (s.model != 1 && s.model != 2) return;
        constants(0);
        bound.Write0 = at(liberafx::gpu::Fluid2DField::Dye);
        dispatch(int(s.width), int(s.height), 1, 1, InitializeWaterMain);
    }

    auto at(liberafx::gpu::Fluid2DField field) -> float4*
    {
        return field == liberafx::gpu::Fluid2DField::None ? nullptr : fields[std::size_t(field)].data();
    }

    auto constants(float delta) -> void
    {
        const auto vector = [](const std::array<float, 4>& v) -> float4 { return {v[0], v[1], v[2], v[3]}; };
        const auto c = liberafx::gpu::makeFluid2DUniforms(settings, delta, time);
        bound.Grid = vector(c.grid);
        bound.Domain = vector(c.domain);
        bound.Source = vector(c.source);
        bound.Force = vector(c.force);
        bound.Color = vector(c.color);
        bound.Model = vector(c.model);
        bound.Reaction = vector(c.reaction);
        bound.Drain = vector(c.drain);
        bound.SourceRing = c.sourceRing;
        for (auto row = std::size_t{0}; row < c.forceNodes.size(); ++row) bound.ForceNodes[row] = vector(c.forceNodes[row]);
        for (auto row = std::size_t{0}; row < c.placement.size(); ++row) bound.Placement[row] = vector(c.placement[row]);
    }

    auto step(float delta) -> void
    {
        using Pass = liberafx::gpu::Fluid2DPass;
        constants(delta);
        for (auto index = 0u; index < plan.count; ++index)
        {
            const auto& pass = plan.passes[index];
            bound.Read0 = at(pass.read0);
            bound.Read1 = at(pass.read1);
            bound.Write0 = at(pass.write0);
            bound.Write1 = at(pass.write1);
            const auto picture = pass.pass == Pass::RenderDye ? 0 : pass.pass == Pass::RenderFields ? 1 : pass.pass == Pass::RenderColor ? 2 : -1;
            if (picture >= 0) bound.Output = {Cells(fields[0].size()), int(settings.width)};
            auto* kernel = pass.pass == Pass::Clear ? ClearMain : pass.pass == Pass::AdvectVelocity ? AdvectVelocityMain :
                pass.pass == Pass::ApplyForces ? ApplyForcesMain : pass.pass == Pass::Divergence ? DivergenceMain :
                pass.pass == Pass::Jacobi ? JacobiMain : pass.pass == Pass::ProjectVelocity ? ProjectVelocityMain :
                pass.pass == Pass::MoveWater ? MoveWaterMain : pass.pass == Pass::WaterNormal ? WaterNormalMain :
                pass.pass == Pass::SharpenWater ? SharpenWaterMain : pass.pass == Pass::AdvectDye ? AdvectDyeMain :
                pass.pass == Pass::ShallowWater ? ShallowWaterMain : pass.pass == Pass::Publish ? PublishMain :
                pass.pass == Pass::RenderDye ? RenderDyeMain : pass.pass == Pass::RenderFields ? RenderFieldsMain :
                pass.pass == Pass::FlowMap ? FlowMapMain : RenderColorMain;
            dispatch(int(settings.width), int(settings.height), 1, 1, kernel);
            if (picture >= 0) pictures[std::size_t(picture)] = bound.Output.texels;
        }
        time += delta;
    }
};
} // namespace liberafx::gpu_reference::fluid2d_simulation
