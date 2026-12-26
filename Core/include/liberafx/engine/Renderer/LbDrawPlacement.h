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
#include <cstddef>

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

// Places in the host's world: an array and how many there are.
struct Places final {
    const std::array<double, 3>* data = nullptr;
    std::size_t count = 0;
    auto begin() const noexcept { return data; }
    auto end() const noexcept { return data + count; }
};

// The box a draw uses, in the draw instance's local space (host units):
//   Auto:   measured (the geometry's own box in instance space), grown by padding.
//   Fixed:  the description's box in the owner's frame (owner), its eight corners taken into instance space.
//   Camera: the same box centred in a frame at a camera with world axes, around all of cameras: one draw may serve several views
//           (split screen, a scene capture; #571). A camera that is not finite does not count.
// axes takes the effect's axes and metres to the host's (axesOf). Padding is metres on every side along each instance axis. False when
// instance is singular, Camera has no camera, or the result is not finite. measured is ignored for Fixed and Camera.
LIBERA_RUNTIME_CORE_API auto resolveBounds(const draw::Bounds& bounds, const HostTransform& axes, const HostTransform& owner,
    Places cameras, const HostTransform& instance, const Box& measured, Box& out) noexcept -> bool;

// The effect's axes and metres in the host's: no place, no owner.
LIBERA_RUNTIME_CORE_API auto axesOf(const CoordinateBasis& basis) noexcept -> HostTransform;

} // namespace liberafx::host
