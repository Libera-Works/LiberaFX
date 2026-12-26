#pragma once
// #581 What a calculation without a result gives, so that the effect plays on: the same as on the GPU. docs/design/one-vm-source.md
//   a formula (Core/Shared/Vm/Formulas.lsl, sines and roots of the table): 0 when an input or the result is not finite, or the
//       input is not allowed
//   a division by 0: 0 in that lane
//   a whole number that is too large: the nearest one
//   + - * and what is made of them (matrices): the infinity or NaN stays, also through moves and Selects. It becomes 0 where a
//       value leaves the program: an attribute, an output, the input of a node with a state or a Signal
// Nothing here runs while the values are good.
#include "LbVmReference.h"
#include "LbValueNoteTexts.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <cmath>
#include <cstddef>
#include <limits>

namespace liberafx::value_rules
{
// What is told when a calculation ends with this error; null for an error that is not one of a value.
auto noteOf(Result error) noexcept -> const ValueNoteText*;
// The operation by the rules above. Every word of the result record is written; the error says what was wrong.
auto evaluate(vm::LbVmOp op, const float* const* inputs, float* result) noexcept -> Result;

// A number where it leaves the program.
inline auto leaving(float value) noexcept -> float { return std::isfinite(value) ? value : 0.0f; }
inline void leave(float* values, std::size_t count) noexcept
{
    for (auto index = std::size_t{}; index < count; ++index) values[index] = leaving(values[index]);
}

// Where a curve is read: an endless time is the end of the curve and no number its start.
inline auto curveTime(double time) noexcept -> double
{
    constexpr auto far = static_cast<double>(std::numeric_limits<float>::max());
    return std::isfinite(time) ? time : time > 0 ? far : -far;
}
} // namespace liberafx::value_rules
