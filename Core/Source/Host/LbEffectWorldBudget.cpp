// #233 budget and significance (docs/design/quality-lod.md §8.3).
//
// Significance, most significant first: priority (higher), nearest view distance (nearer), effect time (older), the
// world serial (smaller). Never instances are walked first, so what they use is taken before the others share the rest. Walking that order, an instance is admitted while its costs fit under every limit it is
// subject to (the world's and its group's, at the hosts' quality tier); otherwise it is reduced to Hidden or Stopped
// by its When over budget. Never instances are always admitted. A reduced instance returns only when it has been
// reduced for kLbBudgetMinimumHoldSeconds of its own effect time and fits: under the effect count limits, and under
// kLbBudgetReturnFraction of the particle limits (counts that move every frame). A Stopped instance has no particles,
// so it is judged by the particles it counted when it was last running.
// Every input is a number the engine passed or the hosts hold, so the same inputs give the same states.
#include "LbEffectWorldBudget.h"

#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace liberafx::effect_world_budget {

namespace effect_world_budget_detail {

auto qualityTier(const SpawnableHost &host) noexcept -> std::size_t
{
    const auto quality = host.hostQuality();
    if (quality.availability != HostQualityAvailability::Known) return 2; // High, as the Scalability nodes read it
    return std::min<std::size_t>(static_cast<std::size_t>(quality.tier), 4);
}

// The first limit the costs break when added to totals (particle limits scaled by fraction), or None.
auto broken(const BudgetLimits &limits, const std::array<std::uint64_t, kLbBudgetCostCount> &totals,
            const std::array<std::uint64_t, kLbBudgetCostCount> &costs, double fraction, bool group) noexcept
    -> BudgetReason
{
    for (auto k = std::size_t{}; k < kLbBudgetCostCount; ++k)
    {
        if (limits[k] == kLbBudgetUnlimited) continue;
        const auto limit = fraction >= 1 || k == 0 ? static_cast<double>(limits[k])
                                         : std::floor(static_cast<double>(limits[k]) * fraction);
        if (static_cast<double>(totals[k]) + static_cast<double>(costs[k]) > limit)
            return static_cast<BudgetReason>((group ? 4 : 1) + k);
    }
    return BudgetReason::None;
}

} // namespace effect_world_budget_detail
using namespace effect_world_budget_detail;

Result setViews(State &state, const double *positions, std::size_t count, const std::uint64_t *scenes) noexcept
{
    if ((count && !positions) || count > kLbMaxBudgetViews) return Result::InvalidArgument;
    for (auto i = std::size_t{}; i < count * 3; ++i)
        if (!std::isfinite(positions[i])) return Result::InvalidArgument;
    try
    {
        state.views.resize(count);
        for (auto i = std::size_t{}; i < count; ++i)
            state.views[i] = {{positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]}, scenes ? scenes[i] : 0};
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
    return Result::Ok;
}

