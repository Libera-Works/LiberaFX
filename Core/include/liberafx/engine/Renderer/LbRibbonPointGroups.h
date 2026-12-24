#pragma once

// #487: which points of a ribbon's strips are the same point. The lines of a net meet in its points, so each point is in many strips;
// what a Render Graph makes from a point alone is then computed once (RenderParticleGroups).

#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/renderer/Ribbon.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace liberafx::ribbon_adapter {

class PointGroups final {
public:
    // Compares every bit of a point: +0 and -0 are different points. False when so few points repeat that it is not worth it;
    // whether they do shows in the first ones, so a trail costs almost nothing.
    auto build(const LiberaRibbonPoint* points, std::uint32_t count) -> bool
    {
        static_assert(sizeof(LiberaRibbonPoint) == 32, "a point is eight floats without padding");
        useful_ = false;
        if (count < 2) return false;
        auto size = std::size_t{64};
        while (size < std::size_t{count} * 2) size *= 2;
        // A slot holds group + 1, or 0.
        slots_.assign(size, 0u);
        group_.resize(count);
        first_.clear();
        const auto mask = size - 1;
        for (auto index = 0u; index < count; ++index)
        {
            if (index == kLbProbe && first_.size() * 8 > std::size_t{kLbProbe} * 7) return false;
            for (auto at = hash(points[index]) & mask;; at = (at + 1) & mask)
            {
                auto& slot = slots_[at];
                if (slot == 0)
                {
                    first_.push_back(index);
                    slot = static_cast<std::uint32_t>(first_.size());
                }
                else if (std::memcmp(points + first_[slot - 1], points + index, sizeof *points) != 0) continue;
                group_[index] = slot - 1;
                break;
            }
        }
        useful_ = first_.size() < count;
        return useful_;
    }
    void clear() noexcept { useful_ = false; }
    // Null when the last build found nothing worth sharing.
    auto get(RenderParticleGroups& out) const noexcept -> const RenderParticleGroups*
    {
        if (!useful_) return nullptr;
        out = {group_.data(), first_.data(), first_.size()};
        return &out;
    }

private:
    static constexpr std::uint32_t kLbProbe = 256;
    static auto hash(const LiberaRibbonPoint& point) noexcept -> std::size_t
    {
        std::uint64_t words[4];
        std::memcpy(words, &point, sizeof words);
        auto value = std::uint64_t{0x9e3779b97f4a7c15ull};
        for (const auto word : words)
        {
            value = (value ^ word) * 0xff51afd7ed558ccdull;
            value ^= value >> 32;
        }
        return static_cast<std::size_t>(value);
    }
    std::vector<std::uint32_t> slots_, group_, first_;
    bool useful_ = false;
};

}
