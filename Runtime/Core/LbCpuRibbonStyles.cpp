#include "liberafx/LbCpuRibbonStyles.h"
#include <algorithm>
#include <cmath>

namespace liberafx::topology {

Result alignCpuRibbonStyles(NodeRef domain, const Node* nodes, std::size_t nodeCount,
    const CpuParticleSnapshot* particles, std::size_t particleCount, double widthScale,
    std::size_t* scratch, std::size_t scratchCapacity,
    RibbonStyle* output, std::size_t outputCapacity, std::size_t& written) noexcept
{
    written = 0;
    if (!domain.scope || !domain.generation || domain.particle ||
        (nodeCount && !nodes) || (particleCount && !particles) ||
        (scratchCapacity && !scratch) || (outputCapacity && !output))
    {
        return Result::InvalidArgument;
    }
    if (!std::isfinite(widthScale))
    {
        return Result::NonFinite;
    }
    if (widthScale < 0)
    {
        return Result::InvalidArgument;
    }
    if (nodeCount != particleCount)
    {
        return Result::InvalidHandle;
    }
    if (scratchCapacity < particleCount || outputCapacity < nodeCount)
    {
        return Result::InsufficientWork;
    }
    auto result = validateNodes(nodes, nodeCount);
    if (result != Result::Ok)
    {
        return result;
    }
    auto sorted = true;
    for (auto index = std::size_t{}; index < particleCount; ++index)
    {
        scratch[index] = index;
        if (index && particles[index - 1].id > particles[index].id)
        {
            sorted = false;
        }
    }
    if (!sorted)
    {
        std::sort(scratch, scratch + particleCount, [particles](auto left, auto right) {
            return particles[left].id < particles[right].id;
        });
    }
    for (auto index = std::size_t{}; index < nodeCount; ++index)
    {
        const auto& node = nodes[index];
        const auto& particle = particles[scratch[index]];
        auto expected = domain;
        expected.particle = particle.id;
        if (!particle.id || compare(node.ref, expected) != 0 ||
            (index && particles[scratch[index - 1]].id == particle.id))
        {
            return Result::InvalidHandle;
        }
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (!std::isfinite(particle.position[axis]))
            {
                return Result::NonFinite;
            }
            if (node.position[axis] != particle.position[axis])
            {
                return Result::InvalidHandle;
            }
        }
        if (!std::isfinite(particle.size[0]))
        {
            return Result::NonFinite;
        }
        if (particle.size[0] < 0)
        {
            return Result::InvalidArgument;
        }
        if (!std::isfinite(particle.size[0] * widthScale))
        {
            return Result::ArithmeticOverflow;
        }
        for (auto lane = 0u; lane < 4; ++lane)
        {
            if (!std::isfinite(particle.color[lane]))
            {
                return Result::NonFinite;
            }
        }
    }
    for (auto index = std::size_t{}; index < nodeCount; ++index)
    {
        const auto& particle = particles[scratch[index]];
        auto style = RibbonStyle{};
        style.ref = nodes[index].ref;
        style.width = particle.size[0] * widthScale;
        for (auto lane = 0u; lane < 4; ++lane)
        {
            style.color[lane] = particle.color[lane];
        }
        output[index] = style;
    }
    written = nodeCount;
    return Result::Ok;
}

}
