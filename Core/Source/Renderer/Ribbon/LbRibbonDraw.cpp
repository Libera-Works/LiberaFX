#include "liberafx/LiberaFX.h"
#include "LbRibbonFrame.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include "LbRibbonTrail.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstring>

namespace liberafx::ribbon {

auto finitePoint(const LiberaRibbonPoint& p) -> bool
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
        std::isfinite(p.width) && p.width >= 0 && std::isfinite(p.r) &&
        std::isfinite(p.g) && std::isfinite(p.b) && std::isfinite(p.a);
}
auto distinct(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) -> bool
{
    return length(subtract(position(a), position(b))) > 1e-6;
}
auto nextPoint(const LiberaRibbonPoint* points, uint32_t count, uint32_t current) -> uint32_t
{
    auto next = current + 1;
    while (next < count && !distinct(points[current], points[next]))
    {
        ++next;
    }
    return next;
}
auto validFloat(double value) -> bool
{
    return std::isfinite(value) && std::abs(value) <= FLT_MAX;
}
auto validHistory(const LiberaRibbonHistory& history, const LiberaRibbonTimedPoint* storage) -> bool
{
    for (auto i = 0u; i < history.count; ++i)
    {
        if (!std::isfinite(storage[i].time) || !finitePoint(storage[i].point) ||
            (i && storage[i].time <= storage[i - 1].time))
        {
            return false;
        }
    }
    return (history.count == 0 || storage[history.count - 1].time == history.lastTime) &&
        (history.flags & ~static_cast<uint32_t>(LIBERA_RIBBON_HISTORY_HEAD)) == 0 &&
        (history.flags == 0 || history.count >= 2) && std::isfinite(history.emitted) && history.emitted >= 0;
}
auto validLimits(const LiberaRibbonHistoryLimits& limits) -> bool
{
    return std::isfinite(limits.maxAge) && limits.maxAge > 0 && std::isfinite(limits.maxLength) &&
        limits.maxLength >= 0 && std::isfinite(limits.minDistance) && limits.minDistance >= 0;
}
// Drops the first removed points of the history, adding the length between them to emitted.
void dropOldest(LiberaRibbonHistory& history, LiberaRibbonTimedPoint* storage, uint32_t removed)
{
    if (!removed) return;
    for (auto index = 0u; index < removed && index + 1 < history.count; ++index)
        history.emitted += liberafx::ribbon_trail::pointDistance(storage[index].point, storage[index + 1].point);
    history.count -= removed;
    std::memmove(storage, storage + removed, history.count * sizeof(*storage));
    if (history.count < 2) history.flags = 0;
}

// #186: the strip's distinct points (a point that repeats its predecessor is skipped). A closed strip of at least
// three distinct points is a ring: its last point is dropped when it repeats the first, and the walk wraps around.
// Returns the ring flag actually used (fewer than three distinct points never close).
auto distinctPoints(const LiberaRibbonPoint* points, uint32_t pointCount, bool closed, uint32_t* order,
    uint32_t& count, uint32_t* seam = nullptr) -> bool
{
    count = 0;
    if (seam) *seam = pointCount;
    if (pointCount == 0) return false;
    auto current = 0u;
    while (current < pointCount)
    {
        order[count++] = current;
        current = nextPoint(points, pointCount, current);
    }
    if (!closed) return false;
    const auto last = order[count - 1];
    if (count >= 2 && !distinct(points[last], points[order[0]])) --count;
    if (count >= 3)
    {
        if (seam && order[count - 1] != last) *seam = last;
        return true;
    }
    // Too few to close: the open walk again.
    count = 0;
    for (current = 0u; current < pointCount; current = nextPoint(points, pointCount, current)) order[count++] = current;
    return false;
}

