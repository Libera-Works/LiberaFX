// What the running game is told of its effects: the State Signal (#352, docs/design/sound.md §2), and the one loop that calls every
// handler of an effect. What is told and in which order is Core's (LbStage.h).
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <utility>

namespace liberafx::godot_adapter {

bool LiberaFxGlobals::statesHeard() const { return !get_signal_connection_list("state_signal").is_empty(); }

const std::shared_ptr<Stage>& LiberaFxGlobals::stage()
{
    if (stage_) return stage_;
    auto options = StageOptions{};
    // No game runs in the editor, so nobody hears of states there.
    if (!godot::Engine::get_singleton()->is_editor_hint() && StateSignals::create(states_) == Result::Ok) options.signals = states_;
    if (Stage::create(options, stage_) != Result::Ok) godot::UtilityFunctions::push_error("LIBERA FX: no memory for the effects of the game.");
    return stage_;
}

LiberaFxEffect* LiberaFxGlobals::find_effect(std::int64_t effectId) const
{
    if (LiberaFxEffect::offMainThread("LiberaFxGlobals.find_effect", toldCalls_)) return nullptr;
    const auto* player = stage_ ? stage_->find(static_cast<std::uint64_t>(effectId)) : nullptr;
    return player ? LiberaFxEffect::of(player->user()) : nullptr;
}

void LiberaFxGlobals::listen()
{
    if (states_) states_->setHeard(statesHeard());
}

void LiberaFxGlobals::applyScopes(liberafx::Player* only)
{
    const auto* changes = static_cast<const StageScopeChange*>(nullptr);
    auto count = std::size_t{};
    if (stage_->scopes(changes, count, only) != Result::Ok || count == 0) return;
    // A scope that begins adds a node: a handler of SceneTree.node_added may end an instance, and this is called again.
    auto list = std::exchange(scopeChanges_, {});
    list.assign(changes, changes + count);
    for (const auto& change : list)
        if (auto* effect = LiberaFxEffect::of(change.user)) effect->scopeChanged(change);
    scopeChanges_ = std::move(list);
}

// A handler may do anything: free the node, end the tree, step an effect by hand. So nothing is read after it but the stage.
void LiberaFxGlobals::tellEvents()
{
    const auto stage = stage_;
    for (auto event = StageEvent{}; stage->nextEvent(event);) {
        auto* effect = event.player ? LiberaFxEffect::of(event.user) : nullptr;
        const auto gone = event.kind == StageEventKind::State && event.state == StateSignalType::Gone;
        if (effect && !gone && effect->is_queued_for_deletion()) {
            static_cast<void>(event.player->dropEvents());
            continue;
        }
        currentDelivery_ = ++lastDelivery_;
        switch (event.kind) {
        case StageEventKind::State:
            emit_signal("state_signal", static_cast<std::int64_t>(event.effect), static_cast<std::int64_t>(event.instance),
                static_cast<std::int64_t>(event.state), static_cast<std::int64_t>(event.gone));
            break;
        case StageEventKind::GlobalSignal: tellGlobal(event); break;
        case StageEventKind::Signal:
        case StageEventKind::Property: if (effect) effect->tellGameIo(event); break;
        case StageEventKind::Error: if (effect) effect->tellError(event); break;
        case StageEventKind::Finished: if (effect) effect->tellFinished(event); break;
        case StageEventKind::Instance: break;
        }
        currentDelivery_ = 0;
    }
}

void LiberaFxGlobals::bindStateMethods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("find_effect", "effect_id"), &LiberaFxGlobals::find_effect);
    ADD_SIGNAL(godot::MethodInfo("state_signal", godot::PropertyInfo(godot::Variant::INT, "effect_id"),
        godot::PropertyInfo(godot::Variant::INT, "instance_number"), godot::PropertyInfo(godot::Variant::INT, "type"),
        godot::PropertyInfo(godot::Variant::INT, "reason")));
    BIND_ENUM_CONSTANT(STATE_GONE);
    BIND_ENUM_CONSTANT(STATE_HIDDEN);
    BIND_ENUM_CONSTANT(STATE_SHOWN);
    BIND_ENUM_CONSTANT(STATE_PAUSED);
    BIND_ENUM_CONSTANT(STATE_RESUMED);
    BIND_ENUM_CONSTANT(GONE_NONE);
    BIND_ENUM_CONSTANT(GONE_ENDED);
    BIND_ENUM_CONSTANT(GONE_STOPPED);
    BIND_ENUM_CONSTANT(GONE_OWNER);
    BIND_ENUM_CONSTANT(GONE_FAILED);
    BIND_ENUM_CONSTANT(GONE_SWITCHED_OFF);
}

// ---- The effect's side ----

// What only the engine knows: is the node or one above it hidden?
void LiberaFxEffect::publishOwnerHidden() const
{
    if (auto* host = playing()) host->setOwnerHidden(is_inside_tree() && !is_visible_in_tree());
}

std::int64_t LiberaFxEffect::get_effect_id() const
{
    return !wrongThread("get_effect_id") && playing() ? static_cast<std::int64_t>(player_->effectId()) : 0;
}

} // namespace liberafx::godot_adapter
