#pragma once

#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"
#include "LiberaFxGodotLodViews.h"
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <string>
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
// One stack position is Core's 1 mm in the player's units per metre (host::sortOffset, #139, #162).
inline auto stackOffset(std::int32_t order, double unitsPerMetre) -> double
{
    return host::sortOffset(static_cast<std::uint32_t>(order < 0 ? 0 : order), CoordinateBasis{{1, 2, 3}, unitsPerMetre});
}

struct Key final {
    // Dense rank inside the scope x Framebuffer x Sort Group (the package's target.order).
    std::int32_t order = 0;
    // Index into the scope's sortGroups (target.group) and that group's Global Order, clamped to -128..127.
    std::int32_t group = 0;
    std::int32_t priority = 0;
    bool decal = false; // #647: Godot sorts decals by their own distance, and knows no priority for them
    // #128: the scope's Render View, and for a Framebuffer draw of a non-Game view its layer bit (render_views).
    bool framebuffer = true;
    godot::String view = "Game";
    std::uint32_t viewLayer = 0;
    // #146/#185: the scope's quality / LOD table and this draw's entry (lod_views; set by the reader after fromCore).
    lod_views::Levels levels;
    // #146/#185: a Render Texture draw's slot; a limited one sits on the slot's layer while any camera's band draws it.
    std::string targetSlot;
};

// #127/#128: the Render View a scope draws into (Core's renderView); a name Godot cannot use reads Game, logged once.
auto renderView(const std::string& name) -> godot::String;
// While it exists, a scope of the view Game reads as `game` (Core's ofPlay): the view of the View Place that holds the effect
// (#125), else the one that the game chose for the play (#580). And the layers of all views read are collected. Main thread, not nested.
struct ScopedViews final {
    explicit ScopedViews(const godot::String& game);
    ~ScopedViews();
    ScopedViews(const ScopedViews&) = delete;
    ScopedViews& operator=(const ScopedViews&) = delete;
    const std::string game;
    std::uint32_t layers = 0;
};
// Puts key in the scope's Render View: a Framebuffer draw of a non-Game view draws on that view's layer only.
void inView(Key& key, const godot::String& view);
// A renderer's place as Core describes it (target order, Sort Group and its Global Order), in the scope's view.
auto fromCore(const draw::Target& target, const godot::String& view) -> Key;

// The sort point: the nearest Node3D at or above start (its global origin), the world origin without one.
auto anchorOf(const godot::Node* start) -> godot::Vector3;

// #146/#185: whether a draw is drawn by any camera this frame (always true when it is not limited at tier). Render
// Texture draws (slots are not per camera) and decals follow this in every engine.
auto drawnAnywhere(const Key& key, std::uint64_t instanceKey, double unitsPerMetre, const godot::Vector3& anchor, int tier) -> bool;

// What an instance can be placed by: the draw transform, or only its position when it is singular (scale 0, a flattened
// axis). The Render Graph reads the whole Draw Matrix either way, so its outputs, taken back through this one, are right.
auto placeableDraw(const godot::Transform3D& draw) -> godot::Transform3D;

// A draw transform re-expressed for sorting: the instance transform (same basis, origin at the anchor) and the
// shift to add to every position given in the draw's local space, so instance * (p + shift) == draw * p.
struct Placement final {
    godot::Transform3D instance;
    godot::Vector3 shift;
};
auto place(const godot::Transform3D& draw, const godot::Vector3& anchor) -> Placement;
// #144 stage 5: the same for a draw transform already relative to the anchor (effectToHost with the anchor, in double),
// so nothing far from the world origin is subtracted in real_t.
auto placeRelative(const godot::Transform3D& relative, const godot::Vector3& anchor) -> Placement;

// #573: puts an instance at its place. The place follows the sort anchor while what is drawn stays where it is in the world, so
// Godot must not take the way from the place before for a movement: it would be a false velocity for TAA and motion blur.
// A node that was moved already takes jumped alone.
void moveInstance(const godot::RID& instance, const godot::Transform3D& from, const godot::Transform3D& to);
void jumped(const godot::RID& instance);

// The sort offset and origin sorting of a RenderingServer instance or of a node, and the Render View layer (#128).
// #146/#185: with anchor (the instance origin, Godot units) a Framebuffer draw also gets its LOD view layers at tier
// (lod_views::layerMask; -1 = High); call it every frame for limited draws.
// lodKey: the draw the LOD state belongs to (0 = the instance itself; #249 a decal set shares its draw's).
// Returns the LOD layer mask it set, or kLbUnmanagedMask when the draw's mask is not LOD's (#254: 0 = no camera draws it).
inline constexpr std::uint32_t kLbUnmanagedMask = ~0u;
// Only the place in the Draw Stack: for the copy of a draw that one camera sees, whose layer mask names that camera.
// A decal: once, when it is made (its Global Order is in it too).
void applyStackPlace(const godot::RID& instance, const Key& key, double unitsPerMetre);
auto applyInstance(const godot::RID& instance, const Key& key, double unitsPerMetre, const godot::Vector3* anchor = nullptr,
    int tier = -1, std::uint64_t lodKey = 0) -> std::uint32_t;
void applyNode(godot::GeometryInstance3D& node, const Key& key, double unitsPerMetre, const godot::Vector3* anchor = nullptr,
    int tier = -1);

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
