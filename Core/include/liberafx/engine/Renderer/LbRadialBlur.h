#pragma once

#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

// #556 The places that the radial blur goes out from (docs/design/post-process.md §10): where one camera sees them, and how the places
// of several effects come together. Adapters draw each place into the buffer Radial Blur with the shader radial-blur.
namespace liberafx::post_process
{
// One place as one camera sees it.
struct RadialBlurPoint final
{
    float u = .5f, v = .5f;  // 0 to 1 over the view, v down; outside of it too
    float reach = 0;         // in heights of the view; 0 = the whole screen
    float strength = 0;      // after every fade
    float length = .25f;     // part of the way to the centre
    float falloff = 1;
    float inner = 0;         // part of the reach, or of the view's height without a reach
    float softness = .5f;
    float spin = 0;          // radians
    float opacity = 1;
    float depth = 0;         // metres along the camera's Forward; 0 = nothing stands in front
    std::int32_t priority = 0;
    Mode mode = Mode::Blend;
};

// The camera that sees a place, in effect space (metres).
struct RadialBlurCamera final
{
    std::array<double, 16> matrix{}; // columns Right, Up, Forward and Position (renderViewFromHost)
    std::array<double, 4> projection{}; // as renderProjectionFromHost gives it
};

// A place in the world with the values of Modules.json, by PointValue.
struct RadialBlurSource final
{
    std::array<double, 3> place{}; // effect space
    double strength = 0;
    std::array<double, kLbPointValues> values{};
    RadialBlurSource() noexcept;
};

// False: this camera sees nothing of it. An Override also counts with strength 0, because it takes other places away.
LIBERA_RUNTIME_CORE_API bool seeRadialBlur(const RadialBlurSource& source, const RadialBlurCamera& camera, double weight,
    std::int32_t priority, Mode mode, RadialBlurPoint& out) noexcept;

// All places together, for the pass over the screen and for a material of a game that knows one centre only.
struct RadialBlurSummary final
{
    float opacity = 0;       // how much of the blurred picture covers the sharp one: the average, weighted by strength
    float strength = 0;      // the largest
    float u = .5f, v = .5f;  // the average, weighted by strength
};

// Takes away what an Override of a higher priority replaces and what has no strength left, times the Controller's weight, in place and
// in the same order.
LIBERA_RUNTIME_CORE_API RadialBlurSummary mergeRadialBlur(std::vector<RadialBlurPoint>& points, float weight) noexcept;

// What the shader radial-blur reads for a place: u, v, reach, strength; length, falloff, inner, softness; depth, sine and 1 - cosine of the
// turn, 0. The turn is spin x strength.
using RadialBlurRow = std::array<float, 12>;
static_assert(sizeof(RadialBlurRow) == 48); // also makes the type complete here, which MSVC wants before a call returns it (C4686)
LIBERA_RUNTIME_CORE_API RadialBlurRow radialBlurRow(const RadialBlurPoint& point) noexcept;
} // namespace liberafx::post_process
