#include "LbQuaternionRandomNodeSupport.h"

namespace liberafx::quaternion_random_node_detail
{
auto quaternionInverse(CustomNodeInvocation& call) noexcept -> Result
{
    auto status = validate(call, {4}, 4);
    if (status != Result::Ok)
    {
        return status;
    }
    auto result = math::LbQuaternion{};
    if (!math::inverseQuaternion(quaternionInput(call), result))
    {
        call.note = &value_notes::kLbRotation;
    }
    return output(call, result);
}
}
