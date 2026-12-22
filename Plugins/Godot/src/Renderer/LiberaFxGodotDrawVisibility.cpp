#include "LiberaFxGodotDrawVisibility.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace liberafx::godot_adapter::visibility {

void Tracker::beginFrame(const godot::Node& node, bool enabled)
{
    tracker_.setEnabled(enabled);
    planes_.clear();
    auto* viewport = node.is_inside_tree() ? node.get_viewport() : nullptr;
    auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
    if (!camera) return;
    const auto planes = camera->get_frustum();
    for (auto index = 0; index < planes.size(); ++index) planes_.push_back(planes[index]);
}

auto Tracker::sees(const godot::AABB& local, const godot::Transform3D& toWorld) const -> bool
{
    if (planes_.empty() || !local.has_volume() && local.size == godot::Vector3()) return true;
    const auto box = toWorld.xform(local);
    // Frustum planes face outward: a box entirely over one plane is outside.
    for (const auto& plane : planes_)
    {
        auto inside = false;
        for (auto corner = 0; corner < 8 && !inside; ++corner)
            inside = !plane.is_point_over(box.get_endpoint(corner));
        if (!inside) return false;
    }
    return true;
}

auto Tracker::build(std::uint64_t key, bool seen, const char* kind, const std::uint8_t* nodeId, bool lodOff) -> bool
{
    auto& label = labels_[key];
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
