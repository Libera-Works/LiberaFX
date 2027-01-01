#pragma once

// #233 budget and significance (docs/design/quality-lod.md §8.3). The shared EffectWorld ranks the effect instances it
// advances and turns the least significant ones Hidden or Stopped while a budget is exceeded. The decision is an input
// of the advance (taken before any host runs), so the same inputs give the same states and the same results.

#include "liberafx/Numbers.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace liberafx {

enum class BudgetState : std::uint8_t {
    Run = 0,     // as authored
    Hidden = 1,  // simulates, nothing is built or drawn (engines: like a draw off in every view)
    Stopped = 2, // every system and Spawnable Group stopped like a §8.1.2 Stop row; nothing drawn
};

// The effect's "When over budget" (package): what the budget may do with an instance of it.
enum class BudgetWhenOver : std::uint8_t {
    Hide = 0,  // default
    Stop = 1,
    Never = 2, // never reduced (still counted)
};

// Why an instance is reduced: which limit it did not fit under.
enum class BudgetReason : std::uint8_t {
    None = 0,
    WorldEffects = 1,
    WorldCpuParticles = 2,
    WorldGpuParticles = 3,
    GroupEffects = 4,
    GroupCpuParticles = 5,
    GroupGpuParticles = 6,
};

inline constexpr std::size_t kLbBudgetCostCount = 3;     // effects, CPU particles, GPU particle slots
inline constexpr std::size_t kLbMaxBudgetGroups = 64;    // corrupt-data guard, not a design limit
inline constexpr std::size_t kLbMaxBudgetViews = LIBERA_MAX_BUDGET_VIEWS; // views an engine passes in one frame
inline constexpr std::size_t kLbMaxBudgetGroupName = 64; // bytes
inline constexpr double kLbBudgetReturnFraction = 0.9;   // a reduced instance returns under 90 % of the limits
inline constexpr double kLbBudgetMinimumHoldSeconds = 0.5; // and not before it was reduced this long (effect time)

// Unlimited (the default everywhere: no budget, the classic behaviour). 0 is a real limit (none may run).
inline constexpr std::uint64_t kLbBudgetUnlimited = UINT64_MAX;

// One set of limits: [0] Run instances, [1] live CPU particles, [2] GPU particle slots; kLbBudgetUnlimited = no limit.
using BudgetLimits = std::array<std::uint64_t, kLbBudgetCostCount>;
inline constexpr BudgetLimits kLbBudgetNoLimits{kLbBudgetUnlimited, kLbBudgetUnlimited, kLbBudgetUnlimited};

struct BudgetGroupLimits final {
    std::string name;
    BudgetLimits limits = kLbBudgetNoLimits;
};

// The limits of one quality tier.
struct BudgetTable final {
    BudgetLimits world = kLbBudgetNoLimits;
    std::vector<BudgetGroupLimits> groups;
};

// The package's budget settings (render configuration "budget").
struct BudgetSettings final {
    std::string group; // empty: only the world totals apply
    std::int32_t priority = 0;
    BudgetWhenOver whenOver = BudgetWhenOver::Hide;
};

// The shared world's reset counter: a host's decision holds while the counter it was applied under still has the value
// it had then. Removing the budget advances it, so every reduced host runs again at once, advanced this frame or not.
using BudgetEpoch = std::shared_ptr<const std::atomic<std::uint64_t>>;

// What the last decision made of an instance.
struct BudgetReport final {
    BudgetState state = BudgetState::Run;
    BudgetReason reason = BudgetReason::None;
    std::int32_t priority = 0;          // effective (the game's override, else the package's)
    double distance = 0;                // nearest view, host units (0 without views)
    std::uint64_t serial = 0;           // the world's stable id (0: never ranked)
    double since = 0;                   // the instance's effect time when it was reduced
    std::array<std::uint64_t, kLbBudgetCostCount> costs{}; // Run: what it counted; reduced: what it is judged by to return
};

// The world totals of the last decision (Run instances only) and the limits in force.
struct BudgetUsage final {
    std::array<std::uint64_t, kLbBudgetCostCount> used{};
    BudgetLimits limits = kLbBudgetNoLimits;
    std::uint32_t hidden = 0, stopped = 0;
    std::uint32_t groups = 0; // budget groups of the tier in force (EffectWorld::budgetGroupUsage 0 .. groups - 1)
    std::uint32_t tier = 0;   // the quality tier whose limits were in force
};

// One budget group of the last decision: its Run totals and limits, and how many of its instances were reduced.
struct BudgetGroupUsage final {
    char name[kLbMaxBudgetGroupName + 1] = {};
    std::array<std::uint64_t, kLbBudgetCostCount> used{};
    BudgetLimits limits = kLbBudgetNoLimits;
    std::uint32_t hidden = 0, stopped = 0;
};

} // namespace liberafx
