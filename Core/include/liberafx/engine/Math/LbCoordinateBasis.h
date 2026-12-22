#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <array>

namespace liberafx {

// Effects use metres, X right, Y up, Z forward. Each signed axis says where
// the corresponding effect axis points in the host. Colours and arbitrary
// numeric vectors are never implicitly treated as spatial values.
struct CoordinateBasis final {
    std::array<int, 3> axes{1, 2, 3};
    double unitsPerMetre = 1;
    static auto unity() noexcept -> CoordinateBasis { return {}; }
    static auto unreal() noexcept -> CoordinateBasis { return {{2, 3, 1}, 100}; }
    static auto godot() noexcept -> CoordinateBasis { return {{1, 2, -3}, 1}; }
};
enum class SpatialValueKind : unsigned {
    Position = 0, Vector = 1, Direction = 2, Normal = 3,
    AngularVector = 4, Transform = 5, CanonicalDrawTransform = 6,
    Rotation = 7, // #375 a quaternion x, y, z, w: axes and handedness
    Length = 8    // #375 1 to 4 numbers, each a distance: units only
};
// How many numbers a value of this kind may have; false for a kind there is not.
inline constexpr auto validSpatialWidth(SpatialValueKind kind, std::size_t width) noexcept -> bool
{
    switch (kind) {
    case SpatialValueKind::Position: case SpatialValueKind::Vector: case SpatialValueKind::Direction:
    case SpatialValueKind::Normal: case SpatialValueKind::AngularVector: return width == 3;
    case SpatialValueKind::Transform: case SpatialValueKind::CanonicalDrawTransform: return width == 16;
    case SpatialValueKind::Rotation: return width == 4;
    case SpatialValueKind::Length: return width >= 1 && width <= 4;
    }
    return false;
}
// The kinds a game sends: all but a draw's own transform.
inline constexpr auto hostSpatialKind(SpatialValueKind kind) noexcept -> bool
{
    return static_cast<unsigned>(kind) <= 8 && kind != SpatialValueKind::CanonicalDrawTransform;
}
LIBERA_RUNTIME_CORE_API auto validCoordinateBasis(const CoordinateBasis& basis) noexcept -> bool;
// #162: a shared effect world converts its Fields, queries and physics events with one basis; engines compare each
// host's basis with it and warn when they differ (one world = one basis).
inline auto sameCoordinateBasis(const CoordinateBasis& left, const CoordinateBasis& right) noexcept -> bool
{
    return left.axes == right.axes && left.unitsPerMetre == right.unitsPerMetre;
}
// Row-major, column-vector matrices. Transform converts by conjugation;
// CanonicalDrawTransform converts a draw of canonical vertices by left multiplication.
// Vector includes units (velocity/acceleration/displacement); Direction does not.
// Failure leaves out unchanged. Source and destination may alias.
LIBERA_RUNTIME_CORE_API auto convertCoordinates(const CoordinateBasis& basis,
    SpatialValueKind kind, bool toHost, const double* source, std::size_t width,
    double* out) noexcept -> Result;
// #367: the host-to-effect side of one checked basis, built once for many values. Gives what convertCoordinates gives.
struct HostToEffect final {
    explicit HostToEffect(const CoordinateBasis& basis) noexcept : metresPerUnit(1 / basis.unitsPerMetre)
    {
        for (auto i = 0; i < 3; ++i)
        {
            source[i] = (basis.axes[i] < 0 ? -basis.axes[i] : basis.axes[i]) - 1;
            sign[i] = basis.axes[i] < 0 ? -1.0 : 1.0;
            mirror *= sign[i];
        }
        for (auto i = 0; i < 3; ++i)
            for (auto j = i + 1; j < 3; ++j)
                if (source[i] > source[j]) mirror = -mirror;
    }
    // scale: metresPerUnit for a position or a vector, 1 for a direction, mirror for the x, y, z of a quaternion.
    template <typename Value> void turn(const Value* host, double scale, double out[3]) const noexcept
    {
        const double x = host[source[0]], y = host[source[1]], z = host[source[2]];
        out[0] = x * sign[0] * scale;
        out[1] = y * sign[1] * scale;
        out[2] = z * sign[2] * scale;
    }
    int source[3]{};
    double sign[3]{};
    double mirror = 1; // -1 between a left-handed and a right-handed host
    double metresPerUnit;
};
// #375 the other way, for the world ports of a material (docs/design/material-axes.md): gpu-instance-parameters does the same.
struct EffectToHost final {
    explicit EffectToHost(const CoordinateBasis& basis) noexcept : unitsPerMetre(static_cast<float>(basis.unitsPerMetre))
    {
        const auto map = HostToEffect{basis};
        for (auto i = 0; i < 3; ++i) axes[map.source[i]][i] = static_cast<float>(map.sign[i]);
    }
    // value is turned in place. units: a way in metres; else a direction, whose length stays.
    void turn(float value[3], bool units) const noexcept
    {
        const float x = value[0], y = value[1], z = value[2], scale = units ? unitsPerMetre : 1.0f;
        for (auto axis = 0; axis < 3; ++axis) value[axis] = (axes[axis][0] * x + axes[axis][1] * y + axes[axis][2] * z) * scale;
    }
    // The same turn in four numbers, as gpu-instance-parameters reads it: for each host axis the effect's axis (1-3) with its sign,
    // then the factor. rows: three rows (stride floats apart) that hold a basis: one axis times the units in each.
    static void code(const float* rows, std::size_t stride, bool units, float out[4]) noexcept
    {
        out[3] = 1;
        for (auto row = std::size_t{}; row < 3; ++row)
            for (auto column = std::size_t{}; column < 3; ++column)
            {
                const auto value = rows[row * stride + column];
                const auto size = value < 0 ? -value : value;
                // A basis holds one number a row; what rounding left in the other places is far below the half.
                if (size * 2 <= rowSize(rows + row * stride)) continue;
                out[row] = static_cast<float>(column + 1) * (value < 0 ? -1.0f : 1.0f);
                if (units) out[3] = size;
            }
    }
    void code(bool units, float out[4]) const noexcept
    {
        code(&axes[0][0], 3, false, out);
        if (units) out[3] = unitsPerMetre;
    }
    float axes[3][3]{}; // host x, y, z from effect x, y, z
    float unitsPerMetre;

private:
    static auto rowSize(const float* row) noexcept -> float
    {
        auto size = 0.0f;
        for (auto i = 0; i < 3; ++i) size += row[i] < 0 ? -row[i] : row[i];
        return size;
    }
};
// #162: an effect-space value the effect hands out (a Game I/O output, a root value, a debug Matrix), relative to the
// instance origin O as every effect output is (#144 stage 5), in host world coordinates: the basis converts it once
// and a Position or a Transform gets O (hostOrigin, host coordinates; null = the world origin). Vector, Direction and
// Normal only turn (and scale) with the basis, a Rotation turns and a Length scales. Same rules as convertCoordinates otherwise.
inline auto effectToWorld(const CoordinateBasis& basis, SpatialValueKind kind, const double* effect, std::size_t width,
    const double* hostOrigin, double* out) noexcept -> Result
{
    const auto result = convertCoordinates(basis, kind, true, effect, width, out);
    if (result != Result::Ok || !hostOrigin) return result;
    if (kind == SpatialValueKind::Position)
        for (auto axis = 0; axis < 3; ++axis) out[axis] += hostOrigin[axis];
    else if (kind == SpatialValueKind::Transform || kind == SpatialValueKind::CanonicalDrawTransform)
        for (auto axis = 0; axis < 3; ++axis) out[axis * 4 + 3] += hostOrigin[axis];
    return result;
}
}
