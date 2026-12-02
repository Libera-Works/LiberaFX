#include "liberafx/LbFlexiblePlaneDraw.h"
#include "LbFlexiblePlaneFrame.h"
#include <cmath>
#include <cfloat>
#include <cstring>

namespace liberafx::flexible_plane {

auto finitePoint(const LibraFlexiblePoint& p) -> bool
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
        std::isfinite(p.width) && p.width >= 0 && std::isfinite(p.r) &&
        std::isfinite(p.g) && std::isfinite(p.b) && std::isfinite(p.a);
}
auto distinct(const LibraFlexiblePoint& a, const LibraFlexiblePoint& b) -> bool
{
    return length(subtract(position(a), position(b))) > 1e-6;
}
auto nextPoint(const LibraFlexiblePoint* points, uint32_t count, uint32_t current) -> uint32_t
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
auto validHistory(const LibraFlexibleHistory& history, const LibraFlexibleTimedPoint* storage) -> bool
{
    for (auto i = 0u; i < history.count; ++i)
    {
        if (!std::isfinite(storage[i].time) || !finitePoint(storage[i].point) ||
            (i && storage[i].time <= storage[i - 1].time))
        {
            return false;
        }
    }
    return history.count == 0 || storage[history.count - 1].time == history.lastTime;
}

auto generatePass(const LibraFlexiblePoint* points, uint32_t pointCount,
                  const LibraFlexiblePlaneOptions& options, uint32_t ribbonMode,
                  double total, uint32_t segmentCount,
                  LibraSpriteVertex* vertices, uint32_t* indices) -> bool
{
    auto emitPlane = [&](uint32_t planeIndex, uint32_t vertexOffset, uint32_t indexOffset) -> bool
    {
        auto previous = 0u;
        auto current = 0u;
        auto next = nextPoint(points, pointCount, current);
        auto distance = 0.0;
        auto vertexIndex = 0u;
        while (true)
        {
            auto p = position(points[current]);
            auto f = frame(points, previous, current, next < pointCount ? next : current, options);
            auto side = planeIndex == 0 ? f.side : normalized(cross(f.tangent, f.side));
            auto half = static_cast<double>(points[current].width) * 0.5;
            auto u = options.uvMode == 0 ? distance / total : distance / options.repeatLength;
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

using namespace liberafx::flexible_plane;

LibraResult LIBRA_INTEROP_CALL libra_flexible_plane_generate(
    const LibraFlexiblePoint* points, uint32_t pointCount, const LibraFlexiblePlaneOptions* options,
    LibraSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices,
    uint32_t indexCapacity, LibraFlexiblePlaneCounts* counts)
{
    return libra_flexible_plane_generate_ribbon(
        points, pointCount, options, 0, vertices, vertexCapacity, indices, indexCapacity, counts);
}

LibraResult LIBRA_INTEROP_CALL libra_flexible_plane_generate_ribbon(
    const LibraFlexiblePoint* points, uint32_t pointCount, const LibraFlexiblePlaneOptions* options,
    uint32_t ribbonMode, LibraSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LibraFlexiblePlaneCounts* counts)
{
    if (!counts)
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    *counts = {};
    if (!options || ribbonMode > 1 || pointCount > LIBRA_FLEXIBLE_MAX_POINTS || (pointCount && !points) ||
        options->facing > 1 || options->uvMode > 1 || !std::isfinite(options->upX) ||
        !std::isfinite(options->upY) || !std::isfinite(options->upZ) ||
        !std::isfinite(options->cameraX) || !std::isfinite(options->cameraY) ||
        !std::isfinite(options->cameraZ) || !std::isfinite(options->repeatLength) ||
        (options->uvMode == 1 && options->repeatLength <= 0))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    for (auto i = 0u; i < pointCount; ++i)
    {
        if (!finitePoint(points[i]))
        {
            return LIBRA_INVALID_ARGUMENT;
        }
    }
    if (pointCount < 2)
    {
        return LIBRA_OK;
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
        return LIBRA_OK;
    }
    if (!generatePass(points, pointCount, *options, ribbonMode, total, count, nullptr, nullptr))
    {
        return LIBRA_ARITHMETIC_OVERFLOW;
    }
    const auto planes = ribbonMode == 1 ? 2u : 1u;
    counts->vertices = count * 2 * planes;
    counts->indices = (count - 1) * 6 * planes;
    if (vertexCapacity < counts->vertices || indexCapacity < counts->indices ||
        !vertices || !indices)
    {
        return LIBRA_INSUFFICIENT_WORK;
    }
    generatePass(points, pointCount, *options, ribbonMode, total, count, vertices, indices);
    return LIBRA_OK;
}

void LIBRA_INTEROP_CALL libra_flexible_history_reset(LibraFlexibleHistory* history)
{
    if (history)
    {
        *history = {};
    }
}

LibraResult LIBRA_INTEROP_CALL libra_flexible_history_update(
    LibraFlexibleHistory* history, LibraFlexibleTimedPoint* storage, uint32_t capacity,
    double time, double maxAge, const LibraFlexiblePoint* point)
{
    if (!history || !storage || !point || capacity == 0 || capacity > LIBRA_FLEXIBLE_MAX_POINTS ||
        history->count > capacity || history->reserved != 0 || !std::isfinite(time) ||
        !std::isfinite(maxAge) || maxAge <= 0 || !finitePoint(*point) ||
        (history->count && (!std::isfinite(history->lastTime) || !validHistory(*history, storage))))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    auto sample = *point;
    if (history->count && time < history->lastTime)
    {
        history->count = 0;
    }
    auto removed = 0u;
    while (removed < history->count && time - storage[removed].time > maxAge)
    {
        ++removed;
    }
    if (removed)
    {
        history->count -= removed;
        std::memmove(storage, storage + removed, history->count * sizeof(*storage));
    }
    if (history->count && time == history->lastTime)
    {
        storage[history->count - 1] = {time, sample};
    }
    else
    {
        if (history->count == capacity)
        {
            --history->count;
            std::memmove(storage, storage + 1, history->count * sizeof(*storage));
        }
        storage[history->count++] = {time, sample};
    }
    history->lastTime = time;
    return LIBRA_OK;
}

LibraResult LIBRA_INTEROP_CALL libra_flexible_history_copy(
    const LibraFlexibleHistory* history, const LibraFlexibleTimedPoint* storage,
    uint32_t capacity, LibraFlexiblePoint* points, uint32_t pointCapacity, uint32_t* count)
{
    if (!history || !count || history->count > capacity || capacity > LIBRA_FLEXIBLE_MAX_POINTS ||
        history->reserved != 0 || (history->count && (!storage || !validHistory(*history, storage))))
    {
        return LIBRA_INVALID_ARGUMENT;
    }
    *count = history->count;
    if (pointCapacity < history->count || (history->count && !points))
    {
        return LIBRA_INSUFFICIENT_WORK;
    }
    for (auto i = 0u; i < history->count; ++i)
    {
        points[i] = storage[i].point;
    }
    return LIBRA_OK;
}
