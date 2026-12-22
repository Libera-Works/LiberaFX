#include "LbBuiltinNodesInternal.h"
#include "LbDelayNode.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "../Math/ScalarNodes/LbModuloNode.h"
#include "../Math/ScalarNodes/LbFractionNode.h"
#include "../Math/ScalarNodes/LbCeilNode.h"
#include "../Math/ScalarNodes/LbExpNode.h"
#include "../Math/ScalarNodes/LbExp2Node.h"
#include "../Math/ScalarNodes/LbSmoothstepNode.h"
#include "../Math/ScalarNodes/LbInverseLerpNode.h"
#include "../Math/ScalarNodes/LbSaturateNode.h"
#include "../Math/ScalarNodes/LbStepNode.h"
#include "../Math/ScalarNodes/LbTruncateNode.h"
#include "../Math/ScalarNodes/LbEaseNode.h"
#include "../Math/ScalarNodes/LbFastMathNodes.h"
#include <algorithm>
#include <array>
#include <cstddef>

namespace liberafx
{
auto builtinNodes(std::size_t& count) noexcept -> const CustomNodeDescriptor*
{
    static const auto descriptors = []
    {
        auto nodes = std::array<CustomNodeDescriptor, builtin_node_detail::kLbBuiltinNodeCount + 2 +
                                       scalar_node_detail::kLbFastMathNodeCount>{};
        auto offset = std::size_t{0};
        auto append = [&](const auto& source)
        {
            std::copy(source.begin(), source.end(), nodes.begin() + offset);
            offset += source.size();
        };

        append(builtin_node_detail::arithmeticNodeDescriptors());
        append(builtin_node_detail::signalNodeDescriptors());
        append(builtin_node_detail::lifetimeNodeDescriptors());
        append(builtin_node_detail::hostTimeNodeDescriptors());
        nodes[offset++] = makeDelayDescriptor();
        append(builtin_node_detail::forceNodeDescriptors());
        append(builtin_node_detail::phaseNodeDescriptors());
        using namespace scalar_node_detail;
        const auto scalarNodes = std::array<CustomNodeDescriptor, builtin_node_detail::kLbScalarNodeCount>{
            descriptor(48, 2, modulo), descriptor(49, 1, fraction), descriptor(50, 1, ceilValue),
            descriptor(51, 1, expValue), descriptor(52, 1, exp2Value), descriptor(53, 3, smoothstep),
            descriptor(54, 3, inverseLerp), descriptor(55, 1, saturate), descriptor(56, 2, step),
            descriptor(57, 1, truncate), descriptor(58, 2, ease)};
        append(scalarNodes);
        append(quaternion_random_node_detail::quaternionRandomNodeDescriptors());
        auto emitterCount = std::size_t{};
        auto emitters = cpuEmitterNodes(emitterCount);
        std::copy_n(emitters, emitterCount, nodes.begin() + offset);
        offset += emitterCount;
        // #109 quality nodes last, so the indices of the earlier nodes stay as they were.
        append(builtin_node_detail::qualityNodeDescriptors());
        // #166 noise nodes after them.
        append(noise_node_detail::noiseNodeDescriptors());
        // #167 Collide Plane / Sphere / Box.
        append(collide_node_detail::collideNodeDescriptors());
        // #144 Fast math nodes (FSin family).
        append(scalar_node_detail::fastMathNodeDescriptors());
        return nodes;
    }();
    count = descriptors.size();
    return descriptors.data();
}
} // namespace liberafx
