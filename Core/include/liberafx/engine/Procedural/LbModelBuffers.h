#pragma once
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/renderer/Procedural.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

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

// Turns the finished vertices of Core into those of a host: its axes and units, moved by -pivot, so that the transform of an
// instance places the model by its pivot. The same numbers as convertCoordinates gives for each value.
// Core's faces point along (b - a) x (c - a). frontAlongNormal false: the host shows the other side of such a triangle
// (in a space of the same hand), so its winding is turned.
class ModelWriter final
{
public:
    ModelWriter(const CoordinateBasis& basis, bool frontAlongNormal) noexcept
        : turn_(basis), units_(basis.unitsPerMetre), swaps_((turn_.mirror > 0) != frontAlongNormal)
    {
    }

    // What differs from the last write. The pivot can move alone.
    auto changed(const LiberaProceduralModelView& view) const noexcept -> ModelChange
    {
        auto change = ModelChange{};
        change.size = view.vertexCount != vertexCount_ || view.indexCount != indexCount_;
        change.vertices = change.size || view.vertexRevision != vertexRevision_ || pivotOf(view) != pivot_;
        change.triangles = change.size || view.indexRevision != indexRevision_;
        return change;
    }

    // vertices has room for view.vertexCount, indices for view.indexCount. indices may be null when the triangles did not change.
    auto write(const LiberaProceduralModelView& view, LiberaProceduralModelVertex* vertices, std::uint32_t* indices) noexcept
        -> ModelBounds
    {
        pivot_ = pivotOf(view);
        const auto mirror = static_cast<float>(turn_.mirror);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            auto vertex = view.vertices[i];
            turned(vertex.position, units_);
            for (auto axis = 0; axis < 3; ++axis) vertex.position[axis] -= pivot_[axis];
            turned(vertex.normal, 1);
            turned(vertex.tangent, 1);
            vertex.tangent[3] *= mirror;
            vertices[i] = vertex;
        }
        if (indices != nullptr)
        {
            for (auto i = 0u; i + 2 < view.indexCount; i += 3)
            {
                const auto* corner = view.indices + i;
                const auto valid = corner[0] < view.vertexCount && corner[1] < view.vertexCount && corner[2] < view.vertexCount;
                indices[i] = valid ? corner[0] : 0;
                indices[i + 1] = valid ? corner[swaps_ ? 2 : 1] : 0;
                indices[i + 2] = valid ? corner[swaps_ ? 1 : 2] : 0;
            }
        }
        vertexCount_ = view.vertexCount;
        indexCount_ = view.indexCount;
        vertexRevision_ = view.vertexRevision;
        indexRevision_ = view.indexRevision;
        return measure(view, vertices);
    }

    auto pivot() const noexcept -> const std::array<float, 3>& { return pivot_; }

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
    std::array<float, 3> pivot_{};
    std::uint32_t vertexCount_ = 0, indexCount_ = 0;
    std::uint64_t vertexRevision_ = 0, indexRevision_ = 0;
};
}
