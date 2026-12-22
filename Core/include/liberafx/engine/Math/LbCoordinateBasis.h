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
    AngularVector = 4, Transform = 5, CanonicalDrawTransform = 6
};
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
// #162: an effect-space value the effect hands out (a Game I/O output, a root value, a debug Matrix), relative to the
// instance origin O as every effect output is (#144 stage 5), in host world coordinates: the basis converts it once
// and a Position or a Transform gets O (hostOrigin, host coordinates; null = the world origin). Vector, Direction and
// Normal only turn (and scale) with the basis. Same rules as convertCoordinates otherwise.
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
