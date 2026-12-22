#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::post_process
{
namespace post_process_detail
{
bool isMax(std::size_t index) noexcept { return index == Vignette || index == Aberration || index == RadialBlur; }
bool isCentre(std::size_t index) noexcept { return index == BlurCentreU || index == BlurCentreV; }

struct Range final
{
    float low, high;
};

Range range(std::size_t index) noexcept
{
    switch (index)
    {
    case Exposure: return {-8, 8};
    case Saturation:
    case Contrast:
    case TintR:
    case TintG:
    case TintB: return {-1, 4};
    case Vignette:
    case RadialBlur:
    case BlurCentreU:
    case BlurCentreV: return {0, 1};
    case Aberration: return {0, 0.05f};
    case FlashR:
    case FlashG:
    case FlashB: return {0, 64};
    case Bloom: return {-1, 16};
    default: return {-1, 4};
    }
}

float finite(float value) noexcept { return std::isfinite(value) ? value : 0.0f; }
} // namespace post_process_detail
using namespace post_process_detail;

Block neutral() noexcept
{
    auto block = Block{};
    block[BlurCentreU] = 0.5f;
    block[BlurCentreV] = 0.5f;
    return block;
}

Block merge(const Entry *entries, std::size_t count, std::uint32_t &active) noexcept
{
    active = 0;
    auto block = neutral();
    if (!entries || count == 0) return block;
    // The floor: the highest priority holding an Override card (nothing below it counts), else everything.
    auto floor = std::numeric_limits<std::int32_t>::min();
    auto anyOverride = false;
    for (std::size_t i = 0; i < count; ++i)
        if (entries[i].mode == Mode::Override && entries[i].weight > 0)
        {
            floor = anyOverride ? std::max(floor, entries[i].priority) : entries[i].priority;
            anyOverride = true;
        }
    auto deltas = Block{};
    // Override cards at the floor: blended by weight, normalized when the weights sum over 1.
    if (anyOverride)
    {
        auto total = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
            if (entries[i].mode == Mode::Override && entries[i].priority == floor) total += std::clamp(finite(entries[i].weight), 0.0f, 1.0f);
        const auto scale = total > 1 ? 1 / total : 1.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &entry = entries[i];
            if (entry.mode != Mode::Override || entry.priority != floor) continue;
            const auto weight = std::clamp(finite(entry.weight), 0.0f, 1.0f) * scale;
            if (weight <= 0) continue;
            ++active;
            for (std::size_t p = 0; p < kLbParameters; ++p)
                if (!isCentre(p)) deltas[p] += finite(entry.values[p]) * weight;
        }
    }
    // Blend cards at the floor or above.
    auto blurCentre = std::array<float, 2>{};
    auto blurWeight = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto &entry = entries[i];
        const auto weight = std::clamp(finite(entry.weight), 0.0f, 1.0f);
        if (weight <= 0 || entry.priority < floor) continue;
        if (entry.mode == Mode::Blend)
        {
            ++active;
            for (std::size_t p = 0; p < kLbParameters; ++p)
            {
                if (isCentre(p)) continue;
                const auto value = finite(entry.values[p]) * weight;
                deltas[p] = isMax(p) ? std::max(deltas[p], value) : deltas[p] + value;
            }
        }
        else if (entry.priority != floor) continue;
        const auto blur = finite(entry.values[RadialBlur]) * weight;
        if (blur > 0)
        {
            blurCentre[0] += finite(entry.values[BlurCentreU]) * blur;
            blurCentre[1] += finite(entry.values[BlurCentreV]) * blur;
            blurWeight += blur;
        }
    }
    for (std::size_t p = 0; p < kLbParameters; ++p)
        if (!isCentre(p)) block[p] = std::clamp(deltas[p], range(p).low, range(p).high);
    if (blurWeight > 0)
    {
        block[BlurCentreU] = std::clamp(blurCentre[0] / blurWeight, 0.0f, 1.0f);
        block[BlurCentreV] = std::clamp(blurCentre[1] / blurWeight, 0.0f, 1.0f);
    }
    return block;
}
} // namespace liberafx::post_process
