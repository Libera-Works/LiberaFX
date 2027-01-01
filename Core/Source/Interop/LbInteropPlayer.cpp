// #574: the C interface of the playback of a running game (liberafx/Player.h).
#include "LbInteropInternal.h"
#include "liberafx/Player.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbGameCall.h"
#include "liberafx/engine/Host/LbStage.h"

#include <string>

using namespace liberafx::interop_detail;
auto effectWorldFind(LiberaEffectWorldHandle world, liberafx::EffectWorld*& out) -> LiberaResult; // LbInteropEffectWorld.cpp

namespace liberafx::interop_detail {
auto toLiberaEvent(const liberafx::NamedIoEvent& event) noexcept -> LiberaGameIoEvent
{
    auto out = LiberaGameIoEvent{};
    std::memcpy(out.containerId, event.identity.containerId, 16);
    out.instanceId = event.identity.instanceId;
    out.portIndex = event.portIndex;
    out.kind = static_cast<std::uint8_t>(event.kind);
    out.width = event.width;
    out.isColor = event.isColor ? 1 : 0;
    std::copy(std::begin(event.values), std::end(event.values), out.values);
    std::copy(std::begin(event.position), std::end(event.position), out.position);
    out.properties = event.properties;
    out.effectId = event.effect;
    out.instanceNumber = event.instance;
    return out;
}
auto toLiberaEvent(const liberafx::SpawnableHostEvent& event) noexcept -> LiberaSpawnableHostEvent
{
    auto out = LiberaSpawnableHostEvent{};
    out.kind = static_cast<std::uint32_t>(event.kind);
    std::memcpy(out.containerId, event.containerId, 16);
    out.instanceId = event.instanceId;
    out.time = event.time;
    out.seed = event.seed;
    std::memcpy(out.signalNodeId, event.signalNodeId, 16);
    out.parentInstanceId = event.parentInstanceId;
    return out;
}
auto toLiberaEvent(const liberafx::GlobalSignalEvent& event) noexcept -> LiberaGlobalSignal
{
    auto out = LiberaGlobalSignal{};
    out.structSize = sizeof(LiberaGlobalSignal);
    out.width = event.width;
    std::memcpy(out.id, event.id.data(), event.id.size());
    out.host = event.sender;
    out.effectTime = event.time;
    std::copy(std::begin(event.values), std::end(event.values), out.values);
    std::copy(std::begin(event.position), std::end(event.position), out.position);
    out.properties = event.properties;
    out.effectId = event.effect;
    out.instanceNumber = event.instance;
    return out;
}
} // namespace liberafx::interop_detail

