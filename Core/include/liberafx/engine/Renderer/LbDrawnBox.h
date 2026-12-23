#pragma once

// #413 what an editor's preview measures of a GPU draw (docs/design/bounds.md, "What the preview measures"): the box of everything
// it drew, in the space of its Bounds, so that the editor can tell how far the draw leaves them. The kernels gpu-draw-box and
// gpu-strip-box write it; a game never measures.

#include "liberafx/engine/Renderer/LbDrawPlacement.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace liberafx::host {

// Words of the kernels' Box buffer; all 0 before a dispatch.
inline constexpr std::uint32_t kLbDrawnBoxWords = 6;

// The box in those words. False when nothing was drawn.
LIBERA_RUNTIME_CORE_API auto decodeDrawnBox(const std::uint32_t* words, Box& out) noexcept -> bool;

// The affine rows from host places relative to origin (a place in the host's world) to the space that a Bounds box is
// given in: metres on effect axes, around the owner (Fixed, Auto) or around the camera (Camera). The inverse of what
// resolveBounds does with the box. False when the owner's transform has no inverse.
LIBERA_RUNTIME_CORE_API auto drawnBoxRows(draw::BoundsMode mode, const CoordinateBasis& basis, const HostTransform& owner,
    const std::array<double, 3>& cameraPosition, const std::array<double, 3>& origin, std::array<double, 12>& out) noexcept
    -> bool;

inline auto applyRows(const std::array<double, 12>& rows, const std::array<double, 3>& p) noexcept -> std::array<double, 3>
{
    auto out = std::array<double, 3>{};
    for (auto row = std::size_t{}; row < 3; ++row)
        out[row] = rows[row * 4] * p[0] + rows[row * 4 + 1] * p[1] + rows[row * 4 + 2] * p[2] + rows[row * 4 + 3];
    return out;
}

// Everything one draw drew since its effect began to play. nearCamera: the same around the place that the camera had each time: small
// beside box when the draw goes with the camera, which is what the mode Camera is for.
struct DrawnBoxSeen final {
    bool any = false;
    Box box, nearCamera;

    void add(const Box& drawn, const std::array<double, 3>& camera) noexcept
    {
        for (auto axis = std::size_t{}; axis < 3; ++axis) {
            const auto low = drawn.min[axis], high = drawn.max[axis];
            box.min[axis] = any ? std::min(box.min[axis], low) : low;
            box.max[axis] = any ? std::max(box.max[axis], high) : high;
            nearCamera.min[axis] = any ? std::min(nearCamera.min[axis], low - camera[axis]) : low - camera[axis];
            nearCamera.max[axis] = any ? std::max(nearCamera.max[axis], high - camera[axis]) : high - camera[axis];
        }
        any = true;
    }
};

} // namespace liberafx::host
