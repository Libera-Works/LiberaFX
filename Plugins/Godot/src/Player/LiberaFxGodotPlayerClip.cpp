// LiberaFxEffect in an animation (#370, docs/design/clips.md §6): the property `active`, which an AnimationPlayer keys
// (true plays, false finishes), and what `clip_player` tells about the end of such a range.
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter {

using godot::Animation;
using godot::AnimationPlayer;

namespace player_clip_detail {

inline constexpr auto kLbTimeTolerance = 1e-4; // seconds: key times and the player's position are rounded

static AnimationPlayer* playerOf(std::uint64_t id)
{
    return godot::Object::cast_to<AnimationPlayer>(id ? godot::ObjectDB::get_instance(id) : nullptr);
}

// The track that keys `active` of this node; -1: none.
static int activeTrack(const AnimationPlayer& player, const Ref<Animation>& animation, const Node* effect)
{
    const auto* root = player.get_node_or_null(player.get_root_node());
    for (auto track = 0; root && track < animation->get_track_count(); ++track) {
        const auto path = animation->track_get_path(track);
        if (animation->track_get_type(track) == Animation::TYPE_VALUE && path.get_subname_count() == 1 &&
            String(path.get_subname(0)) == "active" && animation->track_is_enabled(track) && root->get_node_or_null(path) == effect) return track;
    }
    return -1;
}

// When this key takes effect: between two keys a continuous track turns a bool over halfway.
static double turnTime(const Animation& animation, int track, int key, bool forward)
{
    const auto time = static_cast<double>(animation.track_get_key_time(track, key));
    const auto before = forward ? key - 1 : key + 1;
    if (animation.value_track_get_update_mode(track) != Animation::UPDATE_CONTINUOUS || before < 0 || before >= animation.track_get_key_count(track)) return time;
    return (time + static_cast<double>(animation.track_get_key_time(track, before))) / 2;
}

// When the track that keys `active` of this node turns it off after `from`, in the direction the animation plays; the end
// of the animation when it does not. A looped animation may turn it off in its next round: the time is then past the end.
static double rangeEnd(const AnimationPlayer& player, const Ref<Animation>& animation, const Node* effect, double from, bool forward)
{
    const auto length = static_cast<double>(animation->get_length());
    const auto natural = forward ? length : 0.0;
    const auto track = activeTrack(player, animation, effect);
    if (track < 0) return natural;
    const auto keys = animation->track_get_key_count(track);
    const auto off = [&](int key) { return !static_cast<bool>(animation->track_get_key_value(track, key)); };
    for (auto step = 0; step < keys; ++step) {
        const auto key = forward ? step : keys - 1 - step;
        const auto time = turnTime(**animation, track, key, forward);
        if (off(key) && (forward ? time > from : time < from)) return time;
    }
    if (animation->get_loop_mode() == Animation::LOOP_LINEAR)
        for (auto step = 0; step < keys; ++step) {
            const auto key = forward ? step : keys - 1 - step;
            if (off(key)) return animation->track_get_key_time(track, key) + (forward ? length : -length);
        }
    return natural;
}

// How far one frame plays the animation.
static double frameLength(const AnimationPlayer& player)
{
    const auto frame = player.get_callback_mode_process() == godot::AnimationMixer::ANIMATION_CALLBACK_MODE_PROCESS_PHYSICS
        ? player.get_physics_process_delta_time() : player.get_process_delta_time();
    return frame * std::abs(static_cast<double>(player.get_playing_speed()));
}

static double loopLength(const AnimationPlayer& player, const Animation& animation)
{
    return player.has_section() ? player.get_section_end_time() - player.get_section_start_time() : static_cast<double>(animation.get_length());
}

// #456: has the last frame played over a whole range of this node, its key that turns `active` on and the next one, off?
static bool playedOverRange(const AnimationPlayer& player, const Ref<Animation>& animation, const Node* effect)
{
    const auto track = animation.is_valid() ? activeTrack(player, animation, effect) : -1;
    if (track < 0) return false;
    const auto forward = player.get_playing_speed() >= 0;
    const auto loops = animation->get_loop_mode() == Animation::LOOP_LINEAR;
    const auto keys = animation->track_get_key_count(track);
    const auto on = [&](int key) { return static_cast<bool>(animation->track_get_key_value(track, key)); };
    // How long ago the player was at this key, in seconds of the animation; negative: it has not been there.
    const auto ago = [&](int key) {
        const auto way = (player.get_current_animation_position() - turnTime(**animation, track, key, forward)) * (forward ? 1 : -1);
        return loops && way < -kLbTimeTolerance ? way + loopLength(player, **animation) : way;
    };
    for (auto key = 0; key < keys; ++key) {
        auto next = key + (forward ? 1 : -1);
        if (loops) next = (next + keys) % keys;
        if (next < 0 || next >= keys || !on(key) || on(next)) continue;
        if (ago(next) >= -kLbTimeTolerance && ago(next) <= ago(key) && ago(key) <= frameLength(player) + kLbTimeTolerance) return true;
    }
    return false;
}

static bool leavesForGood(const Node* node)
{
    for (; node; node = node->get_parent())
        if (node->is_queued_for_deletion()) return true;
    return false;
}

} // namespace player_clip_detail

using namespace player_clip_detail;

void LiberaFxEffect::set_active(bool on)
{
    if (wrongThread("set_active") || on == active_) return;
    // In the editor an animation only shows its value here: scrubbing plays nothing (docs/design/clips.md).
    if (godot::Engine::get_singleton()->is_editor_hint()) {
        active_ = on;
        return;
    }
    if (!is_inside_tree()) {
        // Taken out for a moment (_exit_tree), the range still plays, and ends here. Another one begins when the node is in a
        // tree: the first time with _ready, later with NOTIFICATION_POST_ENTER_TREE.
        if (!on && !clipWaits_ && outOfTree_) return endClip(CLIP_END_UNKNOWN);
        active_ = on;
        clipWaits_ = on && is_node_ready();
        return;
    }
    if (on) beginClip();
    else endClip(keyedClipEnd());
}

void LiberaFxEffect::beginClip()
{
    active_ = true;
    ++clipSerial_;
    watchClipPlayer();
    restart(); // from its start, also while the end of the range before still fades
}

// Remembers which animation keys this range, and listens for its end.
void LiberaFxEffect::watchClipPlayer()
{
    clip_ = {};
    if (clipPlayer_.is_empty()) return;
    auto* player = godot::Object::cast_to<AnimationPlayer>(get_node_or_null(clipPlayer_));
    if (!player) {
        if (!std::exchange(toldClipPlayer_, true))
            godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": clip_player is not an AnimationPlayer: ", String(clipPlayer_));
        return;
    }
    if (!player->is_playing()) return;
    clip_.player = static_cast<std::uint64_t>(player->get_instance_id());
    clip_.animation = player->get_current_animation();
    clip_.last = player->get_current_animation_position();
    const auto animation = player->get_animation(clip_.animation);
    if (animation.is_valid())
        clip_.length = std::abs(rangeEnd(*player, animation, this, clip_.last, player->get_playing_speed() >= 0) - clip_.last);
    player->connect("mixer_applied", callable_mp(this, &LiberaFxEffect::clipApplied));
    player->connect("animation_finished", callable_mp(this, &LiberaFxEffect::clipAnimationFinished));
    player->connect("current_animation_changed", callable_mp(this, &LiberaFxEffect::clipAnimationChanged));
    player->connect("tree_exiting", callable_mp(this, &LiberaFxEffect::clipPlayerLeaves));
}

