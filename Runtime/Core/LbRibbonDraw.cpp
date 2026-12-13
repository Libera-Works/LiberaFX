#include "liberafx/LbRibbonDraw.h"
#include "LbRibbonFrame.h"
#include "liberafx/LbRibbonUv.h"
#include "LbRibbonTrail.h"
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

auto generatePass(const LiberaRibbonPoint* points, uint32_t pointCount,
                  const LiberaRibbonOptions& options, uint32_t ribbonMode,
                  double total, uint32_t segmentCount,
                  LiberaSpriteVertex* vertices, uint32_t* indices, const float* normals) -> bool
{
    auto emitPlane = [&](uint32_t planeIndex, uint32_t vertexOffset, uint32_t indexOffset) -> bool
    {
        auto previous = 0u;
        auto current = 0u;
        auto next = nextPoint(points, pointCount, current);
        auto distance = 0.0;
        auto vertexIndex = 0u;
        auto previousSide = Vec3{};
        while (true)
        {
            auto p = position(points[current]);
            auto f = frame(points, previous, current, next < pointCount ? next : current, options, normals, &previousSide);
            previousSide = f.side;
            auto side = planeIndex == 0 ? f.side : normalized(cross(f.tangent, f.side));
            auto half = static_cast<double>(points[current].width) * 0.5;
            auto u = ribbonU(options, distance, total);
            auto left = Vec3{p.x - side.x * half, p.y - side.y * half, p.z - side.z * half};
            auto right = Vec3{p.x + side.x * half, p.y + side.y * half, p.z + side.z * half};
            if (!validFloat(u) || !validFloat(left.x) || !validFloat(left.y) || !validFloat(left.z) ||
                !validFloat(right.x) || !validFloat(right.y) || !validFloat(right.z))
            {
                return false;
            }
            if (vertices)
            {
                const auto& c = points[current];
                const auto vBase = vertexOffset + vertexIndex;
                vertices[vBase] = {static_cast<float>(left.x), static_cast<float>(left.y),
                    static_cast<float>(left.z), static_cast<float>(u), 0, c.r, c.g, c.b, c.a};
                vertices[vBase + 1] = {static_cast<float>(right.x), static_cast<float>(right.y),
                    static_cast<float>(right.z), static_cast<float>(u), 1, c.r, c.g, c.b, c.a};
                if (vertexIndex)
                {
                    auto index = indexOffset + (vertexIndex / 2 - 1) * 6;
                    indices[index] = vBase - 2;
                    indices[index + 1] = vBase - 1;
                    indices[index + 2] = vBase;
                    indices[index + 3] = vBase;
                    indices[index + 4] = vBase - 1;
                    indices[index + 5] = vBase + 1;
                }
            }
            vertexIndex += 2;
            if (next == pointCount)
            {
                break;
            }
            distance += length(subtract(position(points[next]), p));
            previous = current;
            current = next;
            next = nextPoint(points, pointCount, current);
        }
        return true;
    };
    if (!emitPlane(0, 0, 0))
    {
        return false;
    }
    if (ribbonMode == 1 && !emitPlane(1, segmentCount * 2, (segmentCount - 1) * 6))
    {
        return false;
    }
    return true;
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
    using namespace liberafx::ribbon;
    if (pointCount == 0)
    {
        return LIBERA_OK;
    }
    if (!points || !tangents)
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
    // The same walk as generatePass: a point that repeats its predecessor takes that point's direction.
    auto previous = 0u;
    auto current = 0u;
    auto next = nextPoint(points, pointCount, current);
    while (true)
    {
        const auto tangent = tangentAt(points, previous, current, next < pointCount ? next : current);
        for (auto index = current; index < next && index < pointCount; ++index)
        {
            tangents[index * 3] = static_cast<float>(tangent.x);
            tangents[index * 3 + 1] = static_cast<float>(tangent.y);
            tangents[index * 3 + 2] = static_cast<float>(tangent.z);
        }
        if (next >= pointCount)
        {
            break;
        }
        previous = current;
        current = next;
        next = nextPoint(points, pointCount, current);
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
    using namespace liberafx::ribbon;
    if (!counts)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *counts = {};
    if (!options || ribbonMode > 1 || pointCount > LIBERA_RIBBON_MAX_POINTS || (pointCount && !points) ||
        options->facing > 2 || !validUvOptions(*options) || !std::isfinite(options->upX) ||
        !std::isfinite(options->upY) || !std::isfinite(options->upZ) ||
        !std::isfinite(options->cameraX) || !std::isfinite(options->cameraY) ||
        !std::isfinite(options->cameraZ))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    for (auto i = 0u; i < pointCount; ++i)
    {
        if (!finitePoint(points[i]) || normals && (!std::isfinite(normals[i * 3]) ||
            !std::isfinite(normals[i * 3 + 1]) || !std::isfinite(normals[i * 3 + 2])))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
    }
    if (pointCount < 2)
    {
        return LIBERA_OK;
    }
    auto count = 1u;
    auto total = 0.0;
    auto current = 0u;
    while (true)
    {
        auto next = nextPoint(points, pointCount, current);
        if (next == pointCount)
        {
            break;
        }
        total += length(subtract(position(points[next]), position(points[current])));
        ++count;
        current = next;
    }
    if (count < 2)
    {
        return LIBERA_OK;
    }
    if (!generatePass(points, pointCount, *options, ribbonMode, total, count, nullptr, nullptr, normals))
    {
        return LIBERA_ARITHMETIC_OVERFLOW;
    }
    const auto planes = ribbonMode == 1 ? 2u : 1u;
    counts->vertices = count * 2 * planes;
    counts->indices = (count - 1) * 6 * planes;
    if (vertexCapacity < counts->vertices || indexCapacity < counts->indices ||
        !vertices || !indices)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    generatePass(points, pointCount, *options, ribbonMode, total, count, vertices, indices, normals);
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