Result setTiers(State &state, const BudgetTable *tiers, std::size_t count) noexcept
{
    if ((count && !tiers) || (count != 0 && count != 5)) return Result::InvalidArgument;
    for (auto t = std::size_t{}; t < count; ++t)
    {
        if (tiers[t].groups.size() > kLbMaxBudgetGroups) return Result::InvalidArgument;
        for (const auto &group : tiers[t].groups)
            if (group.name.empty() || group.name.size() > kLbMaxBudgetGroupName) return Result::InvalidArgument;
    }
    try
    {
        auto copy = std::array<BudgetTable, 5>{};
        auto enabled = false;
        for (auto t = std::size_t{}; t < count; ++t)
        {
            copy[t] = tiers[t];
            for (const auto value : tiers[t].world) enabled = enabled || value != kLbBudgetUnlimited;
            for (const auto &group : tiers[t].groups)
                for (const auto value : group.limits) enabled = enabled || value != kLbBudgetUnlimited;
        }
        if (!state.epoch) state.epoch = std::make_shared<std::atomic<std::uint64_t>>(0);
        // Removing the budget ends every decision at once, also of hosts the world does not advance again soon.
        if (!enabled && state.reducedAny) state.epoch->fetch_add(1, std::memory_order_relaxed);
        state.tiers = std::move(copy);
        state.enabled = enabled;
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
    return Result::Ok;
}

Result decide(State &state, const EffectFrame *frames, std::size_t count) noexcept
{
    state.usage = {};
    if (!state.enabled)
    {
        // No budget (the default): no ranking work at all. After a budget was removed (setTiers moved the epoch, so every
        // host reduced under it already runs), the hosts of this advance get clean reports once.
        if (!state.reducedAny) return Result::Ok;
        state.reducedAny = false;
        for (auto i = std::size_t{}; i < count; ++i)
        {
            auto *host = frames[i].host;
            auto report = host->budget();
            if (report.state == BudgetState::Run && report.reason == BudgetReason::None) continue;
            report.state = BudgetState::Run;
            report.reason = BudgetReason::None;
            host->applyBudget(report);
        }
        return Result::Ok;
    }
    if (!count) return Result::Ok;
    const auto tier = qualityTier(*frames[0].host);
    const auto &table = state.tiers[tier];
    state.usage.limits = table.world;
    state.usage.tier = static_cast<std::uint32_t>(tier);
    state.reducedAny = true; // hosts may be reduced from here on
    try
    {
        state.entries.resize(count);
        state.order.resize(count);
        state.groupTotals.assign(table.groups.size(), {});
        state.groupReduced.assign(table.groups.size(), {});
    }
    catch (const std::bad_alloc &)
    {
        return Result::InsufficientWork;
    }
    for (auto i = std::size_t{}; i < count; ++i)
    {
        auto &entry = state.entries[i];
        entry.host = frames[i].host;
        entry.previous = entry.host->budget();
        entry.costs = entry.host->budgetCosts();
        entry.priority = entry.previous.priority;
        entry.time = frames[i].time;
        entry.serial = entry.previous.serial ? entry.previous.serial : state.nextSerial++;
        const auto &settings = entry.host->budgetSettings();
        entry.whenOver = settings.whenOver;
        entry.group = -1;
        for (auto g = std::size_t{}; g < table.groups.size(); ++g)
            if (table.groups[g].name == settings.group) entry.group = static_cast<int>(g);
        entry.distance = 0;
        if (!state.views.empty())
        {
            double origin[3] = {};
            entry.host->budgetPosition(origin);
            auto nearest = std::numeric_limits<double>::infinity();
            for (const auto &view : state.views)
            {
                if (view.scene != 0 && frames[i].scene != 0 && view.scene != frames[i].scene) continue;
                const auto x = view.position[0] - origin[0], y = view.position[1] - origin[1], z = view.position[2] - origin[2];
                nearest = std::min(nearest, std::sqrt(x * x + y * y + z * z));
            }
            entry.distance = nearest;
        }
        state.order[i] = i;
    }
    std::sort(state.order.begin(), state.order.end(), [&](std::size_t a, std::size_t b) {
        const auto &l = state.entries[a];
        const auto &r = state.entries[b];
        // Never instances always run, so they are counted first and the others share what is left.
        const auto lNever = l.whenOver == BudgetWhenOver::Never, rNever = r.whenOver == BudgetWhenOver::Never;
        if (lNever != rNever) return lNever;
        if (l.priority != r.priority) return l.priority > r.priority;
        if (l.distance != r.distance) return l.distance < r.distance;
        if (l.time != r.time) return l.time > r.time;
        return l.serial < r.serial;
    });
    auto world = std::array<std::uint64_t, kLbBudgetCostCount>{};
    for (const auto index : state.order)
    {
        auto &entry = state.entries[index];
        auto report = entry.previous;
        report.serial = entry.serial;
        report.distance = entry.distance;
        const auto reduced = entry.previous.state != BudgetState::Run;
        // Stopped: judged by what it counted when it last ran (its live count is 0); else its live costs.
        auto judged = entry.costs;
        if (entry.previous.state == BudgetState::Stopped)
            for (auto k = std::size_t{1}; k < kLbBudgetCostCount; ++k)
                judged[k] = std::max(judged[k], entry.previous.costs[k]);
        const auto fraction = reduced ? kLbBudgetReturnFraction : 1.0;
        auto reason = broken(table.world, world, judged, fraction, false);
        if (reason == BudgetReason::None && entry.group >= 0)
            reason = broken(table.groups[static_cast<std::size_t>(entry.group)].limits,
                            state.groupTotals[static_cast<std::size_t>(entry.group)], judged, fraction, true);
        auto admit = entry.whenOver == BudgetWhenOver::Never || reason == BudgetReason::None;
        // A reduced instance stays reduced for the minimum hold, measured on its own effect clock.
        if (admit && reduced && entry.whenOver != BudgetWhenOver::Never &&
            entry.time - report.since < kLbBudgetMinimumHoldSeconds)
        {
            admit = false;
            reason = entry.previous.reason;
        }
        if (admit)
        {
            report.state = BudgetState::Run;
            report.reason = reason; // Never: the limit it is over (None when it fits)
            report.costs = entry.costs;
            for (auto k = std::size_t{}; k < kLbBudgetCostCount; ++k)
            {
                world[k] += entry.costs[k];
                if (entry.group >= 0) state.groupTotals[static_cast<std::size_t>(entry.group)][k] += entry.costs[k];
            }
        }
        else
        {
            const auto next = entry.whenOver == BudgetWhenOver::Stop ? BudgetState::Stopped : BudgetState::Hidden;
            report.costs = judged; // what it is judged by when it may return (counted in no total)
            if (!reduced || next != entry.previous.state) report.since = entry.time;
            report.state = next;
            report.reason = reason;
            ++(next == BudgetState::Stopped ? state.usage.stopped : state.usage.hidden);
            if (entry.group >= 0) ++state.groupReduced[static_cast<std::size_t>(entry.group)][next == BudgetState::Stopped ? 1 : 0];
        }
        entry.host->applyBudget(report, state.epoch);
    }
    state.usage.used = world;
    state.usage.groups = static_cast<std::uint32_t>(table.groups.size());
    return Result::Ok;
}

Result groupUsage(const State &state, std::size_t index, BudgetGroupUsage &out) noexcept
{
    out = {};
    if (index >= state.usage.groups || index >= state.groupTotals.size()) return Result::InvalidArgument;
    const auto &group = state.tiers[state.usage.tier].groups[index];
    std::memcpy(out.name, group.name.data(), std::min(group.name.size(), kLbMaxBudgetGroupName));
    out.used = state.groupTotals[index];
    out.limits = group.limits;
    out.hidden = state.groupReduced[index][0];
    out.stopped = state.groupReduced[index][1];
    return Result::Ok;
}

} // namespace liberafx::effect_world_budget
