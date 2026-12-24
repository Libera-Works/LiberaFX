// The State Signal of the running game (#352, docs/design/sound.md §2): the rules are Core's (LbStateSignals.h).
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/engine.hpp>

namespace liberafx::godot_adapter {

bool LiberaFxGlobals::statesHeard() const { return !get_signal_connection_list("state_signal").is_empty(); }

LiberaFxEffect* LiberaFxGlobals::find_effect(std::int64_t effectId) const
{
    if (LiberaFxEffect::offMainThread("LiberaFxGlobals.find_effect", toldCalls_)) return nullptr;
    const auto id = static_cast<std::uint64_t>(effectId);
    const auto found = players_.find(id);
    if (!states_ || found == players_.end() || !states_->find(id)) return nullptr;
    return godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(found->second));
}

void LiberaFxGlobals::joinStates(LiberaFxEffect& effect, SpawnableHost& host)
{
    if (godot::Engine::get_singleton()->is_editor_hint()) return; // no game runs in the editor
    if (!states_ && StateSignals::create(states_) != Result::Ok) return;
    states_->setHeard(statesHeard());
    if (host.setStateSignals(states_) == Result::Ok) players_[host.effectId()] = static_cast<std::uint64_t>(effect.get_instance_id());
}

void LiberaFxGlobals::leaveStates(std::uint64_t effect)
{
    players_.erase(effect);
}

void LiberaFxGlobals::tell(const StateSignal& signal)
{
    telling_ = true;
    emit_signal("state_signal", static_cast<std::int64_t>(signal.effect), static_cast<std::int64_t>(signal.instance),
        static_cast<std::int64_t>(signal.type), static_cast<std::int64_t>(signal.reason));
    telling_ = false;
}

void LiberaFxGlobals::deliverStates()
{
    if (statesTold_ || telling_ || delivering_ || !states_) return;
    statesTold_ = true;
    states_->setHeard(statesHeard());
    if (states_->heard())
        for (const auto& [id, node] : players_)
            if (const auto* effect = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(node))) effect->publishOwnerState();
    static_cast<void>(states_->collect());
    for (auto signal = StateSignal{}; states_->nextState(signal);) tell(signal);
}

void LiberaFxGlobals::deliver()
{
    if (telling_ || delivering_) return; // in a handler: the delivery around it goes on with the rest
    deliverStates();
    deliverGlobals();
    if (states_)
        for (auto signal = StateSignal{}; states_->nextGone(signal);) tell(signal);
    statesTold_ = false;
    deliverEnds(); // #290: last, as a handler may free any effect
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

// The Play is over; for this reason, if it still ran.
void LiberaFxEffect::endStates(GoneReason reason)
{
    if (reason == GoneReason::OwnerGone) playOpen_ = false; // #290: nobody is told
    if (!playback_ || !playback_->packageHost) return;
    playback_->packageHost->endPlay(reason);
    if (auto* globals = LiberaFxGlobals::get_singleton()) globals->leaveStates(playback_->packageHost->effectId());
}

// What only the engine knows: is the node or one above it hidden, and does the game hold this effect?
void LiberaFxEffect::publishOwnerState() const
{
    if (!playback_ || !playback_->packageHost) return;
    playback_->packageHost->setOwnerHidden(is_inside_tree() && !is_visible_in_tree());
    playback_->packageHost->setPaused(paused_);
}

std::int64_t LiberaFxEffect::get_effect_id() const
{
    if (wrongThread("get_effect_id") || !playback_ || !playback_->packageHost) return 0;
    return static_cast<std::int64_t>(playback_->packageHost->effectId());
}

} // namespace liberafx::godot_adapter
