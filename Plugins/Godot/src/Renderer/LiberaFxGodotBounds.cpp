// Bounds per renderer (docs/design/bounds.md, #133): the package box as an instance's custom AABB.
#include "LiberaFxGodotBounds.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotViewports.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::godot_adapter::bounds {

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

auto cameraOf(const Box& box, const Owner& owner) -> godot::Vector3
{
    return box.view == "Game" || owner.inPlace ? owner.camera : render_views::viewPosition(box.view, nullptr, owner.camera);
}

auto fromCore(const draw::Bounds& in, const godot::String& view) -> Box
{
    auto out = Box{};
    out.view = view;
    out.camera = in.mode == draw::BoundsMode::Camera;
    out.fixed = in.mode != draw::BoundsMode::Auto;
    out.padding = in.padding;
    out.center = in.center;
    out.extent = in.extent;
    out.present = !out.fixed || std::all_of(out.extent.begin(), out.extent.end(), [](double half) { return half > 0; });
    return out;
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
    owner.inPlace = render_views::isPlace(viewport);
    const auto& drawing = viewports::drawing();
    if (viewport && !owner.inPlace && drawing.size() > 1)
    {
        const auto world = viewport->find_world_3d();
        for (const auto id : drawing)
        {
            const auto* other = godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(id));
            const auto* camera = other && other != viewport ? other->get_camera_3d() : nullptr;
            if (camera && camera->is_inside_tree() && other->find_world_3d() == world)
                owner.cameras.push_back(camera->get_global_transform().origin);
        }
    }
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
    const auto end = measured.position + measured.size;
    // One instance serves every viewport of the world, so a Camera box holds the one at each camera (#571).
    const auto camera = cameraOf(box, owner);
    auto cameras = std::vector<std::array<double, 3>>{{camera.x, camera.y, camera.z}};
    if (box.camera && box.view == "Game")
        for (const auto& other : owner.cameras) cameras.push_back({other.x, other.y, other.z});
    auto result = host::Box{};
    if (!host::resolveBounds(bounds, host::axesOf(owner.coordinates), hostMatrix(owner.transform), {cameras.data(), cameras.size()}, hostMatrix(instance),
            host::Box{{measured.position.x, measured.position.y, measured.position.z}, {end.x, end.y, end.z}}, result))
        return false;
    const auto minimum = godot::Vector3(static_cast<godot::real_t>(result.min[0]), static_cast<godot::real_t>(result.min[1]),
        static_cast<godot::real_t>(result.min[2]));
    out = godot::AABB(minimum, godot::Vector3(static_cast<godot::real_t>(result.max[0]),
        static_cast<godot::real_t>(result.max[1]), static_cast<godot::real_t>(result.max[2])) - minimum);
    return true;
}

} // namespace liberafx::godot_adapter::bounds
