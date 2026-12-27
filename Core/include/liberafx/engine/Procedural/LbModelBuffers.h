#pragma once
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/renderer/Procedural.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace liberafx::procedural_adapter {

// #394: what an engine writes when a Procedural Model has changed, for the vertex and index buffers that it keeps. A model
// moves without a new size: only another definition or other points give other counts.
struct ModelChange
{
    bool size = false;      // other counts: new buffers
    bool vertices = false;  // positions, normals, colours or the pivot
    bool triangles = false; // the corners of the triangles
    explicit operator bool() const noexcept { return size || vertices || triangles; }
};

// The box of the vertices that a triangle uses, and the distance of the farthest one from its middle. Host units, from the pivot.
struct ModelBounds
{
    std::array<float, 3> low{}, high{};
    float radius = 0;
};

// What the buffers of a host hold of a model. All zero: nothing yet.
struct ModelWritten
{
    std::uint64_t vertexRevision = 0, indexRevision = 0;
    std::uint32_t vertexCount = 0, indexCount = 0;
    std::array<float, 3> pivot{}; // host units; what the vertices were moved by
};

// Turns the finished vertices of Core into those of a host: its axes and units, moved by -pivot, so that the transform of an
// instance places the model by its pivot. The same numbers as convertCoordinates gives for each value.
// Core's faces point along (b - a) x (c - a). frontAlongNormal false: the host shows the other side of such a triangle
// (in a space of the same hand), so its winding is turned.
class ModelWriter final
{
public:
    ModelWriter(const CoordinateBasis& basis, bool frontAlongNormal, const ModelWritten& written = {}) noexcept
        : turn_(basis), units_(basis.unitsPerMetre), swaps_((turn_.mirror > 0) != frontAlongNormal), written_(written)
    {
    }

    // What differs from the last write. The pivot can move alone.
    auto changed(const LiberaProceduralModelView& view) const noexcept -> ModelChange
    {
        auto change = ModelChange{};
        change.size = view.vertexCount != written_.vertexCount || view.indexCount != written_.indexCount;
        change.vertices = change.size || view.vertexRevision != written_.vertexRevision || pivotOf(view) != written_.pivot;
        change.triangles = change.size || view.indexRevision != written_.indexRevision;
        return change;
    }

    // Gives put(index, vertex) every vertex, for a host with a vertex format of its own.
    template <class Put> void writeVertices(const LiberaProceduralModelView& view, Put&& put) noexcept
    {
        written_.pivot = pivotOf(view);
        const auto mirror = static_cast<float>(turn_.mirror);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            auto vertex = view.vertices[i];
            turned(vertex.position, units_);
            for (auto axis = 0; axis < 3; ++axis) vertex.position[axis] -= written_.pivot[axis];
            turned(vertex.normal, 1);
            turned(vertex.tangent, 1);
            vertex.tangent[3] *= mirror;
            put(i, static_cast<const LiberaProceduralModelVertex&>(vertex));
        }
        written_.vertexCount = view.vertexCount;
        written_.vertexRevision = view.vertexRevision;
    }

    // Gives put(index, corner) the corners of every triangle. A triangle with a vertex that there is not becomes a point.
    template <class Put> void writeTriangles(const LiberaProceduralModelView& view, Put&& put) noexcept
    {
        for (auto i = 0u; i + 2 < view.indexCount; i += 3)
        {
            const auto* corner = view.indices + i;
            const auto valid = corner[0] < view.vertexCount && corner[1] < view.vertexCount && corner[2] < view.vertexCount;
            put(i, valid ? corner[0] : 0);
            put(i + 1, valid ? corner[swaps_ ? 2 : 1] : 0);
            put(i + 2, valid ? corner[swaps_ ? 1 : 2] : 0);
        }
        written_.indexCount = view.indexCount;
        written_.indexRevision = view.indexRevision;
    }

    // The box that Core gives with the view, in the host (a negated axis swaps its two ends). Without the radius.
    auto box(const LiberaProceduralModelView& view) const noexcept -> ModelBounds
    {
        const auto pivot = pivotOf(view);
        auto bounds = ModelBounds{{view.boundsMin[0], view.boundsMin[1], view.boundsMin[2]}, {view.boundsMax[0], view.boundsMax[1], view.boundsMax[2]}, 0};
        turned(bounds.low.data(), units_);
        turned(bounds.high.data(), units_);
        for (auto axis = 0; axis < 3; ++axis)
        {
            bounds.low[axis] -= pivot[axis];
            bounds.high[axis] -= pivot[axis];
            if (bounds.low[axis] > bounds.high[axis]) std::swap(bounds.low[axis], bounds.high[axis]);
        }
        return bounds;
    }

    // vertices has room for view.vertexCount, indices for view.indexCount. indices may be null when the triangles did not change.
    auto write(const LiberaProceduralModelView& view, LiberaProceduralModelVertex* vertices, std::uint32_t* indices) noexcept
        -> ModelBounds
    {
        writeVertices(view, [vertices](std::uint32_t i, const LiberaProceduralModelVertex& vertex) { vertices[i] = vertex; });
        if (indices != nullptr) writeTriangles(view, [indices](std::uint32_t i, std::uint32_t corner) { indices[i] = corner; });
        written_.indexCount = view.indexCount;
        written_.indexRevision = view.indexRevision;
        return measure(view, vertices);
    }

    auto pivot() const noexcept -> const std::array<float, 3>& { return written_.pivot; }
    auto written() const noexcept -> const ModelWritten& { return written_; }

private:
    void turned(float* value, double scale) const noexcept
    {
        double host[3];
        for (auto axis = 0; axis < 3; ++axis) host[turn_.source[axis]] = value[axis] * turn_.sign[axis] * scale;
        for (auto axis = 0; axis < 3; ++axis) value[axis] = static_cast<float>(host[axis]);
    }
    auto pivotOf(const LiberaProceduralModelView& view) const noexcept -> std::array<float, 3>
    {
        auto pivot = std::array<float, 3>{view.pivot[0], view.pivot[1], view.pivot[2]};
        turned(pivot.data(), units_);
        return pivot;
    }
    static auto measure(const LiberaProceduralModelView& view, const LiberaProceduralModelVertex* vertices) noexcept -> ModelBounds
    {
        auto bounds = ModelBounds{};
        if (view.vertexCount == 0 || view.indexCount < 3) return bounds;
        bounds.low.fill(std::numeric_limits<float>::max());
        bounds.high.fill(std::numeric_limits<float>::lowest());
        const auto each = [&](auto&& use) {
            for (auto i = 0u; i < view.indexCount; ++i)
                if (view.indices[i] < view.vertexCount) use(vertices[view.indices[i]].position);
        };
        each([&](const float* position) {
            for (auto axis = 0; axis < 3; ++axis)
            {
                bounds.low[axis] = std::min(bounds.low[axis], position[axis]);
                bounds.high[axis] = std::max(bounds.high[axis], position[axis]);
            }
        });
        if (bounds.low[0] > bounds.high[0]) return {};
        auto farthest = 0.0f;
        each([&](const float* position) {
            auto square = 0.0f;
            for (auto axis = 0; axis < 3; ++axis)
            {
                const auto way = position[axis] - (bounds.low[axis] + bounds.high[axis]) * 0.5f;
                square += way * way;
            }
            farthest = std::max(farthest, square);
        });
        bounds.radius = std::sqrt(farthest);
        return bounds;
    }

    HostToEffect turn_;
    double units_;
    bool swaps_;
    ModelWritten written_;
};
}
