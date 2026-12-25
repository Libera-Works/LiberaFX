#pragma once
// #409: GpuTopologyInterpolate.lsl compiled as C++ (tests/cmake/ribbon.cmake), with the strip and spare shaders it needs,
// and its four kernels run as an engine dispatches them. Shared by the tests of the ribbon feature.
#include "../../../Source/Math/LbFloatPolicy.h"
#include "LbLslCpp.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace liberafx::gpu_reference
{
inline float distance(const float3& a, const float3& b) { return length(a - b); }
#include "GpuTopologyStrip.lsl.inl"
#include "RibbonMaterialValues.lsl.inl"
inline std::vector<float4> Points; // the points the draw reads
#define LIBERA_LOOP
#define LIBERA_LOAD(resource, index) resource.at(index)
#define LIBERA_STORE(resource, index, value) (resource.at(index) = (value))
#include "GpuRibbonSpare.lsl.inl"
namespace interpolate
{
inline std::vector<float4> BuiltPoints; // the new points are the ones the draw reads: Points above
inline std::vector<uint> BuiltSegments, BuiltCounters, Segments, Counters, Starts;
inline uint BuiltCapacity, PointCapacity, Pieces, Curve, Planes, ValueRows;
inline float FilterLength;
inline uint atomicAdd(uint& target, uint value)
{
    const auto old = target;
    target += value;
    return old;
}
#define LIBERA_DECLARATIONS
#define LIBERA_KERNELS
#define LIBERA_CONST(name) name
#define LIBERA_ATOMIC_ADD(resource, index, value) atomicAdd(resource.at(index), (value))
#include "GpuTopologyInterpolate.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS
#undef LIBERA_CONST
#undef LIBERA_ATOMIC_ADD

// Runs Begin, Place, Fill and Sides on the built buffers. backwards: the threads in the other order, so the strips change places.
inline void run(uint pieces, uint curve, float filterLength = 0.0f, uint valueRows = 0u, bool backwards = false)
{
    const auto poison = asfloat(0x7fc00000u);
    ValueRows = valueRows;
    BuiltCapacity = static_cast<uint>(BuiltSegments.size());
    PointCapacity = BuiltCapacity * pieces;
    Pieces = pieces;
    Curve = curve;
    Planes = 1;
    FilterLength = filterLength;
    Points.assign(PointCapacity * (3 + valueRows), float4(poison, poison, poison, poison));
    Segments.assign(PointCapacity, 0xeeeeeeeeu);
    Counters.assign(8, 0xeeeeeeeeu);
    Starts.assign(BuiltCapacity, 0xeeeeeeeeu);
    BeginMain(uint3(0, 0, 0));
    const auto threads = (BuiltCapacity + 63) / 64 * 64;
    for (auto t = 0u; t < threads; ++t) PlaceMain(uint3(backwards ? threads - 1 - t : t, 0, 0));
    for (auto t = 0u; t < threads; ++t) FillMain(uint3(backwards ? threads - 1 - t : t, 0, 0));
    for (auto t = 0u; t < threads; ++t) SidesMain(uint3(t, 0, 0));
}
}
#undef LIBERA_LOOP
#undef LIBERA_LOAD
#undef LIBERA_STORE

// GpuTopologyDraw's corner of the segment a to a + 1 (end 0 or 1), with the identity for its matrices.
struct Corner
{
    float3 position, side, tangent;
    float width;
    float leftReach, rightReach; // #412: how far the two corners are from the point: half the width, less in a tight bend
};
// A point with a Width Direction (#494) has its own side and is not held.
inline Corner corner(uint a, uint end, uint plane, uint curvePieces, uint facing, const float3& camera, const float3& up)
{
    const auto place = [](uint i) { return Points.at(i * 3u).xyz(); };
    const auto i = a + end;
    const auto strip = Points.at(i * 3u + 2u);
    const auto first = LiberaTopologyStripFirst(strip), last = asuint(strip.w);
    const auto closed = LiberaTopologyStripClosed(strip);
    const auto given = LiberaTopologyStripUnpackWidth(asuint(strip.y));
    const auto slanted = length(given) > 0.000001f;
    if (slanted) curvePieces = 1u;
    const auto reach = LiberaTopologyStripReach(i, first, curvePieces);
    const auto direction = LiberaTopologyStripDirection(place(LiberaTopologyStripBefore(i, first, last, closed, reach)), place(i),
        place(LiberaTopologyStripAfter(i, first, last, closed, reach)), place(a + 1u) - place(a));
    const float3 host = place(i);
    const auto tangent = LiberaTopologyStripSafeNormal(direction, float3(1.0f, 0.0f, 0.0f));
    const auto reference = facing == 1u ? camera - host : facing == 2u ? camera : up;
    const auto spare = LiberaTopologyStripParallel(tangent, reference) ? LiberaTopologyStripUnpackSpare(asuint(strip.y)) : float3(0, 0, 0);
    auto side = LiberaTopologyStripSide(tangent, reference, spare, plane);
    if (curvePieces > 1u)
    {
        float t;
        const auto link = LiberaTopologyStripLink(i, first, last, closed, curvePieces, t);
        side = LiberaTopologyStripHold(side, tangent, reference,
            LiberaTopologyStripGuide(place(link.x), place(link.y), place(link.z), place(link.w), t), plane);
    }
    if (slanted) side = LiberaTopologyStripGiven(given, tangent, plane);
    const auto half = 0.5f * Points.at(i * 3u).w;
    const auto along = LiberaTopologyStripFacing(side, tangent, reference, plane);
    const auto held = [&](const float3& across)
    {
        if (slanted) return half;
        auto reach = half;
        for (const auto ahead : {false, true})
        {
            const auto m = ahead ? LiberaTopologyStripAfter(i, first, last, closed, 1u) : LiberaTopologyStripBefore(i, first, last, closed, 1u);
            const auto own = LiberaTopologyStripReach(m, first, curvePieces);
            const auto before = place(LiberaTopologyStripBefore(m, first, last, closed, own)), after = place(LiberaTopologyStripAfter(m, first, last, closed, own));
            const auto link = host - place(m);
            const auto away = LiberaTopologyStripAway(ahead ? after : before, place(m), ahead ? before : after, link, !closed && m == (ahead ? last : first));
            reach = LiberaTopologyStripHeld(reach, across, along, link, away);
        }
        return reach;
    };
    return {host, side, tangent, Points.at(i * 3u).w, held(-side), held(side)};
}
}