void LiberaFxEffect::unwatchClipPlayer()
{
    auto* player = playerOf(clip_.player);
    clip_.player = 0;
    if (!player) return;
    player->disconnect("mixer_applied", callable_mp(this, &LiberaFxEffect::clipApplied));
    player->disconnect("animation_finished", callable_mp(this, &LiberaFxEffect::clipAnimationFinished));
    player->disconnect("current_animation_changed", callable_mp(this, &LiberaFxEffect::clipAnimationChanged));
    player->disconnect("tree_exiting", callable_mp(this, &LiberaFxEffect::clipPlayerLeaves));
}

// How far the player has come since the last frame, always positive; negative when that is not what one frame plays:
// somebody has moved it.
double LiberaFxEffect::clipStep() const
{
    auto* player = playerOf(clip_.player);
    const auto animation = player->get_animation(clip_.animation);
    const auto speed = static_cast<double>(player->get_playing_speed());
    auto step = (player->get_current_animation_position() - clip_.last) * (speed < 0 ? -1 : 1);
    const auto loop = animation.is_valid() ? animation->get_loop_mode() : Animation::LOOP_NONE;
    if (loop == Animation::LOOP_PINGPONG) step = std::abs(step);
    if (loop == Animation::LOOP_LINEAR && step < -kLbTimeTolerance) step += loopLength(*player, **animation);
    return step < -kLbTimeTolerance || step > frameLength(*player) + kLbTimeTolerance ? -1 : std::max(step, 0.0);
}

// Why `active` was set to false. Only what the player proves: a key that the animation has played up to, or a jump.
LiberaFxEffect::ClipEnd LiberaFxEffect::keyedClipEnd()
{
    auto* player = playerOf(clip_.player);
    if (!player || !player->is_playing() || String(player->get_current_animation()) != clip_.animation ||
        player->get_callback_mode_process() == godot::AnimationMixer::ANIMATION_CALLBACK_MODE_PROCESS_MANUAL) return CLIP_END_UNKNOWN;
    const auto step = clipStep();
    if (step < 0) return CLIP_END_JUMPED;
    if (clip_.played + step >= clip_.length - kLbTimeTolerance) return CLIP_END_REACHED_END;
    // Turned on and off in one frame: the player was past the end when the range began, so clip_.length is not this range's.
    const auto atOnce = clip_.played <= 0 && step <= kLbTimeTolerance;
    return atOnce && playedOverRange(*player, player->get_animation(clip_.animation), this) ? CLIP_END_REACHED_END : CLIP_END_UNKNOWN;
}

