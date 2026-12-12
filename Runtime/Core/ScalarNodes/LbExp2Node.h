#pragma once
#include "LbScalarNodeCommon.h"
#include "liberafx/math/LbDeterministicMath.h"

namespace liberafx::scalar_node_detail
{
inline auto exp2Value(CustomNodeInvocation& call) noexcept -> Result
{
    if (validate(call) != Result::Ok)
    {
        return Result::NonFinite;
    }
    return store(call, liberafx::math::deterministic::exp2(call.inputs[0]));
}
}
