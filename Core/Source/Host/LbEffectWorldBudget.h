#pragma once

// #233 budget and significance (docs/design/quality-lod.md §8.3): the shared EffectWorld's ranking. Runs on the owner
// thread before any host of the advance executes; its result is an input of each host's advance.

#include "liberafx/engine/Host/LbEffectBudget.h"
#include "liberafx/engine/Host/LbEffectWorld.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::effect_world_budget {

struct Entry final {
    SpawnableHost *host = nullptr;
    BudgetReport previous;
    std::array<std::uint64_t, kLbBudgetCostCount> costs{};
    std::int32_t priority = 0;
    double distance = 0, time = 0;
    std::uint64_t serial = 0;
    BudgetWhenOver whenOver = BudgetWhenOver::Hide;
    int group = -1;
};

struct State final {
    // Per quality tier (0 Low .. 4 Cinematic); enabled once any limit was set.
    std::array<BudgetTable, 5> tiers{};
    bool enabled = false;
    bool reducedAny = false; // some host may still be reduced (the no-budget path only walks hosts then)
    // Advanced when the budget is removed: every decision applied under the old value ends (hosts not advanced too).
    std::shared_ptr<std::atomic<std::uint64_t>> epoch;
    struct View final {
        std::array<double, 3> position; // host coordinates
        std::uint64_t scene = 0;        // #386, 0: counts for every frame
    };
    std::vector<View> views;
    std::uint64_t nextSerial = 1;
    BudgetUsage usage;
    std::vector<Entry> entries;
    std::vector<std::size_t> order;
    std::vector<std::array<std::uint64_t, kLbBudgetCostCount>> groupTotals;
    std::vector<std::array<std::uint32_t, 2>> groupReduced; // hidden, stopped per group of the last decision
};

Result setViews(State &state, const double *positions, std::size_t count, const std::uint64_t *scenes) noexcept;
Result setTiers(State &state, const BudgetTable *tiers, std::size_t count) noexcept;
// Ranks the frames' hosts and applies each one's state (SpawnableHost::applyBudget). Never fails the advance:
// InsufficientWork only when scratch memory runs out (the hosts then keep their last state).
Result decide(State &state, const EffectFrame *frames, std::size_t count) noexcept;
// One group of the last decision (its name and limits from the tier in force, its totals).
Result groupUsage(const State &state, std::size_t index, BudgetGroupUsage &out) noexcept;

} // namespace liberafx::effect_world_budget
