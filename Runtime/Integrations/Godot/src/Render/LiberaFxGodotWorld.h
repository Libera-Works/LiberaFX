#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>

namespace liberafx::godot_adapter {

// The node's World3D, or null outside a tree. Unlike Node3D::get_world_3d this does not log an
// error while the node is between worlds (a viewport's world change notifies the effect then).
inline auto worldOf(const godot::Node& node) -> godot::Ref<godot::World3D>
{
    if (!node.is_inside_tree()) return {};
    auto* viewport = node.get_viewport();
    return viewport ? viewport->find_world_3d() : godot::Ref<godot::World3D>{};
}

} // namespace liberafx::godot_adapter
