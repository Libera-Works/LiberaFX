#pragma once
// #88: the gpu-topology kernels (Core/Shared/Shaders/GpuTopology/GpuTopology.lsl, the same source the Shader SDK
// turns into the Unreal, Unity and Godot shaders) compiled as C++ through a small HLSL shim, and an executor that runs
// a LiberaTopologyComputeFrame like an engine: one thread at a time, every group of 64, buffers kept per topology.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numeric>
#include <type_traits>
#include <vector>

namespace lfx_topology_lsl {
using uint = std::uint32_t;
using std::abs;
struct uint2 {
    uint x, y;
    uint2(uint a, uint b) : x(a), y(b) {}
};
struct uint3 {
    uint x, y, z;
};
struct uint4 {
    uint x, y, z, w;
    uint4() = default;
    uint4(uint a, uint b, uint c, uint d) : x(a), y(b), z(c), w(d) {}
};
struct float2 {
    float x, y;
    float2() = default;
    float2(double a, double b) : x(float(a)), y(float(b)) {}
};
struct float3 {
    float x, y, z;
    float3() = default;
    float3(double a, double b, double c) : x(float(a)), y(float(b)), z(float(c)) {}
};
inline float3 operator+(float3 a, float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline float3 operator-(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
template <class S, class = std::enable_if_t<std::is_arithmetic_v<S>>>
inline float3 operator*(float3 a, S s) { return {a.x * float(s), a.y * float(s), a.z * float(s)}; }
template <class S, class = std::enable_if_t<std::is_arithmetic_v<S>>>
inline float3 operator*(S s, float3 a) { return a * s; }
template <class S, class = std::enable_if_t<std::is_arithmetic_v<S>>>
inline float3 operator/(float3 a, S s) { return {a.x / float(s), a.y / float(s), a.z / float(s)}; }
inline float3 operator-(float3 a) { return {-a.x, -a.y, -a.z}; }
inline float dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(float3 a) { return std::sqrt(dot(a, a)); }
inline float3 cross(float3 a, float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double round(double v) { return std::nearbyint(v); }
struct float4 {
    union {
        float3 xyz;
        float2 xy;
        struct {
            float x, y, z, w;
        };
    };
    float4() : x(0), y(0), z(0), w(0) {}
    float4(double a, double b, double c, double d) : x(float(a)), y(float(b)), z(float(c)), w(float(d)) {}
    float4(float3 v, double d) : x(v.x), y(v.y), z(v.z), w(float(d)) {}
    float4(float2 v, double c, double d) : x(v.x), y(v.y), z(float(c)), w(float(d)) {}
};
inline float4 operator+(float4 a, float4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline float4 operator-(float4 a, float4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline float4 operator*(float4 a, float4 b) { return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; }
inline float4 operator*(float4 a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline float4& operator/=(float4& a, float s) { return a = float4(a.x / s, a.y / s, a.z / s, a.w / s); }
template <class T, class = std::enable_if_t<std::is_arithmetic_v<T>>>
inline bool isfinite(T v) { return std::isfinite(v); }
inline float dot(float4 a, float4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline float distance(float3 a, float3 b)
{
    const auto d = a - b;
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}
template <class A, class B, class = std::enable_if_t<std::is_arithmetic_v<A> && std::is_arithmetic_v<B>>>
inline auto max(A a, B b) { return a > b ? std::common_type_t<A, B>(a) : std::common_type_t<A, B>(b); }
template <class A, class B, class = std::enable_if_t<std::is_arithmetic_v<A> && std::is_arithmetic_v<B>>>
inline auto min(A a, B b) { return a < b ? std::common_type_t<A, B>(a) : std::common_type_t<A, B>(b); }
template <class A, class B, class C, class = std::enable_if_t<std::is_arithmetic_v<A>>>
inline A clamp(A v, B lo, C hi) { return v < A(lo) ? A(lo) : (v > A(hi) ? A(hi) : v); }
inline float4 max(float4 a, float4 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)}; }
inline float4 min(float4 a, float4 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)}; }
inline float4 clamp(float4 v, float4 lo, float4 hi) { return min(max(v, lo), hi); }
template <class A, class B, class C, class = std::enable_if_t<std::is_arithmetic_v<A>>>
inline float lerp(A a, B b, C t) { return float(a) + (float(b) - float(a)) * float(t); }
inline float4 lerp(float4 a, float4 b, float t) { return a + (b - a) * t; }
inline float3 lerp(float3 a, float3 b, float t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline float4 asfloat(uint4 v) { return {asfloat(v.x), asfloat(v.y), asfloat(v.z), asfloat(v.w)}; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }
inline uint asuint(double v) { return asuint(float(v)); }
inline uint4 asuint(float4 v) { return {asuint(v.x), asuint(v.y), asuint(v.z), asuint(v.w)}; }
inline std::int32_t asint(uint v) { return static_cast<std::int32_t>(v); }

#include "../Gpu/GpuLayoutShader.generated.h"
// A particle of a buffer, from the rows that the layout word names.
inline LiberaParticle loadParticle(const void* buffer, uint index, uint layout)
{
    const auto from = liberafx::gpu::readGpuParticle(buffer, index, layout);
    auto p = LiberaParticleEmpty();
    LiberaParticleSetPosition(p, float3(from.position[0], from.position[1], from.position[2]));
    LiberaParticleSetVelocity(p, float3(from.velocity[0], from.velocity[1], from.velocity[2]));
    LiberaParticleSetColor(p, float4(from.color[0], from.color[1], from.color[2], from.color[3]));
    LiberaParticleSetSize(p, float2(from.size[0], from.size[1]));
    LiberaParticleSetRotation(p, from.rotation);
    LiberaParticleSetAge(p, from.age);
    LiberaParticleSetLifetime(p, from.lifetime);
    LiberaParticleSetAlive(p, from.alive);
    LiberaParticleSetSeed(p, from.seed);
    return p;
}
#define LIBERA_DECLARATIONS                                                                                 \
    struct Context {                                                                                        \
        std::vector<LiberaParticle> Particles, Drawn;                                                       \
        std::vector<float4> History, Points, PointRows;                                                     \
        std::vector<uint4> Meta;                                                                            \
        std::vector<uint> Segments, Counters, PointValues, Places;                                          \
        std::vector<uint4> Named; /* a row of named attributes for each particle, behind the fixed rows */  \
        uint Capacity = 0, Rule = 0, TrailPoints = 0, PointCapacity = 0, SegmentCapacity = 0;               \
        bool Joined = false; /* #524: the kernels are those of gpu-topology-joined */                       \
        uint Planes = 1, UvMode = 0, Reset = 0;                                                             \
        float Time = 0, MaxAge = 0, MinDistance = 0, MaxSegment = 0, TailWidth = 1, TailAlpha = 1;          \
        float WidthScale = 1;                                                                               \
        float4 Uv, Tint, Center, Neighbors;                                                                 \
    };                                                                                                      \
    inline Context* g = nullptr;
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_UNROLL
#define LIBERA_SPLAT4(v) float4((v), (v), (v), (v))
#define LIBERA_CONST(name) (g->name)
#define LIBERA_ATOMIC_ADD(resource, index, value) lfx_topology_lsl::atomicAdd(g->resource.at(index), (value))
#define LIBERA_ATOMIC_MAX(resource, index, value) lfx_topology_lsl::atomicMax(g->resource.at(index), (value))
inline uint atomicAdd(uint& target, uint value) { const auto old = target; target += value; return old; }
inline uint atomicMax(uint& target, uint value) { const auto old = target; target = std::max(target, value); return old; }
#define out // out parameters: only functions the kernels do not call have them
#include "../../Shared/Shaders/GpuShared/Random.lsl"
#include "../../Shared/Shaders/GpuShared/LinkRandom.lsl"
#include "../../Shared/Shaders/GpuShared/RibbonMaterialValues.lsl"
#include "../../Shared/Shaders/GpuShared/RibbonParticleRows.lsl"
#include "../../Shared/Shaders/GpuShared/GpuRibbonUv.lsl"
#include "../../Shared/Shaders/GpuTopologyStrip/GpuTopologyStrip.lsl"
// The SDK puts imports after the declarations; here the context follows them, so Points goes through a function.
inline float4& pointsAt(uint index);
inline uint4 loadNamed(uint particle);
constexpr uint kFixedRows = 3, kFirstNamed = kFixedRows * 4;
#define LiberaParticle_ROWS(shape) (shape)
#define LIBERA_LAYOUT(resource) (kFixedRows + 1u)
#define LIBERA_LOAD_ROW(resource, index, row) loadNamed(index)
inline uint loadPointValues(uint index);
#define LIBERA_LOAD(resource, index) pointsAt(index)
#define LIBERA_STORE(resource, index, value) (pointsAt(index) = (value))
#include "../../Shared/Shaders/GpuShared/GpuRibbonSpare.lsl"
#undef LIBERA_LOAD
#define LIBERA_LOAD(resource, index) load##resource(index)
#include "../../Shared/Shaders/GpuShared/RibbonPointValues.lsl"
#undef LIBERA_LOAD
#undef LIBERA_LOAD_ROW
#undef LIBERA_LAYOUT
#undef LiberaParticle_ROWS
#undef LIBERA_STORE
#define LIBERA_LOAD(resource, index) (g->resource.at(index))
#define LIBERA_STORE(resource, index, value) (g->resource.at(index) = (value))
LIBERA_DECLARATIONS
#undef LIBERA_DECLARATIONS
#define LIBERA_DECLARATIONS // the places come before the kernels, and need the context
#include "../../Shared/Shaders/GpuShared/GpuStripPlaces.lsl"
// The kernels of the two modules differ in this function alone.
#define LiberaTopologyMayJoin LiberaTopologyMayJoinNear
#include "../../Shared/Shaders/GpuTopology/GpuTopologyNear.lsl"
#undef LiberaTopologyMayJoin
#define LiberaTopologyMayJoin LiberaTopologyMayJoinAsked
#include "../../Shared/Shaders/GpuTopology/GpuTopologyJoins.lsl"
#undef LiberaTopologyMayJoin
inline bool LiberaTopologyMayJoin(uint a, uint b, float d)
{
    return g->Joined ? LiberaTopologyMayJoinAsked(a, b, d) : LiberaTopologyMayJoinNear(a, b, d);
}
#include "../../Shared/Shaders/GpuTopology/GpuTopology.lsl"
inline float4& pointsAt(uint index) { return g->Points.at(index); }
inline uint4 loadNamed(uint particle) { return g->Named.at(particle); }
inline uint loadPointValues(uint index) { return g->PointValues.at(index); }
// The strips of the context in `g`, as an engine builds them: Places is zeros before.
inline void countAndBuild()
{
    const auto threads = std::max<uint>(1, (g->Capacity + 63) / 64) * 64;
    g->Places.assign(liberafx::gpu_work::stripPlaceWords(g->Capacity), 0);
    for (auto t = 0u; t < threads; ++t) CountMain(uint3{t, 0, 0});
    for (auto t = 0u; t < threads; ++t) BuildMain(uint3{t, 0, 0});
}
#undef out
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS
#undef LIBERA_LOOP
#undef LIBERA_UNROLL
#undef LIBERA_SPLAT4
#undef LIBERA_CONST
#undef LIBERA_LOAD
#undef LIBERA_STORE
#undef LIBERA_ATOMIC_ADD
#undef LIBERA_ATOMIC_MAX
}

// An engine's executor in C++: keeps History / Meta between frames (keepState), zeroes Counters, runs the dispatches
// and "reads back" Counters and Points. `reverse` runs the threads of every dispatch from the last to the first, which
// must change nothing (TopologyOrderTests.cpp).
struct TopologyComputeEmulator final {
    lfx_topology_lsl::Context context;
    std::vector<float> points;
    bool reverse = false;
    std::uint32_t shuffle = 0; // #634: not 0: the threads of every dispatch run in an order of their own, made from this number
    bool poison = false; // #301: new History and Points hold NaN, as memory nobody wrote may: whatever reads it shows
    int frames = 0;

    static LiberaResult LIBERA_INTEROP_CALL run(void* user, const LiberaTopologyComputeFrame* frame,
        LiberaTopologyComputeReadback* readback)
    {
        return static_cast<TopologyComputeEmulator*>(user)->execute(*frame, *readback);
    }

    auto executor() -> LiberaTopologyComputeExecutor
    {
        auto e = LiberaTopologyComputeExecutor{};
        e.structSize = sizeof e;
        e.run = &TopologyComputeEmulator::run;
        e.user = this;
        return e;
    }

    // #277: the build of a drawn frame after the last step: context.Drawn holds the particles to show.
    void rebuild(std::uint32_t buildRule)
    {
        using namespace lfx_topology_lsl;
        g = &context;
        context.Rule = buildRule;
        context.Counters[0] = context.Counters[1] = 0;
        countAndBuild();
    }

    // One kernel over the slots of `context`, the threads in the order that reverse and shuffle say.
    auto dispatch(std::uint32_t kernel, std::uint32_t rule) -> bool
    {
        using namespace lfx_topology_lsl;
        g = &context;
        context.Rule = rule;
        auto order = std::vector<uint>(std::max<uint>(1, (context.Capacity + 63) / 64) * 64);
        std::iota(order.begin(), order.end(), 0u);
        if (reverse) std::reverse(order.begin(), order.end());
        if (shuffle)
        {
            for (auto left = order.size(); left > 1; --left)
            {
                random_ = random_ * 6364136223846793005ull + 2ull * shuffle + 1;
                std::swap(order[left - 1], order[static_cast<std::size_t>((random_ >> 33) % left)]);
            }
        }
        for (const auto t : order)
        {
            const auto id = uint3{t, 0, 0};
            switch (kernel)
            {
            case LIBERA_TOPOLOGY_KERNEL_TRAIL: TrailMain(id); break;
            case LIBERA_TOPOLOGY_KERNEL_NEIGHBORS: NeighborsMain(id); break;
            case LIBERA_TOPOLOGY_KERNEL_SEED: SeedMain(id); break;
            case LIBERA_TOPOLOGY_KERNEL_RELAX: RelaxMain(id); break;
            case LIBERA_TOPOLOGY_KERNEL_COUNT: CountMain(id); break;
            case LIBERA_TOPOLOGY_KERNEL_BUILD: BuildMain(id); break;
            default: return false;
            }
        }
        return true;
    }

    LiberaResult execute(const LiberaTopologyComputeFrame& frame, LiberaTopologyComputeReadback& readback)
    {
        using namespace lfx_topology_lsl;
        if (frame.structSize < sizeof frame || frame.version != LIBERA_TOPOLOGY_COMPUTE_VERSION) return LIBERA_INVALID_ARGUMENT;
        ++frames;
        auto& c = context;
        const auto& k = frame.constants;
        c.Joined = liberafx::gpu::gpuTopologyJoins(k.reset, k.minDistance); // as addTopologyFrame chooses the module (GpuWorkTests.cpp)
        c.Capacity = k.capacity; c.TrailPoints = k.trailPoints; c.PointCapacity = k.pointCapacity;
        c.SegmentCapacity = k.segmentCapacity; c.Planes = k.planes; c.UvMode = k.uvMode;
        c.Reset = k.reset; c.Time = k.time; c.MaxAge = k.maxAge; c.MinDistance = k.minDistance; c.MaxSegment = k.maxSegment;
        c.TailWidth = k.tailWidth; c.TailAlpha = k.tailAlpha; c.WidthScale = k.widthScale;
        c.Uv = float4(k.uv[0], k.uv[1], k.uv[2], k.uv[3]);
        c.Tint = float4(k.tint[0], k.tint[1], k.tint[2], k.tint[3]);
        c.Center = float4(k.center[0], k.center[1], k.center[2], k.center[3]);
        c.Neighbors = float4(k.neighbors[0], k.neighbors[1], k.neighbors[2], k.neighbors[3]);
        c.Particles.resize(frame.particleCount);
        if (!liberafx::gpu::gpuParticleLayoutKnown(k.particleLayout)) return LIBERA_INVALID_ARGUMENT;
        for (auto index = 0u; index < frame.particleCount; ++index) c.Particles[index] = loadParticle(frame.particles, index, k.particleLayout);
        c.Drawn = c.Particles; // #277: a CPU topology's particles are the drawn ones already
        const auto unwritten = poison ? std::numeric_limits<float>::quiet_NaN() : 0.0f;
        const auto fresh = float4(unwritten, unwritten, unwritten, unwritten);
        if (!frame.keepState || c.History.size() != frame.historyCount) c.History.assign(frame.historyCount, fresh);
        if (!frame.keepState || c.Meta.size() != frame.metaCount) c.Meta.assign(frame.metaCount, uint4(0, 0, 0, 0));
        c.Points.assign(frame.pointCount, fresh);
        c.Segments.assign(frame.segmentCount, 0);
        c.Counters.assign(frame.counterCount, 0);
        c.Places.assign(liberafx::gpu_work::stripPlaceWords(c.Capacity), 0);
        c.PointRows = {float4(frame.pointRows[0], frame.pointRows[1], frame.pointRows[2], frame.pointRows[3]),
            float4(frame.pointRows[4], frame.pointRows[5], frame.pointRows[6], frame.pointRows[7]),
            float4(frame.pointRows[8], frame.pointRows[9], frame.pointRows[10], frame.pointRows[11])};
        g = &c;
        for (auto d = 0u; d < frame.dispatchCount; ++d)
            for (auto repeat = 0u; repeat < frame.dispatches[d].repeat; ++repeat)
                if (!dispatch(frame.dispatches[d].kernel, frame.dispatches[d].rule)) return LIBERA_INVALID_ARGUMENT;
        const auto used = std::min<uint>(c.Counters[0], k.pointCapacity);
        points.resize(static_cast<std::size_t>(used) * 12);
        for (auto index = 0u; index < used * 3; ++index)
            std::memcpy(points.data() + index * 4, &c.Points[index].x, sizeof(float) * 4);
        readback = {};
        readback.structSize = sizeof readback;
        readback.counterCount = static_cast<std::uint32_t>(c.Counters.size());
        readback.counters = c.Counters.data();
        readback.points = points.data();
        readback.pointFloats = points.size();
        return LIBERA_OK;
    }

private:
    std::uint64_t random_ = 0x634;
};
