#pragma once
#include "LbScalarNodeCommon.h"
#include "liberafx/math/LbDeterministicMath.h"

namespace liberafx::scalar_node_detail
{
inline auto expValue(CustomNodeInvocation& call) noexcept -> Result
{
    if (validate(call) != Result::Ok)
    {
        return Result::NonFinite;
    }
    return store(call, liberafx::math::deterministic::exp(call.inputs[0]));
}
}
