#pragma once

// Whether a Field is the same as in the frame before (docs/design/fluid-fill.md), from the words that the GPU reads (world_field::pack).

#include <cstddef>
#include <cstdint>

namespace liberafx::world_field {

// A number for Field `field`, the Fields behind it and the placement of the effect: the same words have the same number. What does not matter stays
// out: other Fields, where the data begins, and the clock unless the Field moves with it.
// 0: no number, as the Field is another one in every frame (particles, fluids, a simulation), or the words have no such Field.
[[nodiscard]] auto stampOf(const std::uint32_t* words, std::size_t count, std::int64_t field) noexcept -> std::uint64_t;

// One more word; never 0.
[[nodiscard]] constexpr auto stampWith(std::uint64_t stamp, std::uint32_t word) noexcept -> std::uint64_t
{
    const auto next = (stamp ^ word) * 1099511628211ull;
    return next != 0 ? next : 1;
}

} // namespace liberafx::world_field
