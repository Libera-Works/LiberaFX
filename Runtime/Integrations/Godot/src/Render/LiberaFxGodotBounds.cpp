// Bounds per renderer (docs/design/bounds.md, #133): the package box as an instance's custom AABB.
#include "LiberaFxGodotBounds.h"
#include "LiberaFxGodotRenderViews.h"
#include "liberafx/host/LbDrawPlacement.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::godot_adapter::bounds {

namespace {

auto finite(const godot::Variant& value, double& out) -> bool
{
    if (value.get_type() != godot::Variant::INT && value.get_type() != godot::Variant::FLOAT) return false;
    out = static_cast<double>(value);
    return std::isfinite(out);
}

auto vector3(const godot::Variant& value, std::array<double, 3>& out) -> bool
{
    if (value.get_type() != godot::Variant::ARRAY) return false;
    const auto items = godot::Array(value);
    if (items.size() != 3) return false;
    for (auto axis = 0; axis < 3; ++axis)
        if (!finite(items[axis], out[static_cast<std::size_t>(axis)])) return false;
    return true;
}

auto hostMatrix(const godot::Transform3D& transform) -> host::HostTransform
{
    auto lanes = host::HostTransform{};
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column) lanes[row * 4 + column] = transform.basis.rows[row][column];
        lanes[row * 4 + 3] = transform.origin[row];
    }
    lanes[15] = 1;
    return lanes;
}

} // namespace

auto read(const godot::Dictionary& renderer) -> Box
{
    auto box = Box{};
    const auto value = renderer.get("bounds", godot::Variant{});
    if (value.get_type() != godot::Variant::DICTIONARY) return box;
    const auto bounds = godot::Dictionary(value);
    const auto mode = bounds.get("mode", godot::Variant{});
    if (mode.get_type() != godot::Variant::STRING) return box;
    const auto text = godot::String(mode);
    if (text != "auto" && text != "fixed" && text != "camera") return box;
    box.camera = text == "camera";
    box.fixed = text == "fixed" || box.camera;
    if (!finite(bounds.get("padding", 0), box.padding) || box.padding < 0) return {};
    if (box.fixed)
    {
        if (!vector3(bounds.get("center", godot::Variant{}), box.center) ||
            !vector3(bounds.get("extent", godot::Variant{}), box.extent))
            return {};
        if (std::any_of(box.extent.begin(), box.extent.end(), [](double half) { return !(half > 0); })) return {};
    }
    box.present = true;
    return box;
}

auto ownerOf(const godot::Node* start, const CoordinateBasis& coordinates) -> Owner
{
    auto owner = Owner{};
    owner.coordinates = coordinates;
    for (auto* node = start; node; node = node->get_parent())
    {
        if (godot::Object::cast_to<godot::Viewport>(node)) break;
        if (const auto* spatial = godot::Object::cast_to<godot::Node3D>(node))
        {
            if (spatial->is_inside_tree()) owner.transform = spatial->get_global_transform();
            break;
        }
    }
    owner.camera = owner.transform.origin;
    auto* viewport = start && start->is_inside_tree() ? start->get_viewport() : nullptr;
    if (const auto* camera = viewport ? viewport->get_camera_3d() : nullptr; camera && camera->is_inside_tree())
        owner.camera = camera->get_global_transform().origin;
    return owner;
}

auto resolve(const Box& box, const Owner& owner, const godot::Transform3D& instance, const godot::AABB& measured,
    godot::AABB& out) -> bool
{
    if (!box.present)
    {
        out = measured;
        return true;
    }
    // Core's rule (host::resolveBounds, #139).
    auto bounds = draw::Bounds{};
    bounds.mode = box.camera ? draw::BoundsMode::Camera : box.fixed ? draw::BoundsMode::Fixed : draw::BoundsMode::Auto;
    bounds.padding = box.padding;
    bounds.center = box.center;
    bounds.extent = box.extent;
    const auto camera = box.view == "Game" ? owner.camera : render_views::viewPosition(box.view, nullptr, owner.camera);
    const auto end = measured.position + measured.size;
    auto result = host::Box{};
    if (!host::resolveBounds(bounds, owner.coordinates, hostMatrix(owner.transform), {camera.x, camera.y, camera.z},
            hostMatrix(instance), host::Box{{measured.position.x, measured.position.y, measured.position.z}, {end.x, end.y, end.z}},
            result))
        return false;
    const auto minimum = godot::Vector3(static_cast<godot::real_t>(result.min[0]), static_cast<godot::real_t>(result.min[1]),
        static_cast<godot::real_t>(result.min[2]));
    out = godot::AABB(minimum, godot::Vector3(static_cast<godot::real_t>(result.max[0]),
        static_cast<godot::real_t>(result.max[1]), static_cast<godot::real_t>(result.max[2])) - minimum);
    return true;
}

} // namespace liberafx::godot_adapter::bounds
