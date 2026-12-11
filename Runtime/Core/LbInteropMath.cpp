#include "LbInteropInternal.h"
#include "liberafx/LbInteropMath.h"
#include "liberafx/math/LbMathDeterminism.h"

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_math_determinism_check(LiberaMathDeterminismReport* report)
{
    if (!report) return LIBERA_INVALID_ARGUMENT;
    const auto result = liberafx::math::checkMathDeterminism();
    report->functions = result.functions;
    report->operations = result.operations;
    report->expectedFunctions = result.expectedFunctions;
    report->expectedOperations = result.expectedOperations;
    report->contractionOff = result.contractionOff ? 1u : 0u;
    report->matches = result.matches ? 1u : 0u;
    return LIBERA_OK;
}
