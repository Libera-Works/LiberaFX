// Bounds per renderer (docs/design/bounds.md, #133): the package box as an instance's custom AABB.
#include "LiberaFxGodotBounds.h"
#include "LiberaFxGodotRenderViews.h"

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

auto toHost(const CoordinateBasis& coordinates, SpatialValueKind kind, const std::array<double, 3>& value,
    godot::Vector3& out) -> bool
{
    auto converted = std::array<double, 3>{};
    if (convertCoordinates(coordinates, kind, true, value.data(), value.size(), converted.data()) != Result::Ok) return false;
    out = godot::Vector3(static_cast<godot::real_t>(converted[0]), static_cast<godot::real_t>(converted[1]),
        static_cast<godot::real_t>(converted[2]));
    return true;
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
    const auto determinant = instance.basis.determinant();
    if (!std::isfinite(determinant) || determinant == 0) return false;
    auto result = measured;
    if (box.fixed)
    {
        // The eight corners in the owner's host space (Camera: world axes at the camera), then in the instance's space.
        auto center = godot::Vector3{}, extent = godot::Vector3{};
        if (!toHost(owner.coordinates, SpatialValueKind::Position, box.center, center) ||
            !toHost(owner.coordinates, SpatialValueKind::Vector, box.extent, extent))
            return false;
        extent = extent.abs();
        const auto camera = box.view == "Game" ? owner.camera : render_views::viewPosition(box.view, nullptr, owner.camera);
        const auto frame = box.camera ? godot::Transform3D(godot::Basis(), camera) : owner.transform;
        const auto toInstance = instance.affine_inverse() * frame;
        for (auto corner = 0; corner < 8; ++corner)
        {
            const auto local = center + godot::Vector3((corner & 1) ? extent.x : -extent.x,
                (corner & 2) ? extent.y : -extent.y, (corner & 4) ? extent.z : -extent.z);
            const auto point = toInstance.xform(local);
            if (corner == 0) result = godot::AABB(point, godot::Vector3{});
            else result.expand_to(point);
        }
    }
    // Padding: metres (host units) on every side, measured along each of the instance's axes.
    const auto padding = box.padding * owner.coordinates.unitsPerMetre;
    if (padding > 0)
    {
        auto grow = godot::Vector3{};
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto length = static_cast<double>(instance.basis.get_column(axis).length());
            if (!(length > 0)) return false;
            grow[axis] = static_cast<godot::real_t>(padding / length);
        }
        result = godot::AABB(result.position - grow, result.size + grow * 2);
    }
    for (auto axis = 0; axis < 3; ++axis)
        if (!std::isfinite(result.position[axis]) || !std::isfinite(result.size[axis]) ||
            std::abs(result.position[axis]) > std::numeric_limits<godot::real_t>::max() / 4 ||
            result.size[axis] > std::numeric_limits<godot::real_t>::max() / 4)
            return false;
    out = result;
    return true;
}

} // namespace liberafx::godot_adapter::bounds
