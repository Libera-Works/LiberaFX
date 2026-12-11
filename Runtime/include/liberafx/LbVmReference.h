#pragma once

// #144 reference evaluation of the VM operation table (LbVmOperations.generated.h). One operation at a time, scalar,
// in the exact order the design states. The interpreter, the batch kernels and the GPU are compared against it, and the
// determinism check hashes its results. docs/design/vm-typed-values.md.

#include "liberafx/LbVmOperations.generated.h"

#include <cstdint>

namespace liberafx::vm
{
// inputs: one pointer per operand, each holding the operand's words (kLbVmTypeWords). result: the operation's result
// record (kLbVmOperations[op].resultWords words, outputs at outputOffsets). Int32 travels as its bit pattern in a
// float word. Float division follows IEEE (the VM decides whether division by zero is an error). Returns false for
// an unknown operation and for an Int32 division by zero or overflow, which the VM reports as errors; the result is
// then all zero.
auto evaluateReference(LbVmOp op, const float* const* inputs, float* result) noexcept -> bool;

auto int32ToWord(std::int32_t value) noexcept -> float;
auto wordToInt32(float word) noexcept -> std::int32_t;
}
