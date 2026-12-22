#pragma once

// #139 draw placement rules every adapter shared (docs/design/sort-order.md, bounds.md): the sort offset of a
// renderer's rank inside its Sort Group, and the bounds box a renderer's draw is culled and sorted with. Pairs with
// the Target and Bounds of a draw description (LbDrawDescription.h).
//
// Host transforms as in LbFrameInputs.h: row-major 4x4, column vectors, host axes and units.

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbFrameInputs.h"

#include <array>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::host {

// Draws of one Sort Group stack by rank: each rank moves the sort point 1 mm toward the viewer.
inline constexpr double kLbSortStackMetres = 0.001;

// The sort distance offset of a rank, in host units (subtract it from the distance to the camera, or move the sort
// point that far toward the camera).
inline auto sortOffset(std::uint32_t order, const CoordinateBasis& basis) noexcept -> double
{
    return static_cast<double>(order) * kLbSortStackMetres * (basis.unitsPerMetre > 0 ? basis.unitsPerMetre : 1.0);
}

struct Box final {
    std::array<double, 3> min{}, max{};
};

// The box a draw uses, in the draw instance's local space (host units):
//   Auto:   measured (the geometry's own box in instance space), grown by padding.
//   Fixed:  the description's box in the owner's frame (owner), its eight corners taken into instance space.
//   Camera: the same box centred in a frame at cameraPosition with world axes.
// Padding is metres on every side along each instance axis. False when instance is singular or the result is not
// finite. measured is ignored for Fixed and Camera.
LIBERA_RUNTIME_CORE_API auto resolveBounds(const draw::Bounds& bounds, const CoordinateBasis& basis,
    const HostTransform& owner, const std::array<double, 3>& cameraPosition, const HostTransform& instance,
    const Box& measured, Box& out) noexcept -> bool;

} // namespace liberafx::host
