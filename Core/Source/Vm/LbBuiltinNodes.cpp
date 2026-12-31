#include "LbBuiltinNodesInternal.h"
#include "LbDelayNode.h"
#include "LbVmFormulaNodes.generated.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "../Math/ScalarNodes/LbFastMathNodes.h"
#include "../Particles/LbPointSetNodes.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <tuple>

// The nodes of the CPU VM. Those that are a formula come from Core/Shared/Vm/Formulas.lsl (LbVmFormulaNodes.generated.h): a new one is written there and
// nowhere else in Core. By hand stay the nodes that are no formula of finite floats, one lane or one vector at a time:
//   Pi, 2 Pi                          no input, and a formula has at least one
//   Compose Vector 4                  floats become a vector
//   Signal, Life Time, Delay, Force,  Signals, state, or a value of the effect
//     time of the host, phase, quality
//   Quaternions, random numbers       several inputs of different widths; random numbers have whole numbers inside
//   Noise                             a seed and octaves that are whole numbers
//   Collide Plane, Sphere, Box        several outputs
//   Fast math (FSin and its family)   the functions are Core's own (LbFastMath.h)
//   Point Sets, emitters              they read what is outside of the program
namespace liberafx
{
auto builtinNodes(std::size_t& count) noexcept -> const CustomNodeDescriptor*
{
    static const auto descriptors = []
    {
        auto nodes = std::array<CustomNodeDescriptor, builtin_node_detail::kLbBuiltinNodeCount + std::tuple_size_v<decltype(vm_formula::formulaNodes())> + 2 + // cpuEmitterNodes
                                       scalar_node_detail::kLbFastMathNodeCount + cpu_particle_detail::kLbHostPointSetNodeCount>{};
        auto offset = std::size_t{0};
        auto append = [&](const auto& source)
        {
            std::copy(source.begin(), source.end(), nodes.begin() + offset);
            offset += source.size();
        };

        // The order from before the table was generated: the numbers 1 to 47 first, the later ones after the phase nodes.
        const auto formulas = vm_formula::formulaNodes();
        const auto plain = builtin_node_detail::plainNodeDescriptors();
        const auto later = std::find_if(formulas.begin(), formulas.end(), [](const auto& node) { return node.typeId[15] > 47; });
        const auto first = std::merge(formulas.begin(), later, plain.begin(), plain.end(), nodes.begin(),
            [](const auto& left, const auto& right) { return left.typeId[15] < right.typeId[15]; });
        offset = static_cast<std::size_t>(first - nodes.begin());
        append(builtin_node_detail::signalNodeDescriptors());
        append(builtin_node_detail::lifetimeNodeDescriptors());
        append(builtin_node_detail::hostTimeNodeDescriptors());
        nodes[offset++] = makeDelayDescriptor();
        append(builtin_node_detail::forceNodeDescriptors());
        append(builtin_node_detail::phaseNodeDescriptors());
        std::copy(later, formulas.end(), nodes.begin() + offset);
        offset += static_cast<std::size_t>(formulas.end() - later);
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
        // #534 Point Set nodes of the Effect Graph, Spawnable Groups and Emissions.
        append(cpu_particle_detail::hostPointSetNodeDescriptors());
        return nodes;
    }();
    count = descriptors.size();
    return descriptors.data();
}
} // namespace liberafx
