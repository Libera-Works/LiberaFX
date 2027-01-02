#pragma once

// Spray and foam from the water of a Fluid 3D as Event Points (docs/design/fluid-spray.md, #399): the settings of one Point Set that
// reads the water, and the constants of the SDK module fluid-3d-surface-events. An engine binds the buffers and dispatches.

#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbFluid3D.h"

#include <array>
#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::gpu {

inline constexpr std::uint32_t kLbFluid3DEventBlock = 4; // cells of a block, an axis; a block makes at most one point a frame
inline constexpr float kLbFluid3DEventAmount = 5000, kLbFluid3DEventMaximumAmount = 1000000;
inline constexpr float kLbFluid3DEventFromSpeed = 1.25f, kLbFluid3DEventMinimumSpeed = .01f, kLbFluid3DEventMaximumSpeed = 1000;

// Water throws drops where it meets water of another speed within this part of the box's shortest side. A length, so grids agree.
inline constexpr float kLbFluid3DEventReach = .0625f;

struct Fluid3DEvents {
    std::uint32_t set = 0;                      // Point Set table index of the scope, 0..63
    float amount = kLbFluid3DEventAmount;       // points a second from a square metre of surface at full strength
    float fromSpeed = kLbFluid3DEventFromSpeed; // m/s, the least difference; full strength at twice this
    std::uint32_t foam = 0;                     // 1: where the water is churned, and it goes with the water; 0: drops where water meets water
};

// The constants of fluid-3d-surface-events, in its order.
struct alignas(16) Fluid3DEventConstants {
    std::array<float, 16> domainToEffect{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::array<std::uint32_t, 4> cells{};
    std::array<float, 4> domain{}, color{}, rule{};
};
static_assert(sizeof(Fluid3DEventConstants) == 128, "The constants fit Godot's push constant.");

// Blocks an axis: also the threads that the kernel needs.
inline auto fluid3DEventBlocks(const Fluid3DSettings& s) noexcept -> std::array<std::uint32_t, 3>
{
    const auto blocks = [](std::uint32_t cells) { return (cells + kLbFluid3DEventBlock - 1) / kLbFluid3DEventBlock; };
    return {blocks(s.width), blocks(s.height), blocks(s.depth)};
}

// The records a kernel run writes = the most points of a frame. Below 65536 for every grid that is allowed, thin ones too.
inline auto fluid3DEventPoints(const Fluid3DSettings& s) noexcept -> std::uint32_t
{
    const auto blocks = fluid3DEventBlocks(s);
    return blocks[0] * blocks[1] * blocks[2];
}

// Only water has a surface.
inline auto validFluid3DEvents(const Fluid3DSettings& s, const Fluid3DEvents& e) noexcept -> bool
{
    return s.model == 2 && e.set < 64 && e.foam <= 1 && e.amount >= 0 && e.amount <= kLbFluid3DEventMaximumAmount &&
        e.fromSpeed >= kLbFluid3DEventMinimumSpeed && e.fromSpeed <= kLbFluid3DEventMaximumSpeed;
}

// The constants of one frame. `seconds` is the time of all steps of the frame: 0 (paused, or no step) clears the records.
// `step` counts the fluid's steps since its start, so the same run gives the same points; `domainToEffect` is column-major,
// as in Fluid3DConstants; a box without volume throws nothing. False: the settings or a number are not valid.
LIBERA_RUNTIME_CORE_API auto makeFluid3DEvents(const Fluid3DSettings& settings, const Fluid3DEvents& events,
    const std::array<float, 16>& domainToEffect, double seconds, std::uint32_t instanceSeed, std::uint32_t step,
    Fluid3DEventConstants& out) noexcept -> bool;

} // namespace liberafx::gpu
