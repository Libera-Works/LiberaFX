// #225 (docs/design/particle-layout.md): the rows of a particle's named attributes, worked out from what is written. A package says the same
// in its layout word and its slots (GpuParticleRecord in the converter); one that says otherwise is refused.
#pragma once

#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace liberafx::gpu {

// The first word of each named attribute, with how many numbers it has.
using LbNamedWords = std::map<std::uint32_t, std::uint32_t>;

// False: the same place has a value of another size already.
inline auto addNamedWord(LbNamedWords& named, std::uint32_t word, std::uint32_t numbers) -> bool
{
    return named.emplace(word, numbers).first->second == numbers;
}

// The layout with the rows of the named attributes behind the fixed ones. Largest first, each in the first row with room for it, none across a
// row. 0: one of them has another place than this gives, or there are more rows than a particle can have.
inline auto layoutWithNamed(std::uint32_t fixedLayout, const LbNamedWords& named) -> std::uint32_t
{
    auto order = std::vector<std::pair<std::uint32_t, std::uint32_t>>(named.begin(), named.end());
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    const auto first = gpuParticleFixedRows(fixedLayout);
    auto used = std::vector<std::uint32_t>{};
    for (const auto& [word, numbers] : order)
    {
        const auto row = std::find_if(used.begin(), used.end(), [count = numbers](std::uint32_t lanes) { return lanes + count <= 4u; });
        const auto index = static_cast<std::uint32_t>(row - used.begin());
        if (row == used.end()) used.push_back(0u);
        if (word != (first + index) * 4u + used[index]) return 0u;
        used[index] += numbers;
    }
    return first + used.size() > kLbGpuMaxParticleRows ? 0u : fixedLayout + static_cast<std::uint32_t>(used.size());
}

} // namespace liberafx::gpu
