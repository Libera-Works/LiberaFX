#pragma once

// #144 cross-platform determinism check (docs/design/vm-typed-values.md, "Determinism rules", rule 4). Core runs every
// deterministic function and every VM table operation over a fixed set of inputs and hashes the result bits. The
// hashes must equal the golden values recorded when the library was written, on every platform, compiler and engine
// build. A mismatch means a build flag (fast-math, contraction) or a platform difference changed results.
// NaN results are hashed as one canonical NaN: only "is NaN" is promised, not the bit pattern.

#include "liberafx/engine/Vm/LbVmOperations.generated.h"

#include <cstdint>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::math
{
inline constexpr std::uint32_t kLbMathFunctionCount = 24;  // 0..16 accurate, 17..23 Fast (FSin family)

LIBERA_RUNTIME_CORE_API auto mathFunctionName(std::uint32_t index) noexcept -> const char*;
// FNV-1a 64 of one function's outputs over the fixed inputs.
LIBERA_RUNTIME_CORE_API auto mathFunctionDigest(std::uint32_t index) noexcept -> std::uint64_t;
// FNV-1a 64 of one table operation's result records (and success flags) over the fixed inputs.
auto vmOperationDigest(vm::LbVmOp op) noexcept -> std::uint64_t;

struct LbMathDeterminismReport final
{
    std::uint64_t functions = 0;        // combined digest of every function
    std::uint64_t operations = 0;       // combined digest of every table operation
    std::uint64_t expectedFunctions = 0;
    std::uint64_t expectedOperations = 0;
    bool contractionOff = false;        // a * b + c gave the unfused bits in float and double
    bool matches = false;               // everything above as expected
};
LIBERA_RUNTIME_CORE_API auto checkMathDeterminism() noexcept -> LbMathDeterminismReport;
}