namespace interop_player_detail {
struct NativeStage final {
    std::thread::id owner = std::this_thread::get_id();
    std::shared_ptr<liberafx::Stage> stage;
    std::size_t players = 0;
    std::vector<LiberaStageItem> items;
    liberafx::StageItem* advancing = nullptr; // whose results the items get
    std::vector<LiberaStageScope> scopes;
    std::vector<liberafx::Player*> step;
    std::string message;
};
struct NativePlayer final {
    std::shared_ptr<NativeStage> stage;
    std::unique_ptr<liberafx::Player> player;
    std::uint64_t user = 0;
};
// Never destroyed: at the end of the program a host that a player still has would look for its handle in a table that is gone.
auto stages() -> std::unordered_map<LiberaStageHandle, std::shared_ptr<NativeStage>>&
{
    static auto& value = *new std::unordered_map<LiberaStageHandle, std::shared_ptr<NativeStage>>{};
    return value;
}
auto players() -> std::unordered_map<LiberaPlayerHandle, NativePlayer>&
{
    static auto& value = *new std::unordered_map<LiberaPlayerHandle, NativePlayer>{};
    return value;
}

template <class Function>
auto withStage(LiberaStageHandle handle, Function function, bool anyThread = false) noexcept -> LiberaResult
{
    return guarded([&]() -> LiberaResult {
        const auto found = stages().find(handle);
        if (found == stages().end()) return LIBERA_INVALID_HANDLE;
        if (!anyThread && found->second->owner != std::this_thread::get_id()) return LIBERA_BUSY;
        const auto stage = found->second;
        return function(*stage);
    });
}
template <class Function>
auto withPlayer(LiberaPlayerHandle handle, Function function) noexcept -> LiberaResult
{
    return guarded([&]() -> LiberaResult {
        const auto found = players().find(handle);
        if (found == players().end()) return LIBERA_INVALID_HANDLE;
        if (found->second.stage->owner != std::this_thread::get_id()) return LIBERA_BUSY;
        return function(found->second);
    });
}

// Does a job of libera_spawnable_debug_submit have the host of this player? Until it is polled, the host is the worker's.
auto debugJobRuns(const liberafx::Player& player) noexcept -> bool
{
#if defined(_WIN32)
    const auto found = player.host() ? spawnableHosts.find(player.host()->sender()) : spawnableHosts.end();
    return found != spawnableHosts.end() && found->second.debug && found->second.debug->job.pending();
#else
    (void)player;
    return false;
#endif
}

auto toResult(int32_t result) noexcept -> liberafx::Result
{
    return result == LIBERA_ARITHMETIC_OVERFLOW ? liberafx::Result::ArithmeticOverflow
        : result == LIBERA_OUT_OF_MEMORY || result == LIBERA_INTERNAL_ERROR || result < 0 || result > LIBERA_COUNTER_OVERFLOW
        ? liberafx::Result::InsufficientWork : static_cast<liberafx::Result>(result);
}

auto copyText(const std::string& text, char* destination, uint64_t capacity, uint64_t* outByteCount) noexcept -> LiberaResult
{
    *outByteCount = text.size();
    if (!capacity) return LIBERA_OK;
    const auto count = std::min<std::size_t>(text.size(), static_cast<std::size_t>(capacity) - 1);
    std::memcpy(destination, text.data(), count);
    destination[count] = 0;
    return LIBERA_OK;
}

// The user of a player that is still there; 0 for one that has been released.
auto userOf(std::uint64_t player) noexcept -> std::uint64_t
{
    const auto found = players().find(player);
    return found == players().end() ? 0 : found->second.user;
}

auto give(NativeStage& native, liberafx::StageItem* items, std::size_t count, const LiberaStageItem** outItems, uint32_t* outCount)
    -> LiberaResult
{
    native.items.resize(count);
    native.advancing = items;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& item = items[index];
        native.items[index] = {item.user, userOf(item.user), item.host->sender(), item.time, item.delta, LIBERA_NOT_READY, item.play};
    }
    *outItems = native.items.data();
    *outCount = static_cast<uint32_t>(count);
    return LIBERA_OK;
}
static_assert(static_cast<int>(liberafx::PlayState::Failed) == LIBERA_PLAY_FAILED &&
              static_cast<int>(liberafx::PlayState::Ending) == LIBERA_PLAY_ENDING &&
              static_cast<int>(liberafx::StageEventKind::Finished) == LIBERA_PLAYER_EVENT_FINISHED &&
              static_cast<int>(liberafx::StageEventKind::GlobalSignal) == LIBERA_PLAYER_EVENT_GLOBAL_SIGNAL &&
              static_cast<int>(liberafx::FinishReason::Failed) == LIBERA_FINISHED_FAILED);
} // namespace interop_player_detail
using namespace interop_player_detail;

