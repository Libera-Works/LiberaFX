// #290 (docs/design/game-api.md §10): the end of a play. LiberaFxGlobals tells it at the end of the effects' frame, never from
// inside a call or an advance, so a handler may free the node.
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/engine.hpp>
#include <utility>

namespace liberafx::godot_adapter {

void LiberaFxEffect::openPlay()
{
    closePlay(REASON_STOPPED); // another package takes the place of this one
    if (godot::Engine::get_singleton()->is_editor_hint()) return; // no game runs in the editor
    playOpen_ = true;
}

void LiberaFxEffect::closePlay(FinishReason reason)
{
    if (!std::exchange(playOpen_, false)) return;
    auto* globals = LiberaFxGlobals::get_singleton();
    if (!globals) return;
    if (is_inside_tree()) static_cast<void>(shared_world()); // its frame tells the end, also when nothing has played yet
    globals->queueEnd(*this, reason);
}

void LiberaFxEffect::tellEnd(int reason)
{
    emit_signal("finished", reason);
}

void LiberaFxEffect::bindFinishedMethods()
{
    BIND_ENUM_CONSTANT(REASON_ENDED);
    BIND_ENUM_CONSTANT(REASON_STOPPED);
    BIND_ENUM_CONSTANT(REASON_FAILED);
    ADD_SIGNAL(godot::MethodInfo("finished", godot::PropertyInfo(godot::Variant::INT, "reason", godot::PROPERTY_HINT_ENUM,
        "Ended,Stopped,Failed")));
}

void LiberaFxGlobals::queueEnd(const LiberaFxEffect& effect, int reason)
{
    ends_.push_back({static_cast<std::uint64_t>(effect.get_instance_id()), reason});
}

// What a handler ends comes in the next frame: an effect that fails at once and is played again by its handler does not hold
// the frame.
void LiberaFxGlobals::deliverEnds()
{
    if (tellingEnds_ || ends_.empty()) return;
    tellingEnds_ = true;
    for (const auto& end : std::exchange(ends_, {}))
        if (auto* effect = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(end.node)))
            effect->tellEnd(end.reason);
    tellingEnds_ = false;
}

} // namespace liberafx::godot_adapter
