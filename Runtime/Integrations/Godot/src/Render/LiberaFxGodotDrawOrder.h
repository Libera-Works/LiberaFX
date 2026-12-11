#pragma once

#include "liberafx/host/LbDrawPlacement.h"
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <vector>

namespace godot {
class GeometryInstance3D;
class Node;
} // namespace godot

namespace liberafx::godot_adapter::draw_order {

// Draw order (docs/design/sort-order.md §2, #130). Godot sorts translucent draws by material render_priority, then
// by camera distance to the sort point minus the instance's sorting offset. Every Framebuffer draw of a scope:
//   - its instance transform origin is the anchor (the scope owner's position), geometry placed relative to it,
//   - sorts by that origin (use_aabb_center = false) with sorting offset order x epsilon,
//   - its Sort Group's Global Order is its materials' render_priority.
// Culling keeps each draw's true AABB.
inline constexpr double kLbEpsilon = host::kLbSortStackMetres; // metres, one stack position (Core, #139)

struct Key final {
    // Dense rank inside the scope x Framebuffer x Sort Group (the package's target.order).
    std::int32_t order = 0;
    // Index into the scope's sortGroups (target.group) and that group's Global Order, clamped to -128..127.
    std::int32_t group = 0;
    std::int32_t priority = 0;
    // #128: the scope's Render View, and for a Framebuffer draw of a non-Game view its layer bit (render_views).
    bool framebuffer = true;
    godot::String view = "Game";
    std::uint32_t viewLayer = 0;
};

// The scope's Sort Groups' Global Orders ("sortGroups" of a render configuration); empty when absent or malformed.
auto readGroups(const godot::Dictionary& renderConfig) -> std::vector<std::int32_t>;
auto readGroups(const std::vector<std::uint8_t>& renderConfig) -> std::vector<std::int32_t>;
// #127/#128: the Render View a scope draws into ("renderView", absent = Game; an invalid name reads Game, logged once).
auto readRenderView(const godot::Dictionary& renderConfig) -> godot::String;
auto readRenderView(const std::vector<std::uint8_t>& renderConfig) -> godot::String;
// Puts key in the scope's Render View: a Framebuffer draw of a non-Game view draws on that view's layer only.
void inView(Key& key, const godot::String& view);
// A renderer entry's target.order / target.group; absent or malformed values read as 0 (older packages).
auto read(const godot::Dictionary& renderer, const std::vector<std::int32_t>& groups) -> Key;
// Sets key.priority from its group (an unknown group draws with Global Order 0).
void resolve(Key& key, const std::vector<std::int32_t>& groups);

// The sort point: the nearest Node3D at or above start (its global origin), the world origin without one.
auto anchorOf(const godot::Node* start) -> godot::Vector3;

// A draw transform re-expressed for sorting: the instance transform (same basis, origin at the anchor) and the
// shift to add to every position given in the draw's local space, so instance * (p + shift) == draw * p.
struct Placement final {
    godot::Transform3D instance;
    godot::Vector3 shift;
};
auto place(const godot::Transform3D& draw, const godot::Vector3& anchor) -> Placement;

// The sort offset and origin sorting of a RenderingServer instance or of a node, and the Render View layer (#128).
void applyInstance(const godot::RID& instance, const Key& key);
void applyNode(godot::GeometryInstance3D& node, const Key& key);

// Global Order on a material this renderer owns (changed in place). Nothing changes for Global Order 0, so
// materials keep their authored priority by default.
void prioritize(const godot::Ref<godot::Material>& material, const Key& key);
// The material to draw with: material itself, or for a non-zero Global Order a copy carrying it (for shared materials).
auto prioritized(const godot::Ref<godot::Material>& material, const Key& key) -> godot::Ref<godot::Material>;
// Global Order on every surface material of mesh. Materials in owned change in place; any other is replaced by a
// copy, in a copy of the mesh unless meshOwned. Returns the mesh to draw.
auto prioritizedMesh(const godot::Ref<godot::Mesh>& mesh, const Key& key, bool meshOwned,
    const std::vector<godot::Ref<godot::Material>>& owned = {}) -> godot::Ref<godot::Mesh>;

} // namespace liberafx::godot_adapter::draw_order
