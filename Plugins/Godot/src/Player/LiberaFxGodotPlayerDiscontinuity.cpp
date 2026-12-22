// LiberaEffectPlayer Owner Discontinuity (#128): game reports and auto-detected jumps of the owner (re-parenting,
// teleports) or the Game camera (cuts), published once through the reserved Game I/O inputs before an advance:
//   __LFX_DISCONTINUITY (1)           1 on the frame a discontinuity is published, else 0
//   __LFX_DISCONTINUITY_KIND (1)      the kind: >= 0 game-defined, -1 reattach, -2 teleport, -3 camera cut
//   __LFX_DISCONTINUITY_PREVIOUS (16) the transform before the jump (effect space, as OwnerMatrix / __LFX_CAMERA)
//   __LFX_DISCONTINUITY_NEXT (16)     the transform after the jump
// KIND, PREVIOUS and NEXT keep the last report between discontinuities. Core decides and writes them (#139,
// liberafx/engine/Host/LbFrameInputs.h); this file samples Godot.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotDebugPlayback.h"

namespace liberafx::godot_adapter {

godot::Transform3D LiberaEffectPlayer::ownerHostTransform() const
{
    auto owner = godot::Transform3D{};
    auto* ancestor = get_parent();
    while (ancestor && !Object::cast_to<godot::Node3D>(ancestor) && !Object::cast_to<godot::Viewport>(ancestor))
        ancestor = ancestor->get_parent();
    if (const auto* spatial = Object::cast_to<godot::Node3D>(ancestor); spatial && spatial->is_inside_tree())
        owner = spatial->get_global_transform();
    owner = owner * previewTransform_;
    return owner;
}

Camera3D* LiberaEffectPlayer::gameCamera() const
{
    auto* camera = static_cast<Camera3D*>(nullptr);
    if (!cameraPath_.is_empty()) camera = godot::Object::cast_to<Camera3D>(get_node_or_null(cameraPath_));
    if (!camera) {
        if (auto* viewport = get_viewport()) camera = viewport->get_camera_3d();
    }
    return camera;
}

std::uint64_t LiberaEffectPlayer::ownerParentIdentity() const
{
    const auto* parent = get_parent();
    return parent ? static_cast<std::uint64_t>(parent->get_instance_id()) : 0;
}

void LiberaEffectPlayer::resetDiscontinuity()
{
    frameInputs_.reset();
    cameraViewsPackage_ = nullptr; // a new playback reads its package's views again
    repeatFrame_ = false;
}

void LiberaEffectPlayer::report_owner_discontinuity(const godot::Transform3D& previous, const godot::Transform3D& next,
    int64_t kind)
{
    if (!Thread::is_main_thread()) return;
    // Negative kinds are reserved for auto-detection.
    frameInputs_.reportDiscontinuity(hostTransform(previous), hostTransform(next),
        static_cast<std::int32_t>(std::clamp<int64_t>(kind, 0, INT32_MAX)));
}

void LiberaEffectPlayer::report_owner_jump(int64_t kind)
{
    if (!Thread::is_main_thread()) return;
    // previous = the owner last published, next = the owner at the next publish.
    frameInputs_.reportDiscontinuity(static_cast<std::int32_t>(std::clamp<int64_t>(kind, 0, INT32_MAX)));
}

} // namespace liberafx::godot_adapter
