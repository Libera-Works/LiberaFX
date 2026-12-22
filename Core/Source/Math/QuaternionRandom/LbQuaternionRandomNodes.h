#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>

namespace liberafx::quaternion_random_node_detail
{
constexpr auto kLbQuaternionRandomNodeCount = 16;
using QuaternionRandomNodeDescriptors = std::array<CustomNodeDescriptor, kLbQuaternionRandomNodeCount>;
auto quaternionRandomNodeDescriptors() noexcept -> const QuaternionRandomNodeDescriptors&;
}
