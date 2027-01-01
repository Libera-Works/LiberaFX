// The Environment that the camera of a viewport has, and its fog as additive light needs it (#647, godot-material-before.gdshader). Main thread.
#pragma once
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/vector4.hpp>

namespace liberafx::godot_adapter::scene_environment {
inline auto of(godot::Viewport& viewport, const godot::Ref<godot::World3D>& world) -> godot::Ref<godot::Environment>
{
    auto* camera = viewport.get_camera_3d();
    auto environment = camera ? camera->get_environment() : godot::Ref<godot::Environment>{};
    if (environment.is_null() && world.is_valid()) environment = world->get_environment();
    if (environment.is_null() && world.is_valid()) environment = world->get_fallback_environment();
    return environment;
}

struct Fog final
{
    godot::Vector4 distance; // density, begin, end (0: it grows with every metre), curve
    godot::Vector2 height;   // where it begins, density
};
inline auto fog(godot::Node3D& owner) -> Fog
{
    auto* viewport = owner.is_inside_tree() ? owner.get_viewport() : nullptr;
    const auto environment = viewport ? of(*viewport, owner.get_world_3d()) : godot::Ref<godot::Environment>{};
    if (environment.is_null() || !environment->is_fog_enabled()) return {};
    const auto reaches = environment->get_fog_mode() == godot::Environment::FOG_MODE_DEPTH;
    auto* camera = viewport->get_camera_3d();
    const auto end = environment->get_fog_depth_end() > 0 ? environment->get_fog_depth_end() : camera ? camera->get_far() : 4000.0f;
    return {godot::Vector4(environment->get_fog_density(), environment->get_fog_depth_begin(), reaches ? end : 0, environment->get_fog_depth_curve()),
        godot::Vector2(environment->get_fog_height(), environment->get_fog_height_density())};
}
} // namespace liberafx::godot_adapter::scene_environment
