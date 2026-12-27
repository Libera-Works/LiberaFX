#include "liberafx/engine/Gpu/LbGpuStepOrder.h"

#include <algorithm>
#include <numeric>
#include <tuple>

namespace liberafx::gpu_batch {

auto StepOrder::add(const StepEntry& entry) -> std::uint32_t
{
    reported_.push_back({entry, 0, false});
    return static_cast<std::uint32_t>(reported_.size() - 1);
}

auto StepOrder::waits(std::uint64_t system) const noexcept -> bool
{
    return std::any_of(reported_.begin(), reported_.end(), [system](const Reported& each) { return each.entry.system == system; });
}

auto StepOrder::plan() -> const std::vector<StepRun>&
{
    const auto count = static_cast<std::uint32_t>(reported_.size());
    entries_.clear();
    runs_.clear();
    order_.resize(count);
    std::iota(order_.begin(), order_.end(), 0u);

    // The round of an entry: how many steps the same system reported before it. In a round the lone entries run first, in the order of
    // the report, so what comes before a step also runs before it.
    std::sort(order_.begin(), order_.end(), [this](std::uint32_t a, std::uint32_t b) {
        return std::tie(reported_[a].entry.system, a) < std::tie(reported_[b].entry.system, b);
    });
    for (auto at = std::uint32_t{}; at < count; ++at)
    {
        auto& each = reported_[order_[at]];
        const auto* before = at == 0 ? nullptr : &reported_[order_[at - 1]];
        each.round = !before || before->entry.system != each.entry.system ? 0 : before->round + (before->entry.step ? 1 : 0);
        each.alone = !each.entry.step || each.entry.fallback != Fallback::None || each.entry.place.chunk == gpu_pool::kLbNone;
    }

    // Side by side what can be one batch; a number at the end, so that the order is the same everywhere.
    const auto group = [this](std::uint32_t index) {
        const auto& each = reported_[index];
        return std::tie(each.round, each.alone, each.entry.place.chunk, each.entry.textures);
    };
    std::sort(order_.begin(), order_.end(), [&](std::uint32_t a, std::uint32_t b) {
        const auto left = group(a), right = group(b);
        return left != right ? left < right : std::tie(reported_[a].entry.place.slot, a) < std::tie(reported_[b].entry.place.slot, b);
    });
    for (auto first = std::uint32_t{}; first < count;)
    {
        auto end = first + 1;
        if (!reported_[order_[first]].alone)
            while (end < count && group(order_[end]) == group(order_[first])) ++end;
        runs_.push_back({first, end - first, end - first > 1});
        first = end;
    }
    entries_.assign(order_.begin(), order_.end());

    // order_ is free now: the first reported entry of each run, by the place where the run starts.
    for (const auto& run : runs_)
        order_[run.first] = *std::min_element(entries_.begin() + run.first, entries_.begin() + run.first + run.count);
    std::sort(runs_.begin(), runs_.end(), [this](const StepRun& a, const StepRun& b) {
        return std::tie(reported_[order_[a.first]].round, a.batch, order_[a.first]) < std::tie(reported_[order_[b.first]].round, b.batch, order_[b.first]);
    });
    return runs_;
}

} // namespace liberafx::gpu_batch
