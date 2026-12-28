// #290 (docs/design/game-api.md §10): the end of a play. When it comes is Core's (LbStage.h): never from inside a call or an
// advance, so a handler may free the node.
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotPlayer.h"
#include <algorithm>
#include <godot_cpp/classes/engine.hpp>

namespace liberafx::godot_adapter {

static_assert(static_cast<int>(FinishReason::Failed) == LiberaFxEffect::REASON_FAILED && static_cast<int>(PlayState::Failed) == LiberaFxEffect::STATE_FAILED);

void LiberaFxEffect::set_when_finished(int choice)
{
    whenFinished_ = std::clamp(choice, static_cast<int>(WHEN_FINISHED_NOTHING), static_cast<int>(WHEN_FINISHED_FREE));
}

void LiberaFxEffect::tellError(const StageEvent& event)
{
    if (godot::Engine::get_singleton()->is_editor_hint()) return; // no game runs in the editor
    // What the engine's part found wrong says more than Core's name of the result.
    const auto own = event.play == player_->playNumber() && !gpuError_.is_empty();
    emit_signal("failed", code(event.result), own ? gpuError_ : String::utf8(event.message));
}

void LiberaFxEffect::tellFinished(const StageEvent& event)
{
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    if (!event.playsAgain) dropPlayback(); // its last frame is drawn
    if (godot::Engine::get_singleton()->is_editor_hint()) return;
    const auto play = event.play;
    emit_signal("finished", static_cast<int>(event.finish));
    if (!alive(self) || is_queued_for_deletion() || !player_ || play != player_->playNumber()) return; // or it plays again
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

} // namespace liberafx::godot_adapter