void LiberaFxEffect::clipApplied()
{
    auto* player = playerOf(clip_.player);
    if (!player || !player->is_playing() || String(player->get_current_animation()) != clip_.animation) return;
    const auto position = static_cast<double>(player->get_current_animation_position());
    // A jump inside the range goes on from where it lands.
    const auto step = clipStep();
    clip_.playedBeforeJump = step < 0 ? clip_.played : -1;
    if (step >= 0) clip_.played += step;
    else clip_.played = std::max(0.0, clip_.played + (position - clip_.last) * (player->get_playing_speed() < 0 ? -1 : 1));
    clip_.last = position;
}

void LiberaFxEffect::clipAnimationFinished(const godot::StringName& name)
{
    if (String(name) == clip_.animation) endClip(CLIP_END_REACHED_END);
}

// stop(), or another animation took over; an animation that ends has said so before.
void LiberaFxEffect::clipAnimationChanged(const String& name)
{
    if (name == clip_.animation) return;
    // stop() moves the player to its start before it says so: that jump is not the range's progress.
    if (name.is_empty() && clip_.playedBeforeJump >= 0) clip_.played = clip_.playedBeforeJump;
    endClip(CLIP_END_INTERRUPTED);
}

void LiberaFxEffect::clipPlayerLeaves()
{
    callable_mp(this, &LiberaFxEffect::endClipWithoutPlayer).call_deferred(static_cast<std::int64_t>(clipSerial_)); // it may be moving to another parent
}

void LiberaFxEffect::endClipWithoutPlayer(std::int64_t serial)
{
    if (!active_ || serial != static_cast<std::int64_t>(clipSerial_)) return;
    const auto* player = playerOf(clip_.player);
    if (!player || !player->is_inside_tree()) endClip(CLIP_END_OWNER_GONE);
}

// The node leaves: at once when it is being freed, otherwise when it does not come back (stopUnlessBack).
void LiberaFxEffect::clipOwnerLeaves(bool forGood)
{
    if (active_ && !clipWaits_ && !godot::Engine::get_singleton()->is_editor_hint() && (forGood || leavesForGood(this))) endClip(CLIP_END_OWNER_GONE);
}

void LiberaFxEffect::endClip(ClipEnd reason)
{
    if (!active_) return;
    const auto progress = reason == CLIP_END_REACHED_END ? 1.0
        : clip_.length > 0 ? std::clamp(clip_.played / clip_.length, 0.0, 1.0) : 0.0;
    active_ = false;
    unwatchClipPlayer();
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    const auto serial = clipSerial_;
    auto handled = false;
    GDVIRTUAL_CALL(_clip_ending, reason, progress, handled);
    if (!alive(self) || serial != clipSerial_) return; // the script has freed it, or has begun another range
    if (!handled) finish();
    emit_signal("clip_ended", reason, progress);
}

void LiberaFxEffect::bindClipMethods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("set_active", "active"), &LiberaFxEffect::set_active);
    godot::ClassDB::bind_method(godot::D_METHOD("get_active"), &LiberaFxEffect::get_active);
    godot::ClassDB::bind_method(godot::D_METHOD("set_clip_player", "path"), &LiberaFxEffect::set_clip_player);
    godot::ClassDB::bind_method(godot::D_METHOD("get_clip_player"), &LiberaFxEffect::get_clip_player);
    ADD_GROUP("Animation", "");
    // Of the animation that plays, not a setting: in the Inspector, where it gets its key, but not saved.
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "active", godot::PROPERTY_HINT_NONE, "", godot::PROPERTY_USAGE_EDITOR),
        "set_active", "get_active");
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::NODE_PATH, "clip_player", godot::PROPERTY_HINT_NODE_PATH_VALID_TYPES, "AnimationPlayer"),
        "set_clip_player", "get_clip_player");
    BIND_ENUM_CONSTANT(CLIP_END_UNKNOWN);
    BIND_ENUM_CONSTANT(CLIP_END_REACHED_END);
    BIND_ENUM_CONSTANT(CLIP_END_BLENDING_OUT);
    BIND_ENUM_CONSTANT(CLIP_END_INTERRUPTED);
    BIND_ENUM_CONSTANT(CLIP_END_JUMPED);
    BIND_ENUM_CONSTANT(CLIP_END_OWNER_GONE);
    GDVIRTUAL_BIND(_clip_ending, "reason", "progress");
    ADD_SIGNAL(godot::MethodInfo("clip_ended", godot::PropertyInfo(godot::Variant::INT, "reason", godot::PROPERTY_HINT_ENUM,
        "Unknown,Reached End,Blending Out,Interrupted,Jumped,Owner Gone"), godot::PropertyInfo(godot::Variant::FLOAT, "progress")));
}

} // namespace liberafx::godot_adapter
