#pragma once

// #349 what draw::BoxLightSelection answers (LbWorldLights.h): the lights of Light Renderers that reach a box.

#include <array>
#include <cstdint>

namespace liberafx::draw {

inline constexpr std::uint32_t kLbBoxLights = 4;

// Along the axes of the box and in its metres; the first `count` are on, the others are all 0.
struct BoxLights final {
    std::uint32_t count = 0;
    std::array<std::array<float, 4>, kLbBoxLights> places{}; // xyz in the box (0 .. size), w radius
    std::array<std::array<float, 4>, kLbBoxLights> colors{}; // rgb linear at one metre of the box, with the fade; w 0
};

} // namespace liberafx::draw
