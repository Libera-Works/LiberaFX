// #289 game tags C ABI (GameIo.h, docs/design/instance-tags-and-time.md).
#include "LbInteropInternal.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <algorithm>
#include <cstring>
#include <vector>

using namespace liberafx::interop_detail;

auto effectWorldFind(LiberaEffectWorldHandle world, liberafx::EffectWorld*& out) -> LiberaResult;

namespace liberafx::interop_game_tags
{
inline bool readQuery(const LiberaTagQuery* query, liberafx::GameTagQuery& out) noexcept
{
    if (!query) return false;
    if ((query->tags.count && !query->tags.tags) || (query->exclude.count && !query->exclude.tags)) return false;
    out.tags = query->tags.tags;
    out.tagCount = query->tags.count;
    out.matchAll = query->matchAll != 0;
    out.exclude = query->exclude.tags;
    out.excludeCount = query->exclude.count;
    return true;
}

// Reads no byte past the caller's size: a caller of before the fields after gameTags gets their defaults.
inline bool readOptions(const LiberaInstanceOptions* options, LiberaInstanceOptions& out) noexcept
{
    constexpr auto kLbTagsOnly = offsetof(LiberaInstanceOptions, flags);
    constexpr auto kLbKnownFlags = static_cast<uint32_t>(LIBERA_INSTANCE_SEED | LIBERA_INSTANCE_TIME_SCALE |
        LIBERA_INSTANCE_BUDGET_PRIORITY | LIBERA_INSTANCE_HIDDEN | LIBERA_INSTANCE_FROZEN);
    if (!options || (options->size != kLbTagsOnly && options->size < sizeof(LiberaInstanceOptions))) return false;
    std::memcpy(&out, options, options->size == kLbTagsOnly ? kLbTagsOnly : sizeof(LiberaInstanceOptions));
    return (!out.gameTags.count || out.gameTags.tags) && !(out.flags & ~kLbKnownFlags) && !out.reserved;
}

inline auto applyOptions(liberafx::SpawnableHost& host, const LiberaInstanceOptions& options) -> liberafx::Result
{
    auto result = host.setGameTags(options.gameTags.tags, options.gameTags.count);
    if (result == liberafx::Result::Ok && (options.flags & LIBERA_INSTANCE_SEED)) result = host.setSeed(options.seed);
    if (result == liberafx::Result::Ok && (options.flags & LIBERA_INSTANCE_TIME_SCALE))
        result = host.setTimeScale(options.timeScale);
    if (result == liberafx::Result::Ok && (options.flags & LIBERA_INSTANCE_BUDGET_PRIORITY))
        result = host.setBudgetPriority(options.budgetPriority);
    if (result == liberafx::Result::Ok && (options.flags & LIBERA_INSTANCE_HIDDEN)) result = host.setHidden(true);
    if (result == liberafx::Result::Ok && (options.flags & LIBERA_INSTANCE_FROZEN)) result = host.setFrozen(true);
    return result;
}
} // namespace liberafx::interop_game_tags

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_acquire_with_options(LiberaSpawnableHostPoolHandle pool,
    const LiberaInstanceOptions* options, LiberaSpawnableHostHandle* outHost)
{
    if (!outHost) return LIBERA_INVALID_ARGUMENT;
    *outHost = 0;
    auto given = LiberaInstanceOptions{};
    if (!liberafx::interop_game_tags::readOptions(options, given)) return LIBERA_INVALID_ARGUMENT;
    auto handle = LiberaSpawnableHostHandle{};
    if (const auto acquired = libera_spawnable_host_pool_acquire(pool, &handle); acquired != LIBERA_OK) return acquired;
    const auto applied = guardedSpawnable(handle, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(handle);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(liberafx::interop_game_tags::applyOptions(*native, given));
    });
    if (applied != LIBERA_OK)
    {
        (void)libera_spawnable_host_release(handle);
        return applied;
    }
    *outHost = handle;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_tags(LiberaSpawnableHostHandle host,
                                                                    const LiberaTagContainer* tags)
{
    if (!tags || (tags->count && !tags->tags)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native->setGameTags(tags->tags, tags->count));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_tag_count(LiberaSpawnableHostHandle host, uint32_t* outCount)
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *outCount = static_cast<uint32_t>(native->gameTagCount());
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_tag(LiberaSpawnableHostHandle host, uint32_t index,
                                                               char* buffer, uint32_t capacity, uint32_t* outLength)
{
    if (!outLength || (capacity && !buffer)) return LIBERA_INVALID_ARGUMENT;
    *outLength = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        const auto* tag = native->gameTag(index);
        if (!tag) return LIBERA_INVALID_ARGUMENT;
        const auto length = std::strlen(tag);
        *outLength = static_cast<uint32_t>(length);
        if (length + 1 > capacity) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(buffer, tag, length + 1);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_hidden(LiberaSpawnableHostHandle host, uint32_t hidden)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native->setHidden(hidden != 0));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_frozen(LiberaSpawnableHostHandle host, uint32_t frozen)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native->setFrozen(frozen != 0));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_state(LiberaSpawnableHostHandle host, uint32_t* outFlags)
{
    if (!outFlags) return LIBERA_INVALID_ARGUMENT;
    *outFlags = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *outFlags = (native->hidden() ? LIBERA_GAME_STATE_HIDDEN : 0u) |
                    (native->frozen() ? LIBERA_GAME_STATE_FROZEN : 0u) |
                    (native->displayHidden() ? LIBERA_GAME_STATE_DISPLAY_HIDDEN : 0u) |
                    (native->stopped()        ? LIBERA_GAME_STATE_STOPPED
                     : native->rootFinished() ? LIBERA_GAME_STATE_FINISHED
                     : native->rootEnding()   ? LIBERA_GAME_STATE_ENDING
                                              : 0u);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_stop_with_signal_by_id(LiberaSpawnableHostHandle host, uint64_t signalId,
                                                                 uint32_t* outOutcome)
{
    if (outOutcome) *outOutcome = LIBERA_STOP_KILLED;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto outcome = liberafx::StopOutcome::Killed;
        const auto result = native->stopWithSignal(liberafx::NameId::of(signalId), outcome);
        if (outOutcome) *outOutcome = static_cast<uint32_t>(outcome);
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_stop_with_signal(LiberaSpawnableHostHandle host, const char* signal,
                                                           uint32_t* outOutcome)
{
    return libera_spawnable_host_stop_with_signal_by_id(host, liberafx::NameId(signal).value, outOutcome);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_matches_game_tags(LiberaSpawnableHostHandle host,
                                                                         const LiberaTagQuery* query, uint32_t* outMatches)
{
    if (!outMatches) return LIBERA_INVALID_ARGUMENT;
    *outMatches = 0;
    auto native = liberafx::GameTagQuery{};
    if (!liberafx::interop_game_tags::readQuery(query, native)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* instance = findSpawnableHost(host);
        if (!instance) return LIBERA_INVALID_HANDLE;
        *outMatches = instance->matchesGameTags(native) ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_apply_game_tag_operation(LiberaSpawnableHostHandle host,
                                                                                uint32_t operation, const char* signal,
                                                                                uint32_t* outOutcome)
{
    if (outOutcome) *outOutcome = LIBERA_STOP_ALREADY_SIGNALLED;
    if (operation > LIBERA_GAME_TAG_STOP) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto outcome = liberafx::StopOutcome::AlreadySignalled;
        const auto result =
            native->applyGameTagOperation(static_cast<liberafx::GameTagOperation>(operation), signal, outcome);
        if (outOutcome) *outOutcome = static_cast<uint32_t>(outcome);
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_find_by_game_tags(LiberaEffectWorldHandle world,
    const LiberaTagQuery* query, LiberaSpawnableHostHandle* outHosts, uint32_t capacity, uint32_t* outCount)
{
    if (!outCount || (capacity && !outHosts)) return LIBERA_INVALID_ARGUMENT;
    *outCount = 0;
    auto native = liberafx::GameTagQuery{};
    if (!liberafx::interop_game_tags::readQuery(query, native)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* effects = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, effects); found != LIBERA_OK) return found;
        auto count = std::size_t{};
        if (const auto counted = effects->findByGameTags(native, nullptr, 0, count); counted != liberafx::Result::Ok)
            return toLiberaResult(counted);
        auto hosts = std::vector<liberafx::SpawnableHost*>(count);
        if (const auto listed = effects->findByGameTags(native, hosts.data(), hosts.size(), count);
            listed != liberafx::Result::Ok)
            return toLiberaResult(listed);
        // Handles are found by host; hosts made without a handle (the engines' own) are counted but not written.
        auto written = uint32_t{};
        for (const auto& [handle, wrapper] : spawnableHosts)
        {
            if (written >= capacity) break;
            if (std::find(hosts.begin(), hosts.end(), wrapper.get()) != hosts.end()) outHosts[written++] = handle;
        }
        *outCount = static_cast<uint32_t>(count);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_apply_game_tags(LiberaEffectWorldHandle world,
    const LiberaTagQuery* query, uint32_t operation, const char* signal, LiberaGameTagResult* outResult)
{
    if (outResult) *outResult = {};
    auto native = liberafx::GameTagQuery{};
    if (!liberafx::interop_game_tags::readQuery(query, native) || operation > LIBERA_GAME_TAG_STOP)
        return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* effects = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, effects); found != LIBERA_OK) return found;
        auto result = liberafx::GameTagOperationResult{};
        const auto applied = effects->applyGameTagOperation(native, static_cast<liberafx::GameTagOperation>(operation),
                                                            signal, result);
        if (outResult)
            *outResult = {static_cast<uint32_t>(result.matched), static_cast<uint32_t>(result.killed),
                          static_cast<uint32_t>(result.signalled)};
        return toLiberaResult(applied);
    });
}
