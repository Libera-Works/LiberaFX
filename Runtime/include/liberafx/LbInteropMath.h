#ifndef LIBERAFX_INTEROP_MATH_H
#define LIBERAFX_INTEROP_MATH_H

/* #144 cross-platform determinism check (docs/design/vm-typed-values.md, "Determinism rules"). Runs Core's
   deterministic math functions and every VM table operation over fixed inputs and compares the result bits with the
   golden values recorded when the library was written. An engine build whose flags (fast-math, FMA contraction) or
   platform change the results reports matches = 0. Takes a few milliseconds; call it from tests, not per frame. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaMathDeterminismReport {
    uint64_t functions;          /* combined digest of the deterministic math functions */
    uint64_t operations;         /* combined digest of the VM table operations */
    uint64_t expectedFunctions;
    uint64_t expectedOperations;
    uint32_t contractionOff;     /* 1 when a * b + c gave the unfused bits in float and double */
    uint32_t matches;            /* 1 when every value above is as expected */
} LiberaMathDeterminismReport;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_math_determinism_check(LiberaMathDeterminismReport* report);

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaMathDeterminismReport) == 40 && LIBERA_INTEROP_ALIGNOF(LiberaMathDeterminismReport) == 8);
#endif

#ifdef __cplusplus
}
#endif

#endif
