// #574 (docs/design/gpu-children.md §8.2): which GPU systems step together, and in what order.
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuStepOrder.h"

#include <cstdio>
#include <vector>

namespace batch = liberafx::gpu_batch;

namespace {

auto step(std::uint64_t system, std::uint32_t chunk, std::uint32_t slot, std::uint64_t texture = 0) -> batch::StepEntry
{
    return {system, true, batch::Fallback::None, {0, chunk, slot}, {texture, 0, 0, 0}};
}

auto touch(std::uint64_t system) -> batch::StepEntry
{
    auto entry = batch::StepEntry{};
    entry.system = system;
    entry.step = false;
    return entry;
}

// The runs as lists of entries; a batch starts with -1.
auto plan(batch::StepOrder& order) -> std::vector<std::vector<int>>
{
    auto result = std::vector<std::vector<int>>{};
    for (const auto& run : order.plan())
    {
        auto& entries = result.emplace_back();
        if (run.batch) entries.push_back(-1);
        for (auto index = run.first; index < run.first + run.count; ++index) entries.push_back(static_cast<int>(order.entries()[index]));
    }
    return result;
}

using Runs = std::vector<std::vector<int>>;

} // namespace

int main()
{
    auto order = batch::StepOrder{};
    LIBERAFX_CHECK(order.empty() && plan(order).empty() && !order.waits(1));
    {
        // Two chunks, by slot; the only one of its chunk, one with a fallback and one without a slot step alone, before the batches.
        LIBERAFX_CHECK(order.add(step(1, 5, 3)) == 0 && order.add(step(2, 4, 0)) == 1);
        order.add(step(3, 5, 1));
        order.add(step(4, 9, 0));
        order.add(step(5, 4, 7));
        auto other = step(6, 5, 2);
        other.fallback = batch::Fallback::Constraints;
        order.add(other);
        order.add(step(7, liberafx::gpu_pool::kLbNone, 0));
        order.add(step(8, liberafx::gpu_pool::kLbNone, 0));
        const auto expected = Runs{{3}, {5}, {6}, {7}, {-1, 2, 0}, {-1, 1, 4}};
        LIBERAFX_CHECK(plan(order) == expected && plan(order) == expected); // asking changes nothing
        LIBERAFX_CHECK(order.waits(6) && !order.waits(9) && !order.empty());
        order.clear();
        LIBERAFX_CHECK(order.empty() && !order.waits(6) && plan(order).empty());
    }
    {
        // Other textures are another batch.
        for (auto index = 0; index < 5; ++index) order.add(step(10 + index, 1, 9 - index, index % 2));
        LIBERAFX_CHECK((plan(order) == Runs{{-1, 4, 2, 0}, {-1, 3, 1}}));
        order.clear();
    }
    {
        // Fixed steps: the copy before the last step and the mix after it stay in place, and the systems still share their steps.
        for (auto system = 1; system <= 2; ++system)
        {
            order.add(step(system, 0, 2 - system)); // 0, 5
            order.add(touch(system));               // 1, 6
            order.add(step(system, 0, 2 - system)); // 2, 7
            order.add(touch(system));               // 3, 8
            order.add(touch(system));               // 4, 9
        }
        LIBERAFX_CHECK((plan(order) == Runs{{-1, 5, 0}, {1}, {6}, {-1, 7, 2}, {3}, {4}, {8}, {9}}));
        // A system that steps once more does so alone.
        order.add(step(2, 0, 0));
        LIBERAFX_CHECK((plan(order).back() == std::vector<int>{10}));
        order.clear();

        // One with a copy and a mix shares its step with one that only steps; the copy runs before, the mix after.
        order.add(touch(1));
        order.add(step(1, 0, 0));
        order.add(touch(1));
        order.add(step(2, 0, 1));
        LIBERAFX_CHECK((plan(order) == Runs{{0}, {-1, 1, 3}, {2}}));
        order.clear();
    }
    {
        // Many systems: every entry runs once, and every batch is one chunk in the order of its slots.
        for (auto index = 0; index < 1000; ++index) order.add(step(5000 - index, index % 7, index * 37 % 1000));
        const auto runs = plan(order);
        auto seen = std::vector<int>(1000, 0);
        LIBERAFX_CHECK(runs.size() == 7);
        for (const auto& run : runs)
        {
            LIBERAFX_CHECK(run[0] == -1);
            for (auto at = std::size_t{1}; at < run.size(); ++at)
            {
                ++seen[run[at]];
                LIBERAFX_CHECK(run[at] % 7 == run[1] % 7 && (at == 1 || run[at] * 37 % 1000 > run[at - 1] * 37 % 1000));
            }
        }
        LIBERAFX_CHECK(seen == std::vector<int>(1000, 1));
    }
    std::puts("GPU step order: ok");
    return 0;
}
