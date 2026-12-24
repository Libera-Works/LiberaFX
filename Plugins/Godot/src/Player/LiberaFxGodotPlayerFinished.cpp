// #290 (docs/design/game-api.md §10): the end of a play. LiberaFxGlobals tells it at the end of the effects' frame, never from
// inside a call or an advance, so a handler may free the node.
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotPlayer.h"
#include "liberafx/engine/Live/LbLiveGame.h"
#include <algorithm>
#include <godot_cpp/classes/engine.hpp>
#include <utility>

namespace liberafx::godot_adapter {

void LiberaFxEffect::set_when_finished(int choice)
{
    whenFinished_ = std::clamp(choice, static_cast<int>(WHEN_FINISHED_NOTHING), static_cast<int>(WHEN_FINISHED_FREE));
}

void LiberaFxEffect::openPlay()
{
    closePlay(REASON_STOPPED, Result::Ok); // another package takes the place of this one
    if (std::exchange(hiddenByEnd_, false)) set_visible(true);
    if (godot::Engine::get_singleton()->is_editor_hint()) return; // no game runs in the editor
    playOpen_ = true;
    ++playNumber_;
}

void LiberaFxEffect::closePlay(FinishReason reason, Result why)
{
    if (!std::exchange(playOpen_, false)) return;
    auto* globals = LiberaFxGlobals::get_singleton();
    if (!globals) return;
    if (is_inside_tree()) static_cast<void>(shared_world()); // its frame tells the end, also when nothing has played yet
    auto message = String{};
    if (reason == REASON_FAILED) message = gpuError_.is_empty() ? String(liberafx::host::resultName(why).c_str()) : gpuError_;
    globals->queueEnd(*this, playNumber_, reason, why, message);
}

void LiberaFxEffect::tellEnd(std::uint64_t play, int reason, Result result, const String& message)
{
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    if (reason == REASON_FAILED) emit_signal("failed", code(result), message);
    if (!alive(self)) return;
    emit_signal("finished", reason);
    if (!alive(self) || is_queued_for_deletion() || play != playNumber_) return; // or it plays again
    if (whenFinished_ == WHEN_FINISHED_FREE) queue_free();
    else if (whenFinished_ == WHEN_FINISHED_HIDE && is_visible()) {
        set_visible(false);
        hiddenByEnd_ = true;
    }
}

void LiberaFxEffect::bindFinishedMethods()
{
    BIND_ENUM_CONSTANT(REASON_ENDED);
    BIND_ENUM_CONSTANT(REASON_STOPPED);
    BIND_ENUM_CONSTANT(REASON_FAILED);
    BIND_ENUM_CONSTANT(WHEN_FINISHED_NOTHING);
    BIND_ENUM_CONSTANT(WHEN_FINISHED_HIDE);
    BIND_ENUM_CONSTANT(WHEN_FINISHED_FREE);
    godot::ClassDB::bind_method(godot::D_METHOD("set_when_finished", "choice"), &LiberaFxEffect::set_when_finished);
    godot::ClassDB::bind_method(godot::D_METHOD("get_when_finished"), &LiberaFxEffect::get_when_finished);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "when_finished", godot::PROPERTY_HINT_ENUM, "Nothing,Hide,Free"),
        "set_when_finished", "get_when_finished");
    ADD_SIGNAL(godot::MethodInfo("failed", godot::PropertyInfo(godot::Variant::INT, "code"),
        godot::PropertyInfo(godot::Variant::STRING, "message")));
    ADD_SIGNAL(godot::MethodInfo("finished", godot::PropertyInfo(godot::Variant::INT, "reason", godot::PROPERTY_HINT_ENUM,
        "Ended,Stopped,Failed")));
}

void LiberaFxGlobals::queueEnd(const LiberaFxEffect& effect, std::uint64_t play, int reason, Result result, const godot::String& message)
{
    ends_.push_back({static_cast<std::uint64_t>(effect.get_instance_id()), play, reason, result, message});
}

// What a handler ends comes in the next frame: an effect that fails at once and is played again by its handler does not hold
// the frame.
void LiberaFxGlobals::deliverEnds()
{
    if (tellingEnds_ || ends_.empty()) return;
    tellingEnds_ = true;
    for (const auto& end : std::exchange(ends_, {}))
        if (auto* effect = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(end.node)))
            effect->tellEnd(end.play, end.reason, end.result, end.message);
    tellingEnds_ = false;
}

} // namespace liberafx::godot_adapter
