// LiberaFxEffect Owner Discontinuity (#128): game reports and auto-detected jumps of the owner (re-parenting,
// teleports) or the Game camera (cuts), published once through the reserved Game I/O inputs before an advance:
//   __LFX_DISCONTINUITY (1)           1 on the frame a discontinuity is published, else 0
//   __LFX_DISCONTINUITY_KIND (1)      the kind: >= 0 game-defined, -1 reattach, -2 teleport, -3 camera cut
//   __LFX_DISCONTINUITY_PREVIOUS (16) the transform before the jump (effect space, as OwnerMatrix / __LFX_CAMERA)
//   __LFX_DISCONTINUITY_NEXT (16)     the transform after the jump
// KIND, PREVIOUS and NEXT keep the last report between discontinuities. Core decides and writes them (#139,
// liberafx/engine/Host/LbFrameInputs.h); this file samples Godot.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotHostInputs.h"
#include "LiberaFxGodotRenderViews.h"

namespace liberafx::godot_adapter {

godot::Transform3D LiberaFxEffect::ownerHostTransform() const
{
    return (is_inside_tree() ? get_global_transform() : godot::Transform3D{}) * previewTransform_;
}

Camera3D* LiberaFxEffect::gameCamera() const
{
    auto* camera = static_cast<Camera3D*>(nullptr);
    if (!cameraPath_.is_empty()) camera = godot::Object::cast_to<Camera3D>(get_node_or_null(cameraPath_));
    if (!camera) {
        if (auto* viewport = get_viewport()) camera = viewport->get_camera_3d();
        camera = render_views::cameraFor(playView_, this, camera); // #580
    }
    return camera;
}

godot::Camera3D* render_views::effectCamera(const Node* node)
{
    for (auto* at = const_cast<Node*>(node); at; at = at->get_parent())
        if (const auto* effect = godot::Object::cast_to<LiberaFxEffect>(at)) return effect->gameCamera();
    auto* viewport = node ? node->get_viewport() : nullptr;
    return viewport ? viewport->get_camera_3d() : nullptr;
}

std::uint64_t LiberaFxEffect::ownerParentIdentity() const
{
    return attachedTo_;
}

// All that it hangs on: a parent that gets another parent leaves the tree and enters it again with this node (#647).
void LiberaFxEffect::findAttachment()
{
    attachedTo_ = 0;
    for (const auto* node = get_parent(); node; node = node->get_parent())
        attachedTo_ = (attachedTo_ ^ static_cast<std::uint64_t>(node->get_instance_id())) * 1099511628211u;
}

void LiberaFxEffect::resetDiscontinuity()
{
    frameInputs_.reset();
}

void LiberaFxEffect::report_owner_discontinuity(const godot::Transform3D& previous, const godot::Transform3D& next,
    int64_t kind)
{
    if (!Thread::is_main_thread()) return;
    // Negative kinds are reserved for auto-detection.
    frameInputs_.reportDiscontinuity(hostTransform(previous), hostTransform(next),
        static_cast<std::int32_t>(std::clamp<int64_t>(kind, 0, INT32_MAX)));
}

void LiberaFxEffect::report_owner_jump(int64_t kind)
{
    if (!Thread::is_main_thread()) return;
    // previous = the owner last published, next = the owner at the next publish.
    frameInputs_.reportDiscontinuity(static_cast<std::int32_t>(std::clamp<int64_t>(kind, 0, INT32_MAX)));
}

} // namespace liberafx::godot_adapter