// One plane of the strip: a ring of two vertices per distinct point (plus the seam ring of a closed strip, the first
// ring again with U at the full length) and one quad per segment.
auto generatePass(const LiberaRibbonPoint* points, const uint32_t* order, uint32_t count, bool ring,
                  const LiberaRibbonOptions& options, uint32_t ribbonMode, double total,
                  LiberaSpriteVertex* vertices, uint32_t* indices, const StripAxes& axes, float* surfaceNormals) -> bool
{
    const auto rings = ring ? count + 1u : count;
    auto emitPlane = [&](uint32_t planeIndex, uint32_t vertexOffset, uint32_t indexOffset) -> bool
    {
        auto distance = 0.0;
        auto tangentOf = [&](uint32_t k)
        {
            return tangentAt(points, k > 0 ? order[k - 1] : ring ? order[count - 1] : order[0], order[k],
                k + 1 < count ? order[k + 1] : ring ? order[0] : order[k]);
        };
        // A Normal settles its own side (as GpuTopologyRender's Frame does), so only a facing reference looks ahead.
        auto previousSide = length(axisAt(axes.normals, order[0])) > 1e-12 ? Vec3{}
            : leadingSide(count, referenceAt(points, order[0], options, nullptr), tangentOf);
        auto previousPlaneSide = Vec3{}; // #301: this plane's side at the previous point
        for (auto k = 0u; k < rings; ++k)
        {
            const auto seam = ring && k == count;
            const auto current = order[seam ? 0u : k];
            const auto previous = k > 0 && !seam ? order[k - 1] : ring ? order[count - 1] : order[0];
            const auto next = k + 1 < count ? order[k + 1] : ring ? order[0] : order[k];
            auto p = position(points[current]);
            auto u = ribbonU(options, distance, total);
            LiberaSpriteVertex left{}, right{};
            auto surface = Vec3{};
            if (seam)
            {
                // The seam ring is the first ring again (same corners and color): only U runs on.
                left = vertices ? vertices[vertexOffset] : left;
                right = vertices ? vertices[vertexOffset + 1] : right;
            }
            else
            {
                auto f = frame(points, previous, current, next, options, axes, &previousSide);
                previousSide = f.side;
                auto side = planeIndex == 0 ? f.side : normalized(cross(f.tangent, f.side));
                // #301: the cross ribbon's second plane keeps its sign along the strip as the first does (a fold back
                // reverses the tangent, which would turn tangent x side over and twist the quad into a bow-tie).
                if (planeIndex == 1 && length(previousPlaneSide) > 1e-12 && frameDot(side, previousPlaneSide) < 0)
                {
                    side = {-side.x, -side.y, -side.z};
                }
                previousPlaneSide = side;
                surface = normalized(cross(side, f.tangent));
                if (f.given && frameDot(surface, f.reference) < 0) surface = {-surface.x, -surface.y, -surface.z}; // #494: any sign faces the reference, as on the GPU
                if (length(surface) == 0) surface = {0, 0, 1}; // a width direction along the strip: as on the GPU
                auto half = static_cast<double>(points[current].width) * 0.5;
                // #412: in a tight bend a corner stops at the line across the strip at a neighbouring point; the end of an
                // open strip holds nobody, it gives way itself.
                const auto before = ring || k >= 2, after = ring || k + 2 < count; // whether a neighbour can hold the corners
                const auto facing = !before && !after ? Vec3{}
                    : normalized(planeIndex == 1 || parallel(f.tangent, f.reference) ? cross(side, f.tangent) : f.reference);
                const auto at = [&](uint32_t index) { return position(points[order[index % count]]); };
                const auto held = [&](Vec3 outward)
                {
                    auto reach = half;
                    if (f.given) return reach; // #494: the author's own edge
                    if (before) reach = heldReach(reach, outward, facing, at(k + count - 2), at(k + count - 1), p);
                    if (after) reach = heldReach(reach, outward, facing, at(k + 2), at(k + 1), p);
                    return reach;
                };
                const auto leftReach = held({-side.x, -side.y, -side.z}), rightReach = held(side);
                auto l = Vec3{p.x - side.x * leftReach, p.y - side.y * leftReach, p.z - side.z * leftReach};
                auto r = Vec3{p.x + side.x * rightReach, p.y + side.y * rightReach, p.z + side.z * rightReach};
                // The picture is cut there, not squeezed.
                const auto leftV = leftReach < half ? static_cast<float>(0.5 - 0.5 * (leftReach / half)) : 0.0f;
                const auto rightV = rightReach < half ? static_cast<float>(0.5 + 0.5 * (rightReach / half)) : 1.0f;
                if (!validFloat(l.x) || !validFloat(l.y) || !validFloat(l.z) ||
                    !validFloat(r.x) || !validFloat(r.y) || !validFloat(r.z))
                {
                    return false;
                }
                const auto& c = points[current];
                left = {static_cast<float>(l.x), static_cast<float>(l.y), static_cast<float>(l.z), 0, leftV, c.r, c.g, c.b, c.a};
                right = {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z), 0, rightV, c.r, c.g, c.b, c.a};
            }
            if (!validFloat(u))
            {
                return false;
            }
            if (vertices)
            {
                const auto vBase = vertexOffset + k * 2;
                left.u = right.u = static_cast<float>(u);
                vertices[vBase] = left;
                vertices[vBase + 1] = right;
                if (surfaceNormals)
                {
                    auto* out = surfaceNormals + std::size_t{vBase} * 3;
                    const float ofPoint[3] = {static_cast<float>(surface.x), static_cast<float>(surface.y), static_cast<float>(surface.z)};
                    const auto* from = seam ? surfaceNormals + std::size_t{vertexOffset} * 3 : ofPoint;
                    std::copy_n(from, 3, out);
                    std::copy_n(from, 3, out + 3);
                }
                if (k)
                {
                    auto index = indexOffset + (k - 1) * 6;
                    indices[index] = vBase - 2;
                    indices[index + 1] = vBase - 1;
                    indices[index + 2] = vBase;
                    indices[index + 3] = vBase;
                    indices[index + 4] = vBase - 1;
                    indices[index + 5] = vBase + 1;
                }
            }
            if (k + 1 < rings)
            {
                distance += length(subtract(position(points[k + 1 < count ? order[k + 1] : order[0]]), p));
            }
        }
        return true;
    };
    if (!emitPlane(0, 0, 0))
    {
        return false;
    }
    if (ribbonMode == 1 && !emitPlane(1, rings * 2, (rings - 1) * 6))
    {
        return false;
    }
    return true;
}

