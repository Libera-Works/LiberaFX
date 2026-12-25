#include "LbBuiltinNodesInternal.h"
#include "LbDelayNode.h"
#include "LbVmFormulaNode.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "../Math/ScalarNodes/LbFastMathNodes.h"
#include "../Particles/LbPointSetNodes.h"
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
                                       scalar_node_detail::kLbFastMathNodeCount + 1 + cpu_particle_detail::kLbHostPointSetNodeCount>{};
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
        const auto scalarNodes = std::array<CustomNodeDescriptor, builtin_node_detail::kLbScalarNodeCount>{
            vm_formula::descriptor<vm_formula::Mod>(48), vm_formula::descriptor<vm_formula::Frac>(49), vm_formula::descriptor<vm_formula::Ceil>(50),
            vm_formula::descriptor<vm_formula::Exp>(51), vm_formula::descriptor<vm_formula::Exp2>(52), vm_formula::descriptor<vm_formula::Smoothstep>(53),
            vm_formula::descriptor<vm_formula::InverseLerp>(54), vm_formula::descriptor<vm_formula::Saturate>(55), vm_formula::descriptor<vm_formula::Step>(56),
            vm_formula::descriptor<vm_formula::Truncate>(57), vm_formula::descriptor<vm_formula::Ease>(58)};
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
        // #448 Ease with chosen speeds at its start and end.
        nodes[offset++] = vm_formula::descriptor<vm_formula::EaseSpeeds>(66);
        // #534 Point Set nodes of the Effect Graph, Spawnable Groups and Emissions.
        append(cpu_particle_detail::hostPointSetNodeDescriptors());
        return nodes;
    }();
    count = descriptors.size();
    return descriptors.data();
}
} // namespace liberafx
