#pragma once
#include "liberafx/LbCoordinateBasis.h"
#include "liberafx/LbSpawnableHost.h"
#include <array>
#include <godot_cpp/variant/transform3d.hpp>
#include <cmath>
#include <limits>

namespace liberafx::godot_adapter {
// #144 stage 5 (large worlds): Core keeps every effect-space value relative to the instance origin O
// (SpawnableHost::origin, effect coordinates, fixed by the first Owner Matrix or the start). effectOrigin (null =
// zero) is added to the source's translation in double before the conversion, and anchor (host space, null = none)
// is subtracted from the converted translation in double before the single rounding to Godot's real_t, so a draw a
// million units away keeps its precision relative to the node it sits on (the sort anchor).
inline auto effectToHost(const CoordinateBasis& coordinates, const godot::Transform3D& source,
    godot::Transform3D& output, const double* effectOrigin = nullptr, const godot::Vector3* anchor = nullptr) -> Result {
    auto lanes = std::array<double, 16>{};
    for (auto row = 0u; row < 3; ++row) {
        for (auto column = 0u; column < 3; ++column) lanes[row * 4 + column] = source.basis[row][column];
        lanes[row * 4 + 3] = static_cast<double>(source.origin[row]) + (effectOrigin ? effectOrigin[row] : 0.0);
    }
    lanes[15] = 1;
    const auto result = convertCoordinates(coordinates, SpatialValueKind::CanonicalDrawTransform, true,
        lanes.data(), lanes.size(), lanes.data());
    if (result != Result::Ok) return result;
    if (anchor)
        for (auto row = 0u; row < 3; ++row) lanes[row * 4 + 3] -= static_cast<double>((*anchor)[row]);
    for (const auto value : lanes)
        if (std::abs(value) > std::numeric_limits<godot::real_t>::max()) return Result::NonFinite;
    output = godot::Transform3D(godot::Basis(
        godot::Vector3(lanes[0], lanes[4], lanes[8]),
        godot::Vector3(lanes[1], lanes[5], lanes[9]),
        godot::Vector3(lanes[2], lanes[6], lanes[10])), godot::Vector3(lanes[3], lanes[7], lanes[11]));
    return Result::Ok;
}

// The host's instance origin O in effect coordinates (zero until it is fixed). Read every frame: a pooled host that
// is acquired again gets a new one.
inline auto effectOriginOf(const SpawnableHost& host) -> std::array<double, 3> {
    auto origin = std::array<double, 3>{};
    if (host.origin(origin.data()) != Result::Ok) origin = {};
    return origin;
}
}