// The checks of a strip's arguments, before anything is computed.
auto validStrip(const LiberaRibbonPoint* points, uint32_t pointCount, const StripAxes& axes, const LiberaRibbonOptions& options,
    uint32_t ribbonMode, uint32_t stripFlags) -> bool
{
    if (ribbonMode > 1 || pointCount > LIBERA_RIBBON_MAX_POINTS || (pointCount && !points) ||
        (stripFlags & ~LIBERA_RIBBON_STRIP_FLAGS) != 0 ||
        options.facing > 2 || !validUvOptions(options) || !std::isfinite(options.upX) ||
        !std::isfinite(options.upY) || !std::isfinite(options.upZ) ||
        !std::isfinite(options.cameraX) || !std::isfinite(options.cameraY) ||
        !std::isfinite(options.cameraZ))
    {
        return false;
    }
    const auto finiteAxis = [](Vec3 axis) { return std::isfinite(axis.x) && std::isfinite(axis.y) && std::isfinite(axis.z); };
    for (auto i = 0u; i < pointCount; ++i)
    {
        if (!finitePoint(points[i]) || !finiteAxis(axisAt(axes.normals, i)) || !finiteAxis(axisAt(axes.widthDirections, i)))
        {
            return false;
        }
    }
    return true;
}

// The walk of a valid strip: its distinct points and its length. count < 2: it draws nothing.
struct StripWalk final
{
    uint32_t order[LIBERA_RIBBON_MAX_POINTS];
    uint32_t count;
    bool ring;
    double total;
};

void walkStrip(const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, StripWalk& walk)
{
    walk.count = 0;
    walk.ring = false;
    walk.total = 0.0;
    if (pointCount < 2) return;
    walk.ring = distinctPoints(points, pointCount, (stripFlags & LIBERA_RIBBON_STRIP_CLOSED) != 0, walk.order, walk.count);
    for (auto k = 0u; k + 1 < walk.count; ++k)
    {
        walk.total += length(subtract(position(points[walk.order[k + 1]]), position(points[walk.order[k]])));
    }
    if (walk.ring)
    {
        walk.total += length(subtract(position(points[walk.order[0]]), position(points[walk.order[walk.count - 1]])));
    }
}

auto stripCounts(const StripWalk& walk, uint32_t ribbonMode) -> LiberaRibbonCounts
{
    auto counts = LiberaRibbonCounts{};
    if (walk.count < 2) return counts;
    const auto planes = ribbonMode == 1 ? 2u : 1u;
    const auto rings = walk.ring ? walk.count + 1u : walk.count;
    counts.vertices = rings * 2 * planes;
    counts.indices = (rings - 1) * 6 * planes;
    return counts;
}

auto writeStrip(const LiberaRibbonPoint* points, uint32_t pointCount, const StripAxes& axes, const LiberaRibbonOptions& options,
    uint32_t ribbonMode, uint32_t stripFlags, LiberaSpriteVertex* vertices, uint32_t* indices, float* surfaceNormals, LiberaRibbonCounts& counts) -> LiberaResult
{
    counts = {};
    if (!validStrip(points, pointCount, axes, options, ribbonMode, stripFlags)) return LIBERA_INVALID_ARGUMENT;
    StripWalk walk;
    walkStrip(points, pointCount, stripFlags, walk);
    if (walk.count < 2) return LIBERA_OK;
    if (!generatePass(points, walk.order, walk.count, walk.ring, options, ribbonMode, walk.total, vertices, indices, axes, surfaceNormals))
        return LIBERA_ARITHMETIC_OVERFLOW;
    counts = stripCounts(walk, ribbonMode);
    return LIBERA_OK;
}
}

