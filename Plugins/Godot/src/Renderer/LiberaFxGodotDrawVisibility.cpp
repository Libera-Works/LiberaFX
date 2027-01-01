#include "LiberaFxGodotDrawVisibility.h"
#include "LiberaFxGodotViewports.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <iterator>

namespace liberafx::godot_adapter::visibility {

namespace {

void readPlanes(const godot::Camera3D& camera, std::vector<godot::Plane>& out)
{
    const auto planes = camera.get_frustum();
    for (auto index = 0; index < planes.size(); ++index) out.push_back(planes[index]);
}

} // namespace

void Tracker::beginFrame(const godot::Node& node, std::uint64_t frame, bool enabled)
{
    tracker_.beginFrame(frame, enabled);
    planes_.clear();
    others_.clear();
    othersRead_ = false;
    auto* viewport = node.is_inside_tree() ? node.get_viewport() : nullptr;
    viewport_ = viewport ? static_cast<std::uint64_t>(viewport->get_instance_id()) : 0;
    if (const auto* camera = viewport ? viewport->get_camera_3d() : nullptr) readPlanes(*camera, planes_);
}

void Tracker::readOthers() const
{
    othersRead_ = true;
    const auto& drawing = viewports::drawing();
    if (drawing.size() < 2 && (drawing.empty() || drawing.front() == viewport_)) return; // one viewport: nothing to add
    const auto* own = godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(viewport_));
    const auto world = own ? own->find_world_3d() : godot::Ref<godot::World3D>{};
    for (const auto id : drawing)
    {
        const auto* viewport = id == viewport_ ? nullptr : godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(id));
        const auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
        if (!camera || !camera->is_inside_tree() || viewport->find_world_3d() != world) continue;
        readPlanes(*camera, others_.emplace_back());
    }
}

auto Tracker::inside(const Planes& planes, const godot::AABB& box) -> bool
{
    // Frustum planes face outward: a box entirely over one plane is outside.
    for (const auto& plane : planes)
    {
        auto under = false;
        for (auto corner = 0; corner < 8 && !under; ++corner)
            under = !plane.is_point_over(box.get_endpoint(corner));
        if (!under) return false;
    }
    return true;
}

auto Tracker::sees(const godot::AABB& local, const godot::Transform3D& toWorld) const -> bool
{
    if (planes_.empty() || !local.has_volume() && local.size == godot::Vector3()) return true;
    const auto box = toWorld.xform(local);
    if (inside(planes_, box)) return true;
    if (!othersRead_) readOthers();
    return std::any_of(others_.begin(), others_.end(), [&](const auto& planes) { return inside(planes, box); });
}

auto Tracker::seenBy(const godot::Camera3D& camera, const godot::AABB& box) -> bool
{
    auto planes = Planes{};
    readPlanes(camera, planes);
    return inside(planes, box);
}

auto Tracker::labelOf(std::uint64_t key) -> Label&
{
    if (const auto found = labels_.find(key); found != labels_.end()) return found->second;
    if (labels_.size() >= sweepLabelsAt_)
    {
        for (auto label = labels_.begin(); label != labels_.end();)
        {
            const auto counters = tracker_.counters(label->first);
            label = counters.built + counters.skipped == 0 ? labels_.erase(label) : std::next(label);
        }
        sweepLabelsAt_ = std::max<std::size_t>(32, labels_.size() * 2);
    }
    return labels_[key];
}

auto Tracker::build(std::uint64_t key, bool seen, const char* kind, const std::uint8_t* nodeId, bool lodOff) -> bool
{
    auto& label = labelOf(key);
    if (label.kind.empty())
    {
        static constexpr char digits[] = "0123456789abcdef";
        label.kind = kind;
        for (auto byte = 0; byte < 16 && nodeId; ++byte)
        {
            label.nodeId += digits[nodeId[byte] >> 4];
            label.nodeId += digits[nodeId[byte] & 15];
        }
    }
    if (lodOff)
    {
        tracker_.markOff(key);
        return false;
    }
    return tracker_.update(key, seen);
}

auto Tracker::list() const -> godot::Array
{
    auto out = godot::Array{};
    for (const auto& [key, label] : labels_)
    {
        const auto counters = tracker_.counters(key);
        if (counters.built + counters.skipped == 0) continue; // gone
        auto entry = godot::Dictionary{};
        entry["kind"] = godot::String(label.kind.c_str());
        entry["node_id"] = godot::String(label.nodeId.c_str());
        entry["state"] = counters.state == liberafx::visibility::DrawState::Off ? "off (quality/LOD)"
            : counters.state == liberafx::visibility::DrawState::Skipped ? "skipped (not visible)"
            : counters.state == liberafx::visibility::DrawState::Unseen ? "unseen" : "drawn";
        entry["built"] = static_cast<std::int64_t>(counters.built);
        entry["skipped"] = static_cast<std::int64_t>(counters.skipped);
        out.push_back(entry);
    }
    return out;
}

auto Tracker::key(const std::uint8_t* nodeId, const std::uint8_t* containerId, std::uint64_t instanceId,
    std::uint32_t kind) -> std::uint64_t
{
    auto hash = liberafx::visibility::drawKey("");
    const auto mix = [&hash](std::uint8_t byte) { hash = (hash ^ byte) * 1099511628211ull; };
    for (auto byte = 0; byte < 16; ++byte) mix(nodeId ? nodeId[byte] : 0);
    for (auto byte = 0; byte < 16; ++byte) mix(containerId ? containerId[byte] : 0);
    for (auto byte = 0; byte < 8; ++byte) mix(static_cast<std::uint8_t>(instanceId >> (byte * 8)));
    for (auto byte = 0; byte < 4; ++byte) mix(static_cast<std::uint8_t>(kind >> (byte * 8)));
    return hash;
}

}
