#pragma once

// #571 which draws a view may show: the box of every draw against every view, once for all engines (docs/design/culling-in-core.md §2 B).
// A pure function: no state, nothing allocated, any thread. An engine's render thread calls it with a snapshot of the boxes.
//
// It errs on one side only. A draw whose box touches a view is never left out, whatever the rounding and however far the boxes are from
// the origin; a draw just outside may stay. A box or a plane that is not finite, and a box whose min is above its max, count as in view.

#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::views {

inline constexpr std::uint32_t kLbMostViews = 64;

enum class BoxState : std::uint8_t {
    Normal = 0,
    Unknown = 1,    // no box that surely holds the draw: drawn
    Never = 2,      // the author's "Never": drawn
    AroundView = 3, // the box is given around the view's place (the mode Camera), so it is right for every view and after a camera cut
};

// One draw's box: engine units and axes, relative to the origin that the caller chose for the call. The caller subtracts it in double;
// rounding the result to float is part of what the test allows for.
struct DrawBox final { float min[3], max[3]; };

struct View final {
    // Four numbers for each plane, x y z d: a point p is inside when x*px + y*py + z*pz + d >= 0, relative to the same origin. The length of
    // the normal does not matter. Any number of planes: a view without a far plane leaves it out; none: everything is in view.
    const float* planes = nullptr;
    std::uint32_t planeCount = 0;
    float place[3]{}; // of the camera, for AroundView
};

struct Request final {
    std::uint32_t drawCount = 0, viewCount = 0;
    const DrawBox* boxes = nullptr;          // drawCount
    const BoxState* states = nullptr;        // drawCount; null: all Normal
    const std::uint64_t* mayDraw = nullptr;  // drawCount, bit v: view v draws it at all (LOD, layers, Render View); null: every view does
    const View* views = nullptr;             // viewCount, at most kLbMostViews
};

// The caller's arrays. Views for which mayDraw says the same of every draw share a group, and one list: what any of them sees.
struct Lists final {
    std::uint32_t* groupOfView = nullptr; // viewCount
    std::uint32_t* first = nullptr;       // viewCount: where a group's list begins in draws
    std::uint32_t* count = nullptr;       // viewCount: how long it is
    std::uint32_t* draws = nullptr;       // capacity: numbers of draws, in each list in the order of the request
    std::uint32_t capacity = 0;           // drawCount * viewCount is always enough
    std::uint32_t groupCount = 0;         // written
};

// Whether the box is in view. Any state but Normal and AroundView is.
LIBERA_RUNTIME_CORE_API auto inView(const DrawBox& box, BoxState state, const View& view) noexcept -> bool;

// InvalidArgument: an array is missing or there are too many views. InsufficientWork: capacity is too small. Nothing in lists counts then.
LIBERA_RUNTIME_CORE_API auto select(const Request& request, Lists& lists) noexcept -> Result;

} // namespace liberafx::views
