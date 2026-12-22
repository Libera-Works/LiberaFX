// #233 budget and significance C ABI (Playback.h, docs/design/quality-lod.md §8.3).
#include "LbInteropInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <array>
#include <cstddef>
#include <cstring>

using namespace liberafx::interop_detail;

auto effectWorldFind(LiberaEffectWorldHandle world, liberafx::EffectWorld*& out) -> LiberaResult;
auto runtimeProfileBudgets(LiberaRuntimeProfileHandle profile, std::array<liberafx::BudgetTable, 5>& out) -> LiberaResult;

static_assert(sizeof(LiberaBudgetReport) == 64 && offsetof(LiberaBudgetReport, costs) == 40);
static_assert(sizeof(LiberaBudgetUsage) == 56);
static_assert(sizeof(LiberaBudgetGroupUsage) == 128 && offsetof(LiberaBudgetGroupUsage, used) == 72);

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_views(LiberaEffectWorldHandle world, const double* positions,
                                                               uint32_t count)
{
    return guarded([&]() -> LiberaResult {
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        return toLiberaResult(native->setViews(positions, count));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_profile_budget(LiberaEffectWorldHandle world,
                                                                        LiberaRuntimeProfileHandle profile)
{
    return guarded([&]() -> LiberaResult {
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        if (!profile) return toLiberaResult(native->setBudget(nullptr, 0));
        auto tables = std::array<liberafx::BudgetTable, 5>{};
        if (const auto read = runtimeProfileBudgets(profile, tables); read != LIBERA_OK) return read;
        return toLiberaResult(native->setBudget(tables.data(), tables.size()));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_usage(LiberaEffectWorldHandle world, LiberaBudgetUsage* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = {};
    return guarded([&]() -> LiberaResult {
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        const auto usage = native->budgetUsage();
        for (auto k = 0; k < 3; ++k) out->used[k] = usage.used[k], out->limits[k] = usage.limits[k];
        out->hidden = usage.hidden;
        out->stopped = usage.stopped;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_groups(LiberaEffectWorldHandle world, uint32_t* outGroups,
                                                                   uint32_t* outTier)
{
    if (!outGroups || !outTier) return LIBERA_INVALID_ARGUMENT;
    *outGroups = *outTier = 0;
    return guarded([&]() -> LiberaResult {
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        const auto usage = native->budgetUsage();
        *outGroups = usage.groups;
        *outTier = usage.tier;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_group_usage(LiberaEffectWorldHandle world, uint32_t index,
                                                                        LiberaBudgetGroupUsage* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = {};
    return guarded([&]() -> LiberaResult {
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        auto usage = liberafx::BudgetGroupUsage{};
        if (const auto read = native->budgetGroupUsage(index, usage); read != liberafx::Result::Ok) return toLiberaResult(read);
        std::memcpy(out->name, usage.name, sizeof(usage.name));
        for (auto k = 0; k < 3; ++k) out->used[k] = usage.used[k], out->limits[k] = usage.limits[k];
        out->hidden = usage.hidden;
        out->stopped = usage.stopped;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_budget(LiberaSpawnableHostHandle host, LiberaBudgetReport* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = {};
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        const auto report = native->budget();
        out->state = static_cast<uint32_t>(report.state);
        out->reason = static_cast<uint32_t>(report.reason);
        out->priority = report.priority;
        out->distance = report.distance;
        out->since = report.since;
        out->serial = report.serial;
        for (auto k = 0; k < 3; ++k) out->costs[k] = report.costs[k];
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_budget_priority(LiberaSpawnableHostHandle host,
                                                                           int32_t priority, uint32_t overridePriority)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native->setBudgetPriority(priority, overridePriority != 0));
    });
}
