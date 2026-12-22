#pragma once

// #144 reference evaluation of the VM operation table (LbVmOperations.generated.h). One operation at a time, scalar,
// in the exact order the design states. The interpreter, the batch kernels and the GPU are compared against it, and the
// determinism check hashes its results. docs/design/vm-typed-values.md.

#include "liberafx/engine/Vm/LbVmOperations.generated.h"

#include <cstddef>
#include <cstdint>

namespace liberafx::vm
{
// inputs: one pointer per operand, each holding the operand's words (kLbVmTypeWords). result: the operation's result
// record (kLbVmOperations[op].resultWords words, outputs at outputOffsets). Int32 travels as its bit pattern in a
// float word. Float division follows IEEE (the VM decides whether division by zero is an error). Returns false for
// an unknown operation and for an Int32 division by zero or overflow, which the VM reports as errors; the result is
// then all zero.
auto evaluateReference(LbVmOp op, const float* const* inputs, float* result) noexcept -> bool;

// #270 (docs/design/vm-speed.md C): one operation over `lanes` values laid out in columns (word w of lane p at
// in[input][w * stride + p], results likewise in out). Each lane gets exactly evaluateReference's result. Ok, or the
// first lane's error: Invalid (evaluateReference returned false) or NonFinite (a Float result word is an infinity or a
// NaN); lanes after it are not written. One kernel per operation, chosen when a program is decoded.
enum class LbColumnStatus : std::uint8_t { Ok, Invalid, NonFinite };
using LbColumnKernel = LbColumnStatus (*)(float* out, const float* const* in, std::size_t lanes, std::size_t stride) noexcept;
// nullptr for an unknown operation.
auto columnKernel(LbVmOp op) noexcept -> LbColumnKernel;

auto int32ToWord(std::int32_t value) noexcept -> float;
auto wordToInt32(float word) noexcept -> std::int32_t;
}
