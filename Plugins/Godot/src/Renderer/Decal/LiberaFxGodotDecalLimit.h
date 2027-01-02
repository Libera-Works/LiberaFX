// #546 Godot's Mobile and Compatibility renderers draw at most 8 decals on one mesh and say nothing about the others (docs/site/decal-renderer.md).
// Once a second the decals of all effects, and the Decal nodes of the scene, are counted for each mesh that their boxes touch.
#pragma once

#include <godot_cpp/variant/transform3d.hpp>

#include <cstdint>
#include <cstddef>

namespace godot {
class Node3D;
}

namespace liberafx {
class SpawnableHost;
}

namespace liberafx::godot_adapter::decal_limit {

// Main thread. Whether the decals of one renderer are to be counted now: in one frame of 60, once. counted: the renderer's own, first 0.
auto isTurn(std::uint64_t& counted) -> bool;
// The boxes of one renderer, from the unit box to the world of node. host says it when they bring a mesh past the limit.
void count(SpawnableHost& host, const godot::Node3D& node, const godot::Transform3D* boxes, std::size_t boxCount);

} // namespace liberafx::godot_adapter::decal_limit
