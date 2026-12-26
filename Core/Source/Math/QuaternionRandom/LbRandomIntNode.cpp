#include "LbQuaternionRandomNodeSupport.h"

namespace liberafx::quaternion_random_node_detail
{
auto randomInt(CustomNodeInvocation& call) noexcept -> Result
{
    auto status = validate(call, {1, 1, 1, 1, 1}, 1);
    if (status != Result::Ok)
    {
        return status;
    }
    auto seed = std::uint32_t{}, sampleIndex = std::uint32_t{}, streamBase = std::uint32_t{};
    if (!randomInputs(call, 4, seed, sampleIndex, streamBase))
    {
        return Result::InvalidArgument;
    }
    const auto low = wholeInput(call, 2, -2147483648.0, 2147483647.0), high = wholeInput(call, 3, -2147483648.0, 2147483647.0);
    return output(call, std::array<double, 1>{static_cast<double>(math::randomInteger(
        seed, sampleIndex, static_cast<std::int32_t>(low), static_cast<std::int32_t>(high), streamBase))});
}
}
