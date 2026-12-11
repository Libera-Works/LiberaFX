// #139 execution debug hooks and profiling hooks through the C ABI (liberafx/LbInteropHooks.h).
#include "LbInteropInternal.h"
#include "liberafx/LbInteropHooks.h"
#include "liberafx/platform/LbProfiler.h"

#include <cstddef>
#include <map>
#include <string>
#include <tuple>

namespace interop_hooks_detail {

using namespace liberafx::interop_detail;

static_assert(sizeof(LiberaDebugInputValue) == sizeof(liberafx::DebugInputValue));
static_assert(offsetof(LiberaDebugInputValue, components) == offsetof(liberafx::DebugInputValue, components));
static_assert(offsetof(LiberaDebugInputValue, sourceNodeId) == offsetof(liberafx::DebugInputValue, sourceNodeId));
static_assert(LIBERA_PROFILE_EVENT_COUNT == static_cast<int>(liberafx::ProfileEvent::Count));
static_assert(LIBERA_PROFILE_NO_NODE == liberafx::kLbNoProfileNode);

struct DebugRecord final {
    LiberaDebugBeforeNode beforeNode;
    void* context;
};

struct ProfileRecord final {
    LiberaProfileBegin begin;
    LiberaProfileEnd end;
    void* context;
};

// A hook's record lives while the hook is installed; replacing or removing the hook frees it. Guarded by
// registryMutex (every caller runs under guarded()).
using DebugKey = std::tuple<int, std::uint64_t, std::string, std::uint64_t>;
std::map<DebugKey, std::unique_ptr<DebugRecord>> debugRecords;
std::map<LiberaInstance, std::unique_ptr<ProfileRecord>> profileRecords;

auto beforeNode(void* context, const liberafx::DebugNodeVisit& visit) noexcept -> liberafx::Result
{
    const auto& record = *static_cast<const DebugRecord*>(context);
    auto c = LiberaDebugNodeVisit{};
    c.structSize = sizeof(c);
    c.nodeId = visit.nodeId;
    c.inputs = reinterpret_cast<const LiberaDebugInputValue*>(visit.inputs);
    c.inputCount = visit.inputCount;
    c.time = visit.time;
    c.signalSourceNodeId = visit.signalSourceNodeId;
    const auto result = record.beforeNode(record.context, &c);
    if (result >= LIBERA_OK && result <= LIBERA_INSTRUCTION_BUDGET_EXCEEDED) return static_cast<liberafx::Result>(result);
    if (result == LIBERA_COUNTER_OVERFLOW) return liberafx::Result::CounterOverflow;
    if (result == LIBERA_ARITHMETIC_OVERFLOW) return liberafx::Result::ArithmeticOverflow;
    return liberafx::Result::InvalidArgument; // no Core value (out of memory, internal error): stop as invalid
}

auto profileBegin(void* context, liberafx::ProfileEvent event, std::uint32_t node) noexcept -> liberafx::ProfileToken
{
    const auto& record = *static_cast<const ProfileRecord*>(context);
    return record.begin(record.context, static_cast<uint32_t>(event), node);
}

void profileEnd(void* context, liberafx::ProfileToken token) noexcept
{
    const auto& record = *static_cast<const ProfileRecord*>(context);
    record.end(record.context, token);
}

// Installs hooks (or removes them when record is null) and keeps the record that backs them.
template <class Key, class Record, class Map, class Install>
auto replace(Map& records, const Key& key, std::unique_ptr<Record> record, Install install) -> LiberaResult
{
    const auto result = install(record.get());
    if (result != LIBERA_OK) return result;
    if (record)
        records[key] = std::move(record);
    else
        records.erase(key);
    return LIBERA_OK;
}

} // namespace interop_hooks_detail
using namespace interop_hooks_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_debug_hook(LiberaSpawnableHostHandle host,
    uint64_t generation, const uint8_t* container, LiberaGeneratorInstance instance, LiberaDebugBeforeNode hook,
    void* context)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto& owner = spawnableHosts.at(host);
#if defined(_WIN32)
        if (owner.debug) return LIBERA_BUSY;
#endif
        auto scope = liberafx::SpawnableScope{};
        if (!readSpawnableScope(container ? 1 : 0, container, instance, scope)) return LIBERA_INVALID_ARGUMENT;
        if (generation != owner.get()->debugGeneration()) return LIBERA_INVALID_HANDLE;
        auto target = liberafx::SpawnableDebugTarget{};
        const auto found = owner.get()->debugTarget(scope, target);
        if (found != liberafx::Result::Ok) return toLiberaResult(found);
        const auto key = DebugKey{0, host,
            container ? std::string(reinterpret_cast<const char*>(container), 16) : std::string(), scope.instanceId};
        auto record = hook ? std::make_unique<DebugRecord>(DebugRecord{hook, context}) : nullptr;
        return replace(debugRecords, key, std::move(record), [&](DebugRecord* value) {
            auto hooks = liberafx::ExecutionDebugHooks{};
            if (value) hooks = {value, beforeNode};
            return toLiberaResult(owner.get()->setDebugHooks(target, hooks));
        });
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_instance_set_debug_hook(LiberaInstance instance, LiberaDebugBeforeNode hook,
    void* context)
{
    return guarded([&]() -> LiberaResult {
        auto* native = findInstance(instance);
        if (!native) return LIBERA_INVALID_HANDLE;
#if defined(_WIN32)
        if (native->executionDebug) return LIBERA_BUSY;
#endif
        auto record = hook ? std::make_unique<DebugRecord>(DebugRecord{hook, context}) : nullptr;
        return replace(debugRecords, DebugKey{1, instance, std::string(), 0}, std::move(record),
            [&](DebugRecord* value) {
                auto hooks = liberafx::ExecutionDebugHooks{};
                if (value) hooks = {value, beforeNode};
                return toLiberaResult(native->instance.setDebugHooks(hooks));
            });
    });
}

const char* LIBERA_INTEROP_CALL libera_profile_event_name(uint32_t event)
{
    return liberafx::profileEventName(static_cast<liberafx::ProfileEvent>(
        event < LIBERA_PROFILE_EVENT_COUNT ? event : LIBERA_PROFILE_EVENT_COUNT));
}

LiberaResult LIBERA_INTEROP_CALL libera_instance_set_profiling(LiberaInstance instance,
    const LiberaProfilingHooks* hooks)
{
    if (!hooks || hooks->structSize < sizeof(LiberaProfilingHooks) || hooks->reserved || hooks->nodes > 1 ||
        hooks->accessors > 1 || (hooks->begin == nullptr) != (hooks->end == nullptr))
        return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto* native = findInstance(instance);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto record = hooks->begin ? std::make_unique<ProfileRecord>(ProfileRecord{hooks->begin, hooks->end,
            hooks->context}) : nullptr;
        return replace(profileRecords, instance, std::move(record), [&](ProfileRecord* value) {
            auto profiling = liberafx::ProfilingHooks{};
            if (value) profiling = {value, profileBegin, profileEnd, hooks->nodes != 0, hooks->accessors != 0};
            return toLiberaResult(native->instance.setProfiling(profiling));
        });
    });
}

} // extern "C"
