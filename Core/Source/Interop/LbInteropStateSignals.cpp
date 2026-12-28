// #352: the C interface of the State Signal. All of it is the owner thread's, so the library lock is enough.
#include "LbInteropInternal.h"
#include "liberafx/StateSignals.h"
#include "liberafx/engine/Host/LbStateSignals.h"

#include <unordered_map>

using namespace liberafx::interop_detail;

namespace interop_state_signals_detail {
struct Stores final {
    std::unordered_map<LiberaStateSignalsHandle, std::shared_ptr<liberafx::StateSignals>> items;
    LiberaStateSignalsHandle next = 1ull << 61; // far from the handles of everything else
};
auto stores() -> Stores&
{
    static auto value = Stores{};
    return value;
}

template <class Function>
auto withStore(LiberaStateSignalsHandle handle, Function function) noexcept -> LiberaResult
{
    return guarded([&]() -> LiberaResult {
        const auto found = stores().items.find(handle);
        if (found == stores().items.end()) return LIBERA_INVALID_HANDLE;
        const auto store = found->second;
        return function(*store);
    });
}

auto next(LiberaStateSignalsHandle signals, LiberaStateSignal* out, uint32_t* has,
          bool (liberafx::StateSignals::*take)(liberafx::StateSignal&) noexcept) noexcept -> LiberaResult
{
    if (!out || !has || out->structSize != sizeof(LiberaStateSignal)) return LIBERA_INVALID_ARGUMENT;
    *out = {};
    out->structSize = sizeof(LiberaStateSignal);
    *has = 0;
    return withStore(signals, [&](liberafx::StateSignals& store) -> LiberaResult {
        auto signal = liberafx::StateSignal{};
        if (!(store.*take)(signal)) return LIBERA_OK;
        out->type = static_cast<std::uint32_t>(signal.type);
        out->reason = static_cast<std::uint32_t>(signal.reason);
        out->effectId = signal.effect;
        out->instanceNumber = signal.instance;
        *has = 1;
        return LIBERA_OK;
    });
}
static_assert(static_cast<int>(liberafx::StateSignalType::Gone) == LIBERA_STATE_GONE &&
              static_cast<int>(liberafx::StateSignalType::Resumed) == LIBERA_STATE_RESUMED &&
              static_cast<int>(liberafx::GoneReason::Ended) == LIBERA_GONE_ENDED &&
              static_cast<int>(liberafx::GoneReason::SwitchedOff) == LIBERA_GONE_SWITCHED_OFF);
} // namespace interop_state_signals_detail
using namespace interop_state_signals_detail;

auto liberafx::interop_detail::findStateSignals(LiberaStateSignalsHandle handle) -> std::shared_ptr<liberafx::StateSignals>
{
    const auto found = stores().items.find(handle);
    return found == stores().items.end() ? nullptr : found->second;
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_create(LiberaStateSignalsHandle* outSignals)
{
    if (!outSignals) return LIBERA_INVALID_ARGUMENT;
    *outSignals = 0;
    return guarded([&]() -> LiberaResult {
        auto store = std::shared_ptr<liberafx::StateSignals>{};
        if (const auto result = liberafx::StateSignals::create(store); result != liberafx::Result::Ok) return toLiberaResult(result);
        auto& all = stores();
        all.items.emplace(all.next, std::move(store));
        *outSignals = all.next++;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_release(LiberaStateSignalsHandle signals)
{
    return guarded([&]() -> LiberaResult {
        const auto found = stores().items.find(signals);
        if (found == stores().items.end()) return LIBERA_INVALID_HANDLE;
        found->second->setHeard(false);
        stores().items.erase(found);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_set_heard(LiberaStateSignalsHandle signals, uint32_t heard)
{
    return withStore(signals, [&](liberafx::StateSignals& store) -> LiberaResult {
        store.setHeard(heard != 0);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_collect(LiberaStateSignalsHandle signals)
{
    return withStore(signals, [](liberafx::StateSignals& store) { return toLiberaResult(store.collect()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_next_state(LiberaStateSignalsHandle signals, LiberaStateSignal* outSignal,
                                                                 uint32_t* hasSignal)
{
    return next(signals, outSignal, hasSignal, &liberafx::StateSignals::nextState);
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_next_gone(LiberaStateSignalsHandle signals, LiberaStateSignal* outSignal,
                                                                uint32_t* hasSignal)
{
    return next(signals, outSignal, hasSignal, &liberafx::StateSignals::nextGone);
}

LiberaResult LIBERA_INTEROP_CALL libera_state_signals_find(LiberaStateSignalsHandle signals, uint64_t effectId,
                                                           LiberaSpawnableHostHandle* outHost)
{
    if (!outHost) return LIBERA_INVALID_ARGUMENT;
    *outHost = 0;
    return withStore(signals, [&](liberafx::StateSignals& store) -> LiberaResult {
        if (const auto* host = store.find(effectId)) *outHost = host->sender();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_effect_id(LiberaSpawnableHostHandle host, uint64_t* outId)
{
    if (!outId) return LIBERA_INVALID_ARGUMENT;
    *outId = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        *outId = findSpawnableHost(host)->effectId();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_state_signals(LiberaSpawnableHostHandle host,
                                                                         LiberaStateSignalsHandle signals)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto store = std::shared_ptr<liberafx::StateSignals>{};
        if (signals)
        {
            const auto found = stores().items.find(signals);
            if (found == stores().items.end()) return LIBERA_INVALID_HANDLE;
            store = found->second;
        }
        return toLiberaResult(findSpawnableHost(host)->setStateSignals(std::move(store)));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_owner_state(LiberaSpawnableHostHandle host, uint32_t ownerHidden,
                                                                       uint32_t paused)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* effect = findSpawnableHost(host);
        effect->setOwnerHidden(ownerHidden != 0);
        effect->setPaused(paused != 0);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_end_play(LiberaSpawnableHostHandle host, uint32_t reason)
{
    if (reason < LIBERA_GONE_ENDED || reason > LIBERA_GONE_FAILED) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        findSpawnableHost(host)->endPlay(static_cast<liberafx::GoneReason>(reason));
        return LIBERA_OK;
    });
}
