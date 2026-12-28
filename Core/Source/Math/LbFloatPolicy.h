#pragma once

// #144 determinism rule 1 (docs/design/vm-typed-values.md): include this first in every Core source that does VM or
// typed math. Results must be bit-identical on every platform and compiler, so a multiply followed by an add must never
// become one fused multiply-add, and nothing may be evaluated in a wider type than written.
//
// The pragmas hold even when an engine compiles Core with its own flags (Unreal builds Core inside LiberaRuntimeCore).
// The build flags (/fp:precise, -ffp-contract=off -fno-fast-math, Unreal FPSemantics Precise) are the second line.
// GCC ignores the standard pragma, so GCC builds rely on -ffp-contract=off from Core/CMakeLists.txt.

#if defined(_M_FP_FAST)
#error "LIBERA FX Core must not be built with /fp:fast: results would differ between platforms (#144). Set /fp:precise."
#endif

#include <cfloat>
#include <limits>

#if defined(__clang__)
// Order matters: float_control(precise, on) also sets contraction back to "on". WebAssembly does not have it and warns (#407); its
// flag -fno-fast-math says the same.
#if !defined(__wasm__)
#pragma float_control(precise, on)
#endif
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma float_control(precise, on)
#pragma fp_contract(off)
#endif

#if defined(__FAST_MATH__)
#error "LIBERA FX Core must not be built with fast-math: results would differ between platforms (#144)."
#endif

static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559,
              "LIBERA FX Core needs IEEE 754 binary32 and binary64.");
static_assert(FLT_EVAL_METHOD == 0, "LIBERA FX Core needs float and double evaluated in their own precision (no x87).");
