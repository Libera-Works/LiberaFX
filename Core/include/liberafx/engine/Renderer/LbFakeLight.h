#pragma once

// #150 (docs/design/light-renderer.md section 7.6) how large the sum of the fake lights is against the picture of a camera.
// Every engine draws the sum itself; this rule is shared, so one value of FakeLightResolution means the same everywhere.

#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::draw {

inline constexpr std::uint32_t kLbFakeLightSmallest = 4; // the sum has at least 1/4 of the width and height

// n: the sum has 1/n of the width and height of the picture, 1 to kLbFakeLightSmallest; 0: the resolution is refused.
// resolution: the wanted ratio; the nearest whole step is taken, of two equally near ones the larger sum. 0 is automatic:
// about 540 lines, from the pixels that the camera really renders. previous: the n that this camera has now, or 0; an
// automatic n only changes when the size is clearly past the limit, so a render size that moves does not switch it to and fro.
LIBERA_RUNTIME_CORE_API auto fakeLightStep(double resolution, std::uint32_t width, std::uint32_t height, std::uint32_t previous) noexcept
    -> std::uint32_t;

} // namespace liberafx::draw
