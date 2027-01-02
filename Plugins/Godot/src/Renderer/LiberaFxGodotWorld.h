#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <cstdint>

namespace liberafx::godot_adapter {

// The node's World3D, or null outside a tree. Unlike Node3D::get_world_3d this does not log an
// error while the node is between worlds (a viewport's world change notifies the effect then).
inline auto worldOf(const godot::Node& node) -> godot::Ref<godot::World3D>
{
    if (!node.is_inside_tree()) return {};
    auto* viewport = node.get_viewport();
    return viewport ? viewport->find_world_3d() : godot::Ref<godot::World3D>{};
}

// The number of what shares lights with the node, for draw::LightCard and draw::BoxLightSelection; 0: none.
inline auto lightWorldOf(const godot::Node& node) -> std::uint64_t
{
    const auto world = worldOf(node);
    return world.is_valid() ? static_cast<std::uint64_t>(world->get_scenario().get_id()) : 0;
}

// The number of the effect that plays: its player, under which the renderer's root node lies. 0: none.
inline auto lightPlayOf(const godot::Node& root) -> std::uint64_t
{
    const auto* player = root.get_parent();
    return player ? static_cast<std::uint64_t>(player->get_instance_id()) : 0;
}

} // namespace liberafx::godot_adapter