// LbInteropEffectWorld.cpp calls it before a world goes, under the library lock.
void stagesForgetWorld(const liberafx::EffectWorld& world)
{
    for (const auto& entry : stages()) (void)entry.second->stage->forgetWorld(world);
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_create(const LiberaStageOptions* options, LiberaStageHandle* outStage)
{
    if (!options || !outStage || options->structSize != sizeof(LiberaStageOptions)) return LIBERA_INVALID_ARGUMENT;
    *outStage = 0;
    return guarded([&]() -> LiberaResult {
        auto native = std::make_shared<NativeStage>();
        auto converted = liberafx::StageOptions{};
        converted.scopes = options->withoutScopes == 0;
        converted.signals = findStateSignals(options->signals);
        converted.globals = findGlobalGameIo(options->globals);
        if ((options->signals && !converted.signals) || (options->globals && !converted.globals)) return LIBERA_INVALID_HANDLE;
        if (const auto result = liberafx::Stage::create(converted, native->stage); result != liberafx::Result::Ok) return toLiberaResult(result);
        if (!nextHandle) return LIBERA_INSUFFICIENT_WORK;
        stages().emplace(nextHandle, std::move(native));
        *outStage = nextHandle++;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_set_globals(LiberaStageHandle stage, LiberaGlobalIoHandle globals)
{
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto store = findGlobalGameIo(globals);
        if (globals && !store) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native.stage->setGlobals(std::move(store)));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_find_player(LiberaStageHandle stage, uint64_t effectId, LiberaPlayerHandle* outPlayer)
{
    if (!outPlayer) return LIBERA_INVALID_ARGUMENT;
    *outPlayer = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        const auto* player = native.stage->find(effectId);
        *outPlayer = player ? player->user() : 0;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_release(LiberaStageHandle stage)
{
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        if (native.players) return LIBERA_BUSY;
        stages().erase(stage);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_create(LiberaStageHandle stage, uint64_t user, LiberaPlayerHandle* outPlayer)
{
    if (!outPlayer) return LIBERA_INVALID_ARGUMENT;
    *outPlayer = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        if (!nextHandle) return LIBERA_INSUFFICIENT_WORK;
        auto player = std::make_unique<liberafx::Player>(native.stage, nextHandle);
        players().emplace(nextHandle, NativePlayer{stages().at(stage), std::move(player), user});
        ++native.players;
        *outPlayer = nextHandle++;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_release(LiberaPlayerHandle player)
{
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        --native.stage->players;
        players().erase(player);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_set_heard(LiberaPlayerHandle player, uint32_t kinds)
{
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        native.player->setHeard(kinds);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_play(LiberaPlayerHandle player, uint32_t* needsHost)
{
    if (!needsHost) return LIBERA_INVALID_ARGUMENT;
    *needsHost = 0;
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        auto needs = false;
        const auto result = native.player->play(needs);
        *needsHost = needs ? 1 : 0;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_begin(LiberaPlayerHandle player, LiberaSpawnableHostHandle host)
{
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        const auto found = spawnableHosts.find(host);
        if (found == spawnableHosts.end() || found->second.playerOwned) return LIBERA_INVALID_HANDLE;
        if (found->second.ownerThread != std::this_thread::get_id()) return LIBERA_BUSY;
        // The host lives as long as the player or an event needs it. The library lock is held whenever one lets it go.
        auto owned = std::shared_ptr<liberafx::SpawnableHost>(found->second.get(), [host](liberafx::SpawnableHost*) {
            const auto entry = spawnableHosts.find(host);
            if (entry == spawnableHosts.end()) return;
            entry->second.playerOwned = false;
#if defined(_WIN32)
            entry->second.debug.reset(); // waits for its job, which would keep the pool from taking the host back
#endif
            if (entry->second.poolOwner) (void)releasePooledSpawnableHost(host);
            else spawnableHosts.erase(entry);
        });
        found->second.playerOwned = true;
        return toLiberaResult(native.player->begin(std::move(owned)));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_fail(LiberaPlayerHandle player, int32_t why, const char* message)
{
    if (why == LIBERA_OK) return LIBERA_INVALID_ARGUMENT;
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        return toLiberaResult(native.player->fail(toResult(why), message));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_stop(LiberaPlayerHandle player, const char* signalName)
{
    return withPlayer(player, [&](NativePlayer& native) { return toLiberaResult(native.player->stop(signalName)); });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_finish(LiberaPlayerHandle player, double seconds)
{
    return withPlayer(player, [&](NativePlayer& native) { return toLiberaResult(native.player->finish(seconds)); });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_set_paused(LiberaPlayerHandle player, uint32_t paused)
{
    return withPlayer(player, [&](NativePlayer& native) { return toLiberaResult(native.player->setPaused(paused != 0)); });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_drop_events(LiberaPlayerHandle player)
{
    return withPlayer(player, [&](NativePlayer& native) { return toLiberaResult(native.player->dropEvents()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_hold(LiberaPlayerHandle player, uint32_t on)
{
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        return !on && debugJobRuns(*native.player) ? LIBERA_BUSY : toLiberaResult(native.player->hold(on != 0));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_state(LiberaPlayerHandle player, LiberaPlayerState* outState)
{
    if (!outState || outState->structSize != sizeof(LiberaPlayerState)) return LIBERA_INVALID_ARGUMENT;
    return withPlayer(player, [&](NativePlayer& native) -> LiberaResult {
        const auto& from = *native.player;
        auto state = LiberaPlayerState{};
        state.structSize = sizeof(LiberaPlayerState);
        state.state = static_cast<std::uint32_t>(from.state());
        state.paused = from.paused() ? 1 : 0;
        state.play = from.playNumber();
        state.effectId = from.effectId();
        state.host = from.valueHost() ? from.valueHost()->sender() : 0;
        state.effectTime = from.effectTime();
        state.realTime = from.realTime();
        state.lastResult = toLiberaResult(from.lastResult());
        *outState = state;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_last_error(LiberaPlayerHandle player, char* destination, uint64_t capacity,
                                                          uint64_t* outByteCount)
{
    if (!outByteCount || (!destination && capacity)) return LIBERA_INVALID_ARGUMENT;
    return withPlayer(player, [&](NativePlayer& native) { return copyText(native.player->lastMessage(), destination, capacity, outByteCount); });
}

static auto readGameCall(const LiberaGameCall* from, liberafx::GameCall& call, std::vector<liberafx::PackageGameIoPort>& ports) -> bool
{
    if (!from || from->structSize < sizeof(LiberaGameCall) || from->kind > LIBERA_GAME_CALL_SEND_SIGNAL || (from->package && from->packageBytes > SIZE_MAX)) return false;
    call.kind = static_cast<liberafx::GameCallKind>(from->kind);
    call.name = liberafx::NameId::of(from->name);
    call.text = from->text ? from->text : "";
    call.values = from->values;
    call.width = from->width;
    if (from->space >= 0) call.space = static_cast<liberafx::SpatialValueKind>(from->space);
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // that the asset holds
    if (from->package && liberafx::host::processEffectPlans().get(from->package, static_cast<std::size_t>(from->packageBytes), plan) == liberafx::Result::Ok)
        ports = plan->gameIoPorts(); // broken: Play says so
    return true;
}

LiberaResult LIBERA_INTEROP_CALL libera_game_call_check(const LiberaGameCall* from)
{
    return guarded([&]() -> LiberaResult {
        auto call = liberafx::GameCall{};
        auto ports = std::vector<liberafx::PackageGameIoPort>{};
        return readGameCall(from, call, ports) ? toLiberaResult(liberafx::checkGameCall(ports, call)) : LIBERA_INVALID_ARGUMENT;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_player_refused(LiberaPlayerHandle player, const LiberaGameCall* from, LiberaResult why,
    char* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!from || !destination || !capacity || !outByteCount) return LIBERA_INVALID_ARGUMENT;
    const auto tell = [&]() -> LiberaResult {
        auto call = liberafx::GameCall{};
        auto ports = std::vector<liberafx::PackageGameIoPort>{};
        if (!readGameCall(from, call, ports)) return LIBERA_INVALID_ARGUMENT;
        return copyText(liberafx::gameCallProblem(ports, call, toResult(why)), destination, capacity, outByteCount);
    };
    if (!liberafx::isGameCallMistake(toResult(why))) return copyText({}, destination, capacity, outByteCount);
    if (player == 0) return guarded(tell);
    return withPlayer(player, [&](NativePlayer& native) {
        return native.player->firstMistake(static_cast<liberafx::GameCallKind>(from->kind), liberafx::NameId::of(from->name), toResult(why)) ? tell() : copyText({}, destination, capacity, outByteCount);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_add(LiberaStageHandle stage, LiberaEffectWorldHandle world, const LiberaStageAdd* add)
{
    if (!add) return LIBERA_INVALID_ARGUMENT;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto* target = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto result = effectWorldFind(world, target); result != LIBERA_OK) return result;
        const auto found = players().find(add->player);
        if (found == players().end()) return LIBERA_INVALID_HANDLE;
#if defined(_WIN32)
        if (const auto* host = found->second.player->host())
            if (const auto entry = spawnableHosts.find(host->sender()); entry != spawnableHosts.end() && entry->second.debug) return LIBERA_BUSY;
#endif
        return toLiberaResult(native.stage->add(*target, *found->second.player, {add->delta, add->timeScale, add->scene, add->flags}));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_begin_frame(LiberaStageHandle stage, LiberaEffectWorldHandle world, double worldDelta,
                                                          const LiberaStageItem** outItems, uint32_t* outCount)
{
    if (!outItems || !outCount) return LIBERA_INVALID_ARGUMENT;
    *outItems = nullptr;
    *outCount = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto* target = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto result = effectWorldFind(world, target); result != LIBERA_OK) return result;
        auto* items = static_cast<liberafx::StageItem*>(nullptr);
        auto count = std::size_t{};
        const auto result = native.stage->beginFrame(*target, worldDelta, items, count);
        return result == liberafx::Result::Ok ? give(native, items, count, outItems, outCount) : toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_begin_step(LiberaStageHandle stage, LiberaEffectWorldHandle world,
    const LiberaPlayerHandle* handles, uint32_t playerCount, double delta, uint32_t flags, const LiberaStageItem** outItems,
    uint32_t* outCount)
{
    if (!outItems || !outCount || (playerCount && !handles)) return LIBERA_INVALID_ARGUMENT;
    *outItems = nullptr;
    *outCount = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto* target = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto result = effectWorldFind(world, target); result != LIBERA_OK) return result;
        native.step.clear();
        for (auto index = 0u; index < playerCount; ++index)
        {
            const auto found = players().find(handles[index]);
            if (found == players().end()) return LIBERA_INVALID_HANDLE;
            native.step.push_back(found->second.player.get());
        }
        auto* items = static_cast<liberafx::StageItem*>(nullptr);
        auto count = std::size_t{};
        const auto result = native.stage->beginStep(*target, native.step.data(), native.step.size(), delta, flags, items, count);
        return result == liberafx::Result::Ok ? give(native, items, count, outItems, outCount) : toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_advance(LiberaStageHandle stage)
{
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        const auto result = native.stage->advance();
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        for (auto index = std::size_t{}; index < native.items.size(); ++index)
            native.items[index].result = toLiberaResult(native.advancing[index].result);
        return LIBERA_OK;
    }, true);
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_gather(LiberaStageHandle stage, LiberaPlayerHandle player)
{
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        const auto found = players().find(player);
        if (found == players().end()) return LIBERA_INVALID_HANDLE;
        return debugJobRuns(*found->second.player) ? LIBERA_BUSY : toLiberaResult(native.stage->gather(*found->second.player));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_scopes(LiberaStageHandle stage, LiberaPlayerHandle player,
                                                     const LiberaStageScope** outScopes, uint32_t* outCount)
{
    if (!outScopes || !outCount) return LIBERA_INVALID_ARGUMENT;
    *outScopes = nullptr;
    *outCount = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto* only = static_cast<liberafx::Player*>(nullptr);
        if (player)
        {
            const auto found = players().find(player);
            if (found == players().end()) return LIBERA_INVALID_HANDLE;
            only = found->second.player.get();
        }
        const auto* changes = static_cast<const liberafx::StageScopeChange*>(nullptr);
        auto count = std::size_t{};
        if (const auto result = native.stage->scopes(changes, count, only); result != liberafx::Result::Ok) return toLiberaResult(result);
        native.scopes.resize(count);
        for (auto index = std::size_t{}; index < count; ++index)
        {
            const auto& change = changes[index];
            native.scopes[index] = {change.user, userOf(change.user), change.play, change.slot, change.began ? 1u : 0u, 0, toLiberaEvent(change.event)};
        }
        *outScopes = native.scopes.data();
        *outCount = static_cast<uint32_t>(count);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_next_event(LiberaStageHandle stage, LiberaPlayerEvent* outEvent, uint32_t* hasEvent)
{
    if (!outEvent || !hasEvent || outEvent->structSize != sizeof(LiberaPlayerEvent)) return LIBERA_INVALID_ARGUMENT;
    *hasEvent = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto event = liberafx::StageEvent{};
        if (!native.stage->nextEvent(event)) return LIBERA_OK;
        outEvent->kind = static_cast<std::uint32_t>(event.kind);
        outEvent->player = event.player ? event.user : 0;
        outEvent->user = event.player ? userOf(event.user) : 0;
        outEvent->effectId = event.effect;
        outEvent->instanceNumber = event.instance;
        outEvent->play = event.play;
        outEvent->state = static_cast<std::uint32_t>(event.state);
        outEvent->reason = event.kind == liberafx::StageEventKind::Finished ? static_cast<std::uint32_t>(event.finish)
            : static_cast<std::uint32_t>(event.gone);
        outEvent->playsAgain = event.playsAgain ? 1 : 0;
        outEvent->result = toLiberaResult(event.result);
        outEvent->reserved = 0;
        outEvent->host = event.host ? event.host->sender() : 0;
        if (event.signal) outEvent->gameIo = toLiberaEvent(*event.signal);
        if (event.global) outEvent->global = toLiberaEvent(*event.global);
        if (event.lifecycle) outEvent->lifecycle = toLiberaEvent(*event.lifecycle);
        native.message = event.message;
        *hasEvent = 1;
        return LIBERA_OK;
    });
}

static auto eventProperty(LiberaStageHandle stage, liberafx::NameId name, double values[16], uint32_t* outWidth) -> LiberaResult
{
    if (!name || !values || !outWidth) return LIBERA_INVALID_ARGUMENT;
    *outWidth = 0;
    return withStage(stage, [&](NativeStage& native) -> LiberaResult {
        auto width = std::uint8_t{};
        const auto result = native.stage->eventProperty(name, values, width);
        *outWidth = width;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_event_property(LiberaStageHandle stage, const char* name, double values[16], uint32_t* outWidth)
{
    return eventProperty(stage, name, values, outWidth);
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_event_property_by_id(LiberaStageHandle stage, uint64_t name, double values[16], uint32_t* outWidth)
{
    return eventProperty(stage, liberafx::NameId::of(name), values, outWidth);
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_event_message(LiberaStageHandle stage, char* destination, uint64_t capacity,
                                                            uint64_t* outByteCount)
{
    if (!outByteCount || (!destination && capacity)) return LIBERA_INVALID_ARGUMENT;
    return withStage(stage, [&](NativeStage& native) { return copyText(native.message, destination, capacity, outByteCount); });
}

LiberaResult LIBERA_INTEROP_CALL libera_stage_end_frame(LiberaStageHandle stage)
{
    return withStage(stage, [&](NativeStage& native) { return toLiberaResult(native.stage->endFrame()); });
}