// The entry points open liberafx::ribbon inside their bodies, never at file scope: Unreal may compile several
// Core files as one unity translation unit, and a file-scope using-directive would leak into the next file.
LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate(
    const LiberaRibbonPoint* points, uint32_t pointCount, const LiberaRibbonOptions* options,
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices,
    uint32_t indexCapacity, LiberaRibbonCounts* counts)
{
    return libera_ribbon_generate_ribbon(
        points, pointCount, options, 0, vertices, vertexCapacity, indices, indexCapacity, counts);
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_tangents(
    const LiberaRibbonPoint* points, uint32_t pointCount, float* tangents)
{
    return libera_ribbon_tangents_strip(points, pointCount, 0, tangents);
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_tangents_strip(
    const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, float* tangents)
{
    using namespace liberafx::ribbon;
    if (pointCount == 0)
    {
        return LIBERA_OK;
    }
    if (!points || !tangents || pointCount > LIBERA_RIBBON_MAX_POINTS || (stripFlags & ~LIBERA_RIBBON_STRIP_FLAGS) != 0)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    for (auto i = 0u; i < pointCount; ++i)
    {
        if (!finitePoint(points[i]))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
    }
    // The same walk as generatePass: a point that repeats its predecessor takes that point's direction; on a ring the
    // first and last points see each other, and a last point that repeats the first takes the first's direction.
    uint32_t order[LIBERA_RIBBON_MAX_POINTS];
    auto count = 0u, seam = pointCount;
    const auto ring = distinctPoints(points, pointCount, (stripFlags & LIBERA_RIBBON_STRIP_CLOSED) != 0, order, count,
        &seam);
    for (auto k = 0u; k < count; ++k)
    {
        const auto current = order[k];
        const auto previous = k > 0 ? order[k - 1] : ring ? order[count - 1] : current;
        const auto next = k + 1 < count ? order[k + 1] : ring ? order[0] : current;
        const auto tangent = tangentAt(points, previous, current, next);
        const auto end = k + 1 < count ? order[k + 1] : seam;
        for (auto index = current; index < end; ++index)
        {
            tangents[index * 3] = static_cast<float>(tangent.x);
            tangents[index * 3 + 1] = static_cast<float>(tangent.y);
            tangents[index * 3 + 2] = static_cast<float>(tangent.z);
        }
    }
    for (auto index = seam; index < pointCount; ++index)
    {
        // A last point that repeats the first is the seam: it has the first point's direction.
        for (auto lane = 0u; lane < 3u; ++lane) tangents[index * 3 + lane] = tangents[lane];
    }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_ribbon(
    const LiberaRibbonPoint* points, uint32_t pointCount, const LiberaRibbonOptions* options,
    uint32_t ribbonMode, LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts)
{
    return libera_ribbon_generate_ribbon_normals(points, pointCount, nullptr, options, ribbonMode, vertices,
        vertexCapacity, indices, indexCapacity, counts);
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_ribbon_normals(
    const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals, const LiberaRibbonOptions* options,
    uint32_t ribbonMode, LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts)
{
    return libera_ribbon_generate_strip(points, pointCount, normals, nullptr, options, ribbonMode, 0, vertices, vertexCapacity,
        indices, indexCapacity, nullptr, counts);
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_strip(
    const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals, const float* widthDirections,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, uint32_t stripFlags, LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, float* surfaceNormals, LiberaRibbonCounts* counts)
{
    using namespace liberafx::ribbon;
    if (!counts)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *counts = {};
    const auto axes = StripAxes{normals, widthDirections};
    if (!options || !validStrip(points, pointCount, axes, *options, ribbonMode, stripFlags)) return LIBERA_INVALID_ARGUMENT;
    StripWalk walk;
    walkStrip(points, pointCount, stripFlags, walk);
    if (walk.count < 2)
    {
        return LIBERA_OK;
    }
    // The first pass writes nothing: the caller's storage does not change when a corner overflows.
    if (!generatePass(points, walk.order, walk.count, walk.ring, *options, ribbonMode, walk.total, nullptr, nullptr, axes, nullptr))
    {
        return LIBERA_ARITHMETIC_OVERFLOW;
    }
    *counts = stripCounts(walk, ribbonMode);
    if (vertexCapacity < counts->vertices || indexCapacity < counts->indices ||
        !vertices || !indices)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    generatePass(points, walk.order, walk.count, walk.ring, *options, ribbonMode, walk.total, vertices, indices, axes, surfaceNormals);
    return LIBERA_OK;
}

uint32_t LIBERA_INTEROP_CALL libera_ribbon_uv_repeats(uint32_t uvMode)
{
    return liberafx::ribbon::tiled(uvMode) ? 1u : 0u;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_strip_rings(
    const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, uint32_t* rings, uint32_t capacity,
    uint32_t* count)
{
    using namespace liberafx::ribbon;
    if (!count) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    if (pointCount > LIBERA_RIBBON_MAX_POINTS || (pointCount && !points) || (stripFlags & ~LIBERA_RIBBON_STRIP_FLAGS) != 0)
        return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < pointCount; ++index)
        if (!finitePoint(points[index])) return LIBERA_INVALID_ARGUMENT;
    if (pointCount < 2) return LIBERA_OK;
    uint32_t order[LIBERA_RIBBON_MAX_POINTS];
    auto distinctCount = 0u;
    const auto ring = distinctPoints(points, pointCount, (stripFlags & LIBERA_RIBBON_STRIP_CLOSED) != 0, order, distinctCount);
    if (distinctCount < 2) return LIBERA_OK;
    *count = distinctCount + (ring ? 1u : 0u);
    if (capacity < *count || !rings) return LIBERA_INSUFFICIENT_WORK;
    for (auto index = 0u; index < distinctCount; ++index) rings[index] = order[index];
    if (ring) rings[distinctCount] = order[0];
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_ribbon_history_reset(LiberaRibbonHistory* history)
{
    if (history)
    {
        *history = {};
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_history_update(
    LiberaRibbonHistory* history, LiberaRibbonTimedPoint* storage, uint32_t capacity,
    double time, const LiberaRibbonHistoryLimits* limits, const LiberaRibbonPoint* point)
{
    using namespace liberafx::ribbon;
    if (!history || !storage || !point || !limits || capacity == 0 || capacity > LIBERA_RIBBON_MAX_POINTS ||
        history->count > capacity || !std::isfinite(time) || !validLimits(*limits) || !finitePoint(*point) ||
        !validHistory(*history, storage) || (history->count && !std::isfinite(history->lastTime)))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto sample = *point;
    if (history->count && time < history->lastTime)
    {
        *history = {};
    }
    auto removed = 0u;
    while (removed < history->count && time - storage[removed].time > limits->maxAge)
    {
        ++removed;
    }
    dropOldest(*history, storage, removed);
    if (history->count && time == history->lastTime)
    {
        storage[history->count - 1] = {time, sample};
    }
    else
    {
        // Min Distance: the newest point follows the source until it is that far from the committed point before it.
        const auto head = (history->flags & LIBERA_RIBBON_HISTORY_HEAD) != 0;
        const auto committed = history->count - (head ? 1u : 0u);
        const auto follows = committed > 0 && limits->minDistance > 0 &&
            liberafx::ribbon_trail::pointDistance(storage[committed - 1].point, sample) < limits->minDistance;
        if (head)
        {
            storage[history->count - 1] = {time, sample}; // the head moves on, or stays as a committed point
        }
        else
        {
            if (history->count == capacity) dropOldest(*history, storage, 1);
            storage[history->count++] = {time, sample};
        }
        history->flags = follows && history->count >= 2 ? static_cast<uint32_t>(LIBERA_RIBBON_HISTORY_HEAD) : 0u;
    }
    const auto cut = liberafx::ribbon_trail::cutToLength(storage, history->count, nullptr, limits->maxLength, history->emitted);
    if (cut)
    {
        history->count -= cut;
        std::memmove(storage, storage + cut, history->count * sizeof(*storage));
        if (history->count < 2) history->flags = 0;
    }
    history->lastTime = time;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_ribbon_history_copy(
    const LiberaRibbonHistory* history, const LiberaRibbonTimedPoint* storage,
    uint32_t capacity, LiberaRibbonPoint* points, uint32_t pointCapacity, uint32_t* count)
{
    using namespace liberafx::ribbon;
    if (!history || !count || history->count > capacity || capacity > LIBERA_RIBBON_MAX_POINTS ||
        (history->count && !storage) || !validHistory(*history, storage))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *count = history->count;
    if (pointCapacity < history->count || (history->count && !points))
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    for (auto i = 0u; i < history->count; ++i)
    {
        points[i] = storage[i].point;
    }
    return LIBERA_OK;
}
