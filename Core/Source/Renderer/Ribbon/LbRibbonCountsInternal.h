#pragma once

#include "liberafx/engine/Topology/LbTopologyRibbon.h"
#include <limits>

namespace liberafx::topology::ribbon_detail {

// Each plane count is bounded by the Ribbon point cap. Aggregate
// offsets and sizes must fit the 32-bit RibbonPath/global-index contract.
inline auto accumulateCounts(RibbonCounts& counts, std::uint32_t planeVertices,
    std::uint32_t planeIndices, RibbonMode mode) noexcept -> bool
{
    auto limit = static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)());
    auto multiplier = mode == RibbonMode::Cross ? std::size_t{2} : std::size_t{1};
    // Check before multiplying even on platforms with 32-bit size_t.
    if (planeVertices > limit / multiplier || planeIndices > limit / multiplier ||
        counts.vertices > limit || counts.indices > limit)
        return false;
    auto vertices = static_cast<std::size_t>(planeVertices) * multiplier;
    auto indices = static_cast<std::size_t>(planeIndices) * multiplier;
    if (vertices > limit - counts.vertices || indices > limit - counts.indices)
        return false;
    counts.vertices += vertices;
    counts.indices += indices;
    return true;
}

}
