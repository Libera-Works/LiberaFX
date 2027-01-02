#pragma once

// #349: Fluid 3D on the CPU, without an engine: the simulation (Fluid3D.lsl), the light grid (Fluid3DLight) and the draw
// (Fluid3DVolume, and Fluid3DVolumeLit when `lit`), all of them the shaders' own text as C++ (Fluid3DReference.cmake). The passes,
// the constants and the light come from the headers that the engines use. For tests, and for pictures that no engine draws
// (docs/design/fluid-3d-light.md, 6). One scene at a time: the resources are globals, as in a shader.

#include "../Math/LbFloatPolicy.h"
#include "LbKernelDispatch.h"
#include "LbLslCpp.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// The parts of the shader language that LbLslCpp.h does not have and only these shaders use.
namespace liberafx::gpu_reference
{
inline int3 operator-(const int3& a, const int3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline int3 operator*(const int3& a, int s) { return {a.x * s, a.y * s, a.z * s}; }
inline int3 operator/(const int3& a, int s) { return {a.x / s, a.y / s, a.z / s}; }
inline int3 clamp(const int3& v, const int3& lo, const int3& hi) { return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y), clamp(v.z, lo.z, hi.z)}; }
inline float3 min(const float3& a, const float3& b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
inline float3 max(const float3& a, const float3& b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
inline float3 clamp(const float3& v, const float3& lo, const float3& hi) { return min(max(v, lo), hi); }
inline float3 saturate(const float3& v) { return {saturate(v.x), saturate(v.y), saturate(v.z)}; }
inline float3& operator*=(float3& a, float s) { return a = a * s; }
inline float3 operator/(float s, const float3& a) { return {s / a.x, s / a.y, s / a.z}; }
inline uint3 min(const uint3& a, const uint3& b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
inline float3 ceil(const float3& v) { return {ceil(v.x), ceil(v.y), ceil(v.z)}; }
} // namespace liberafx::gpu_reference

// Inside gpu_reference, so that its floor, abs and sqrt hide the global ones of some C++ libraries.
namespace liberafx::gpu_reference::fluid3d_draw
{

// A 3D texture of four numbers with the linear, clamped reads of the engines.
struct Volume final
{
    int w = 0, h = 0, d = 0;
    std::vector<float4> texels;

    void resize(int x, int y, int z)
    {
        w = x;
        h = y;
        d = z;
        texels.assign(std::size_t(x) * y * z, float4{});
    }
    [[nodiscard]] auto at(int x, int y, int z) const -> const float4&
    {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        z = std::clamp(z, 0, d - 1);
        return texels[std::size_t(x) + std::size_t(w) * (y + std::size_t(h) * z)];
    }
    [[nodiscard]] auto sample(const float3& uvw) const -> float4
    {
        const auto x = uvw.x * w - 0.5f, y = uvw.y * h - 0.5f, z = uvw.z * d - 0.5f;
        const auto ix = int(std::floor(x)), iy = int(std::floor(y)), iz = int(std::floor(z));
        const auto fx = x - ix, fy = y - iy, fz = z - iz;
        const auto row = [&](int j, int k) { return lerp(at(ix, iy + j, iz + k), at(ix + 1, iy + j, iz + k), fx); };
        return lerp(lerp(row(0, 0), row(1, 0), fy), lerp(row(0, 1), row(1, 1), fy), fz);
    }
    auto store(const uint3& id, const float4& value) -> void { texels[id.x + std::size_t(w) * (id.y + std::size_t(h) * id.z)] = value; }
};

// The constants and resources of the draw and of the light grid, by the names in the shaders.
struct DrawInput final
{
    Volume Fields, Heat, Embers, LightGrid;
    float4 Grid, Domain, Look, Camera, Light, Color, PreViewTranslation;
    int DomainToHost = 0, ViewProjection = 0; // not used: the pictures go from a pixel to its ray directly
    float4 LightCells{16, 16, 16, 32}, LightDirection{0, 1, 0, 1}, FireColor{1, 1, 1, 0}, Glow;
    bool points = false; // the grid comes from fluid-3d-light-points:
    float4 Place0, Place1, Place2, Place3, Color0, Color1, Color2, Color3;
    float4 Forward, Scene, SceneMap; // #470: w of Scene stays 0, there is no depth picture
    // Only the lit draw:
    bool lit = false;
    float4 SunDirection{0, 1, 0, 0}, Sun{1, 1, 1, 1}, Ambient, ShadowColor, SmokeColor{0.18f, 0.17f, 0.16f, 0};
};
inline DrawInput bound;

struct VolumeVaryings final
{
    float4 position, domain;
};

#define LIBERA_DECLARATIONS
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_UNROLL
#define LIBERA_DISCARD return float4(0.0f, 0.0f, 0.0f, 0.0f)
#define LIBERA_CONST(name) (bound.name)
#define LIBERA_TRANSFORM(matrix, value) (value)
#define LIBERA_SAMPLE_LEVEL(resource, uvw, level) (bound.resource.sample(uvw))
#define LIBERA_LOAD(resource, index) (float4{}) // the depth picture
#define LIBERA_STORE(resource, index, value) (bound.resource.store((index), (value)))
#include "LiberaMath.lsl.inl"
#include "Fluid3DLighting.lsl.inl"
#include "Fluid3DRay.lsl.inl"
#include "Fluid3DFire.lsl.inl"
#include "Fluid3DVolume.lsl.inl"
// The kernel writes what the other one reads: one texture with two names.
#undef LIBERA_STORE
#define LIBERA_STORE(resource, index, value) (store##resource((index), (value)))
inline auto storeEmbersOut(const uint3& id, const float4& value) -> void { bound.Embers.store(id, value); }
inline auto storeLightGrid(const uint3& id, const float4& value) -> void { bound.LightGrid.store(id, value); }
#include "Fluid3DLightGrid.lsl.inl"
#include "Fluid3DLightPoint.lsl.inl"
namespace plain_grid
{
#include "Fluid3DLight.lsl.inl"
}
namespace points_grid // fluid-3d-light-points
{
#include "Fluid3DLightPoints.lsl.inl"
}
#undef LIBERA_CONST
#undef LIBERA_LOAD
#undef LIBERA_STORE
#undef LIBERA_TRANSFORM

// The two passes of the light grid, in the engines' order.
inline auto makeLightGrid(int x, int y, int z, int threads) -> void
{
    bound.LightCells = float4(float(x), float(y), float(z), bound.LightCells.w);
    bound.Embers.resize(x, y, z);
    bound.LightGrid.resize(x, y, z);
    if (bound.Glow.z > 0.5f) dispatch(x, y, z, threads, [](const uint3& id) { bound.points ? points_grid::EmbersMain(id) : plain_grid::EmbersMain(id); });
    dispatch(x, y, z, threads, [](const uint3& id) { bound.points ? points_grid::LightMain(id) : plain_grid::LightMain(id); });
}

inline auto row(const std::array<float, 4>& v) -> float4 { return {v[0], v[1], v[2], v[3]}; }

// The light grid and the lit draw's constants for these settings, as an engine makes them. False: this fluid is not lit.
inline auto light(const liberafx::gpu::Fluid3DSettings& settings, const liberafx::gpu::Fluid3DSceneLight& scene, int threads) -> bool
{
    auto plan = liberafx::gpu::Fluid3DLightPlan{};
    bound.lit = liberafx::gpu::makeFluid3DLight(settings, scene, plan);
    if (!bound.lit) return false;
    bound.LightCells = row(plan.grid[2]);
    bound.LightDirection = row(plan.grid[3]);
    bound.FireColor = row(plan.grid[5]);
    bound.Glow = row(plan.grid[6]);
    bound.points = plan.lights != 0;
    float4* const points[]{&bound.Place0, &bound.Place1, &bound.Place2, &bound.Place3, &bound.Color0, &bound.Color1, &bound.Color2, &bound.Color3};
    for (auto index = std::size_t{}; index < plan.points.size(); ++index) *points[index] = row(plan.points[index]);
    bound.SunDirection = row(plan.draw[0]);
    bound.Sun = row(plan.draw[1]);
    bound.Ambient = row(plan.draw[2]);
    bound.ShadowColor = row(plan.draw[3]);
    bound.SmokeColor = row(plan.draw[4]);
    makeLightGrid(int(plan.cells[0]), int(plan.cells[1]), int(plan.cells[2]), threads);
    return true;
}

// The simulation's Published field as the draw's textures, and the draw's constants.
inline auto show(const liberafx::gpu::Fluid3DSettings& s, const std::vector<float4>& published) -> void
{
    const auto cells = std::size_t(liberafx::gpu::fluid3DCellCount(s));
    bound.Fields.resize(int(s.width), int(s.height), int(s.depth));
    bound.Heat.resize(int(s.width), int(s.height), int(s.depth));
    std::copy_n(published.begin(), cells, bound.Fields.texels.begin());
    std::copy_n(published.begin() + std::ptrdiff_t(cells), cells, bound.Heat.texels.begin());
    bound.Grid = float4(float(s.width), float(s.height), float(s.depth), float(s.marchSteps));
    bound.Domain = float4(s.domainWidth, s.domainHeight, s.domainDepth, s.absorption);
    bound.Look = float4(float(s.model), std::max(s.sourceTemperature, 1e-3f), s.emission, s.foam);
    bound.Color = float4(s.colorR, s.colorG, s.colorB, s.colorA);
    bound.Light = float4(0.35f, 1.0f, 0.25f, 0.0f); // what the engines send to the draw that is not lit
}

// What the fluid shows along a ray from bound.Camera (metres, box axes): premultiplied colour, not limited to 1, and coverage.
inline auto look(const float3& direction) -> float4
{
    const auto eye = float3(bound.Camera.xyz());
    const auto span = LiberaFluid3DVolumeBox(eye, direction);
    if (span.y <= span.x || span.y <= 0) return {};
    auto varyings = VolumeVaryings{};
    varyings.domain = float4(eye + direction * span.y, 1.0f);
    return VolumePixelMain(varyings);
}
} // namespace liberafx::gpu_reference::fluid3d_draw

// The simulation has constants of the same names with other contents, so it has its own namespace.
namespace liberafx::gpu_reference::fluid3d_simulation
{
using Cells = std::vector<float4>;

struct Buffers final
{
    float4 Grid, Domain, Motion, Source, SourceVelocity, Model, Reaction, Color, Time, Fill;
    uint SlotCount = 1, WorldFieldWordCount = 0;
    float Cell = 1, Threshold = 0;
    float4* Read0 = nullptr;
    float4* Read1 = nullptr;
    float4* Nodes = nullptr;
    float4* Write0 = nullptr;
    float4* Write1 = nullptr;
    std::vector<uint> Cells = std::vector<uint>(16);
    float (*Shape)(const float3& position) = nullptr; // the Field that fills a smoke
};
inline Buffers bound;
inline auto LiberaWorldFieldRead(uint, uint, const float3& position) -> float4 { return bound.Shape ? float4(bound.Shape(position), 0.0f, 0.0f, 0.0f) : float4{}; }
inline auto LiberaWorldFieldPackDensity(float density, float) -> float { return density; }
inline auto add(uint& value, uint more) -> uint
{
    const auto before = value;
    value += more;
    return before;
}
#define LIBERA_CONST(name) (bound.name)
#define LIBERA_TRANSFORM(matrix, value) (value)
#define LIBERA_LOAD(resource, index) (bound.resource[index])
#define LIBERA_STORE(resource, index, value) (bound.resource[index] = (value))
#define LIBERA_ATOMIC_ADD(resource, index, value) add(bound.resource[index], (value))
#define LIBERA_ATOMIC_COMPARE_EXCHANGE(resource, index, compare, value) (bound.resource[index])
#include "LiberaMath.lsl.inl"
#include "Random.lsl.inl"
#include "Fluid3D.lsl.inl"
#undef LIBERA_CONST
#undef LIBERA_TRANSFORM
#undef LIBERA_LOAD
#undef LIBERA_STORE
#undef LIBERA_ATOMIC_ADD
#undef LIBERA_ATOMIC_COMPARE_EXCHANGE
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS

// The Fluid 3D of the engines on the CPU: Core's plan and constants, the shader's kernels.
struct Simulation final
{
    liberafx::gpu::Fluid3DSettings settings;
    liberafx::gpu::Fluid3DPlan plan;
    std::vector<Cells> fields;
    double time = 0;
    int threads = 1;

    explicit Simulation(const liberafx::gpu::Fluid3DSettings& s, int workers) : settings(s), threads(workers)
    {
        const auto count = std::size_t(liberafx::gpu::fluid3DCellCount(s));
        for (auto field = 0; field < liberafx::gpu::kLbFluid3DFieldCount; ++field)
            fields.emplace_back(count * (field + 1 == liberafx::gpu::kLbFluid3DFieldCount ? 2 : 1));
        (void)makeFluid3DPlan(s, plan);
    }

    // The start shape of smoke (docs/design/fluid-fill.md), from a Field of the test.
    auto fill(float (*shape)(const float3& position)) -> void
    {
        const auto c = liberafx::gpu::makeFluid3DConstants(settings, 0, 0);
        bound.Grid = vector(c.grid);
        bound.Domain = vector(c.domain);
        bound.Fill = vector(c.fill);
        bound.Shape = shape;
        bound.WorldFieldWordCount = 1;
        bound.Write0 = fields[std::size_t(liberafx::gpu::Fluid3DField::State)].data();
        dispatch(int(settings.width), int(settings.height), int(settings.depth), threads, FillMain);
        bound.Shape = nullptr;
        bound.WorldFieldWordCount = 0;
    }

    auto step(float delta) -> void
    {
        const auto c = liberafx::gpu::makeFluid3DConstants(settings, delta, time);
        const auto nodes = liberafx::gpu::makeFluid3DNodes(settings);
        auto nodeRows = Cells{};
        for (const auto& row : nodes) nodeRows.push_back(vector(row));
        bound.Nodes = nodeRows.data();
        bound.Grid = vector(c.grid);
        bound.Domain = vector(c.domain);
        bound.Motion = vector(c.motion);
        bound.Source = vector(c.source);
        bound.SourceVelocity = vector(c.sourceVelocity);
        bound.Model = vector(c.model);
        bound.Reaction = vector(c.reaction);
        bound.Time = vector(c.time);
        for (auto index = 0u; index < plan.count; ++index)
        {
            const auto& pass = plan.passes[index];
            const auto at = [&](liberafx::gpu::Fluid3DField field) {
                return field == liberafx::gpu::Fluid3DField::None ? nullptr : fields[std::size_t(field)].data();
            };
            bound.Read0 = at(pass.read0);
            bound.Read1 = at(pass.read1);
            bound.Write0 = at(pass.write0);
            bound.Write1 = at(pass.write1);
            using Pass = liberafx::gpu::Fluid3DPass;
            auto* kernel = pass.pass == Pass::Clear ? ClearMain : pass.pass == Pass::AdvectVelocity ? AdvectVelocityMain :
                pass.pass == Pass::ApplyForces ? ApplyForcesMain : pass.pass == Pass::Divergence ? DivergenceMain :
                pass.pass == Pass::Jacobi ? JacobiMain : pass.pass == Pass::ProjectVelocity ? ProjectVelocityMain :
                pass.pass == Pass::WaterSides ? WaterSidesMain : pass.pass == Pass::MoveWater ? MoveWaterMain :
                pass.pass == Pass::WaterNormal ? WaterNormalMain : pass.pass == Pass::SharpenWater ? SharpenWaterMain :
                pass.pass == Pass::AdvectState ? AdvectStateMain : pass.pass == Pass::Publish ? PublishMain : OutputMain;
            dispatch(int(settings.width), int(settings.height), int(settings.depth), threads, kernel);
        }
        time += delta;
    }

    static auto vector(const std::array<float, 4>& v) -> float4 { return {v[0], v[1], v[2], v[3]}; }
};
} // namespace liberafx::gpu_reference::fluid3d_simulation

// #399: the points that the surface of a simulation throws in a frame, as spray or as foam: the shader's text again, with Core's constants.
namespace liberafx::gpu_reference::fluid3d_events
{
struct Buffers final
{
    std::array<float, 16> DomainToEffect{};
    uint4 Cells;
    float4 Domain, Color, Rule;
    const float4* Published = nullptr;
};
inline Buffers bound;
inline auto transform(const std::array<float, 16>& m, const float4& v) -> float4
{
    const auto row = [&](std::size_t i) { return m[i] * v.x + m[i + 4] * v.y + m[i + 8] * v.z + m[i + 12] * v.w; };
    return {row(0), row(1), row(2), row(3)};
}
#define LIBERA_DECLARATIONS
#include "Random.lsl.inl"
#include "GpuLayout.generated.lsl.inl"
inline std::vector<LiberaParticle> records;
#define LIBERA_KERNELS
#define LIBERA_CONST(name) (bound.name)
#define LIBERA_TRANSFORM(matrix, value) transform(bound.matrix, (value))
#define LIBERA_LOAD(resource, index) (bound.resource[index])
#define LIBERA_STORE(resource, index, value) (records[index] = (value))
#include "Fluid3DSurfaceEvents.lsl.inl"
#undef LIBERA_CONST
#undef LIBERA_TRANSFORM
#undef LIBERA_LOAD
#undef LIBERA_STORE
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS

// The records of one frame, one for each block, as the engines' kernel leaves them.
inline auto spray(const liberafx::gpu::Fluid3DSettings& settings, const liberafx::gpu::Fluid3DEventConstants& c,
    const std::vector<float4>& published, int threads) -> const std::vector<LiberaParticle>&
{
    bound.DomainToEffect = c.domainToEffect;
    bound.Cells = {c.cells[0], c.cells[1], c.cells[2], c.cells[3]};
    bound.Domain = {c.domain[0], c.domain[1], c.domain[2], c.domain[3]};
    bound.Color = {c.color[0], c.color[1], c.color[2], c.color[3]};
    bound.Rule = {c.rule[0], c.rule[1], c.rule[2], c.rule[3]};
    bound.Published = published.data();
    records.assign(liberafx::gpu::fluid3DEventPoints(settings), LiberaParticle{});
    const auto blocks = liberafx::gpu::fluid3DEventBlocks(settings);
    dispatch(int(blocks[0]), int(blocks[1]), int(blocks[2]), threads, [](const uint3& id) { SprayMain(id); });
    return records;
}
} // namespace liberafx::gpu_reference::fluid3d_events
