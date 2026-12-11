// LiberaEffectPlayer Owner Discontinuity (#128): game reports and auto-detected jumps of the owner (re-parenting,
// teleports) or the Game camera (cuts), published once through the reserved Game I/O inputs before an advance:
//   __LFX_DISCONTINUITY (1)           1 on the frame a discontinuity is published, else 0
//   __LFX_DISCONTINUITY_KIND (1)      the kind: >= 0 game-defined, -1 reattach, -2 teleport, -3 camera cut
//   __LFX_DISCONTINUITY_PREVIOUS (16) the transform before the jump (effect space, as OwnerMatrix / __LFX_CAMERA)
//   __LFX_DISCONTINUITY_NEXT (16)     the transform after the jump
// KIND, PREVIOUS and NEXT keep the last report between discontinuities.
#include "LiberaFxGodotPlayer.h"

namespace liberafx::godot_adapter {

namespace {

constexpr const char* kFlag = "__LFX_DISCONTINUITY";
constexpr const char* kKind = "__LFX_DISCONTINUITY_KIND";
constexpr const char* kPrevious = "__LFX_DISCONTINUITY_PREVIOUS";
constexpr const char* kNext = "__LFX_DISCONTINUITY_NEXT";

// The reserved inputs the package declares (null when absent). False when one is declared with the wrong shape.
struct Ports final {
    const char* flag = nullptr;
    const char* kind = nullptr;
    const char* previous = nullptr;
    const char* next = nullptr;
    bool any() const { return flag || kind || previous || next; }
};

auto findPorts(const SpawnablePackage& package, Ports& out) -> bool
{
    for (const auto& port : package.gameIoPorts) {
        const char* const names[4] = {kFlag, kKind, kPrevious, kNext};
        const char** slots[4] = {&out.flag, &out.kind, &out.previous, &out.next};
        for (auto index = 0; index < 4; ++index) {
            if (port.name != names[index]) continue;
            const auto width = index < 2 ? 1u : 16u;
            if (port.kind != static_cast<std::uint8_t>(NamedIoKind::InputProperty) || port.width != width) return false;
            *slots[index] = names[index];
        }
    }
    return true;
}

} // namespace

godot::Transform3D LiberaEffectPlayer::ownerHostTransform() const
{
    auto owner = godot::Transform3D{};
    auto* ancestor = get_parent();
    while (ancestor && !Object::cast_to<godot::Node3D>(ancestor) && !Object::cast_to<godot::Viewport>(ancestor))
        ancestor = ancestor->get_parent();
    if (const auto* spatial = Object::cast_to<godot::Node3D>(ancestor); spatial && spatial->is_inside_tree())
        owner = spatial->get_global_transform();
    owner.origin += owner.basis.xform(previewOffset_);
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

void LiberaEffectPlayer::queueDiscontinuity(const godot::Transform3D& previous, const godot::Transform3D& next,
    int64_t kind) const
{
    // Several reports before one publish: the first previous, the latest next and kind.
    if (!discontinuity_.pending) {
        discontinuity_.pending = true;
        discontinuity_.previous = previous;
    }
    discontinuity_.next = next;
    discontinuity_.kind = kind;
}

void LiberaEffectPlayer::resetDiscontinuity()
{
    discontinuity_ = {};
    discontinuityWatch_ = {};
    repeatDiscontinuity_ = false;
    lastDiscontinuityFlag_ = 0;
}

void LiberaEffectPlayer::report_owner_discontinuity(const godot::Transform3D& previous, const godot::Transform3D& next,
    int64_t kind)
{
    if (!Thread::is_main_thread()) return;
    queueDiscontinuity(previous, next, kind < 0 ? 0 : kind); // negative kinds are reserved for auto-detection
}

void LiberaEffectPlayer::report_owner_jump(int64_t kind)
{
    if (!Thread::is_main_thread()) return;
    const auto current = ownerHostTransform();
    queueDiscontinuity(discontinuityWatch_.primed ? discontinuityWatch_.owner : current, current, kind < 0 ? 0 : kind);
}

Result LiberaEffectPlayer::publishOwnerDiscontinuity(SpawnableHost& host, Camera3D* camera) const
{
    auto ports = Ports{};
    if (!findPorts(host.package(), ports)) return Result::InvalidBinary;
    if (repeatDiscontinuity_) {
        // The same frame published again (shared queue refused): the flag stays what this frame already wrote.
        return ports.flag ? host.setGameProperty(ports.flag, &lastDiscontinuityFlag_, 1) : Result::Ok;
    }

    // Auto-detection against last frame's owner and camera; the first frame only primes the watch.
    const auto owner = ownerHostTransform();
    const auto* parent = get_parent();
    const auto parentId = parent ? godot::ObjectID(parent->get_instance_id()) : godot::ObjectID();
    const auto hasCamera = camera && camera->is_inside_tree();
    const auto cameraTransform = hasCamera ? camera->get_global_transform().orthonormalized() : godot::Transform3D{};
    const auto metres = host.coordinateBasis().unitsPerMetre > 0 ? host.coordinateBasis().unitsPerMetre : 1.0;
    auto& watch = discontinuityWatch_;
    if (watch.primed) {
        if (detectReattach_ && parentId != watch.parent) {
            queueDiscontinuity(watch.owner, owner, -1);
        } else if (teleportDistance_ > 0 && (owner.origin - watch.owner.origin).length() / metres > teleportDistance_) {
            queueDiscontinuity(watch.owner, owner, -2);
        }
        // The Game view's camera cut (publishLiberaCameraViews): the camera moved farther than camera_cut_distance.
        if (detectCameraCut_ && hasCamera && watch.hasCamera &&
            (cameraTransform.origin - watch.camera.origin).length() / metres > cameraCutDistance_) {
            queueDiscontinuity(watch.camera, cameraTransform, -3);
        }
    }
    watch.primed = true;
    watch.parent = parentId;
    watch.owner = owner;
    watch.hasCamera = hasCamera;
    watch.camera = cameraTransform;

    if (!ports.any()) {
        discontinuity_.pending = false; // nothing in the package reads it
        return Result::Ok;
    }
    const auto pending = discontinuity_.pending;
    auto result = Result::Ok;
    if (pending) {
        auto lanes = std::array<double, 16>{};
        const auto kind = static_cast<double>(discontinuity_.kind);
        if (ports.kind) result = host.setGameProperty(ports.kind, &kind, 1);
        if (result == Result::Ok && ports.previous) {
            result = effectTransformLanes(host.coordinateBasis(), discontinuity_.previous, lanes);
            if (result == Result::Ok) result = host.setGameProperty(ports.previous, lanes.data(), lanes.size());
        }
        if (result == Result::Ok && ports.next) {
            result = effectTransformLanes(host.coordinateBasis(), discontinuity_.next, lanes);
            if (result == Result::Ok) result = host.setGameProperty(ports.next, lanes.data(), lanes.size());
        }
        if (result != Result::Ok) return result;
    }
    const auto flag = pending ? 1.0 : 0.0;
    if (ports.flag) result = host.setGameProperty(ports.flag, &flag, 1);
    if (result != Result::Ok) return result;
    lastDiscontinuityFlag_ = flag;
    discontinuity_.pending = false;
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
