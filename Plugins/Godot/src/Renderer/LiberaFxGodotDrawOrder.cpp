// Draw order (docs/design/sort-order.md §2, #130): shared sort point, sorting offsets and Global Order.
#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotSharedMaterials.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotRenderViews.h"
#include "liberafx/engine/Renderer/LbDecalBox.h"
#include "liberafx/engine/Renderer/LbRenderViews.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <mutex>
#include <set>
#include <string>
#include <cmath>

namespace liberafx::godot_adapter::draw_order {

namespace {
ScopedViews* scopedViews = nullptr;
} // namespace

ScopedViews::ScopedViews(const godot::String& view) : game(view.utf8().get_data()) { scopedViews = this; }
ScopedViews::~ScopedViews() { scopedViews = nullptr; }

auto renderView(const std::string& name) -> godot::String
{
    const auto view = std::string(liberafx::render_views::ofPlay(name, scopedViews ? std::string_view(scopedViews->game) : std::string_view{}));
    if (liberafx::render_views::validName(view)) return godot::String::utf8(view.c_str());
    static std::mutex lock;
    static std::set<std::string> reported;
    const auto guard = std::lock_guard(lock);
    if (reported.insert(view).second)
        godot::UtilityFunctions::push_warning("LiberaFX: Render View '", godot::String::utf8(view.c_str()),
            "' is not a valid name; the scope draws into Game.");
    return "Game";
}

void inView(Key& key, const godot::String& view)
{
    key.view = view.is_empty() ? godot::String("Game") : view;
    key.viewLayer = key.framebuffer ? render_views::layerBit(key.view) : 0u;
    if (scopedViews) scopedViews->layers |= key.viewLayer;
}

auto fromCore(const draw::Target& target, const godot::String& view) -> Key
{
    auto key = Key{};
    key.framebuffer = target.kind == draw::TargetKind::Framebuffer;
    key.order = static_cast<std::int32_t>(target.order);
    key.group = static_cast<std::int32_t>(target.group);
    key.priority = target.globalOrder;
    if (!key.framebuffer) key.targetSlot = target.slot;
    inView(key, view);
    return key;
}

auto anchorOf(const godot::Node* start) -> godot::Vector3
{
    for (auto* node = start; node; node = node->get_parent())
    {
        if (godot::Object::cast_to<godot::Viewport>(node)) break;
        if (const auto* spatial = godot::Object::cast_to<godot::Node3D>(node))
            return spatial->is_inside_tree() ? spatial->get_global_transform().origin : godot::Vector3{};
    }
    return {};
}

auto placeableDraw(const godot::Transform3D& draw) -> godot::Transform3D
{
    const auto determinant = draw.basis.determinant();
    return std::isfinite(determinant) && std::abs(determinant) > 1e-12 ? draw : godot::Transform3D(godot::Basis(), draw.origin);
}

auto place(const godot::Transform3D& draw, const godot::Vector3& anchor) -> Placement
{
    const auto determinant = draw.basis.determinant();
    if (!std::isfinite(determinant) || determinant == 0) return {draw, {}};
    return {godot::Transform3D(draw.basis, anchor), draw.basis.inverse().xform(draw.origin - anchor)};
}

void jumped(const godot::RID& instance)
{
    godot::RenderingServer::get_singleton()->instance_teleport(instance);
}

void moveInstance(const godot::RID& instance, const godot::Transform3D& from, const godot::Transform3D& to)
{
    godot::RenderingServer::get_singleton()->instance_set_transform(instance, to);
    if (from != to) jumped(instance);
}

auto placeRelative(const godot::Transform3D& relative, const godot::Vector3& anchor) -> Placement
{
    const auto determinant = relative.basis.determinant();
    if (!std::isfinite(determinant) || determinant == 0)
        return {godot::Transform3D(relative.basis, relative.origin + anchor), {}};
    return {godot::Transform3D(relative.basis, anchor), relative.basis.inverse().xform(relative.origin)};
}

// #128 the Render View layer, #146/#185 the LOD view layers of a limited draw; 0 = leave the mask as it is.
auto drawnAnywhere(const Key& key, std::uint64_t instanceKey, double unitsPerMetre, const godot::Vector3& anchor, int tier) -> bool
{
    return lod_views::drawnAnywhere(key.levels, instanceKey, anchor, unitsPerMetre, tier, key.viewLayer);
}

// Whether applyInstance / applyNode own the layer mask: a Framebuffer draw with a levels table and an anchor, or a
// limited-capable Render Texture draw on a slot layer.
static auto managesMask(const Key& key, const godot::Vector3* anchor) -> bool
{
    if (!anchor || !key.levels.table) return false;
    return key.framebuffer || (key.levels.entry >= 0 && render_targets::layerMask(key.targetSlot) != 0);
}

static auto layerMaskOf(const Key& key, std::uint64_t instanceKey, double unitsPerMetre, const godot::Vector3* anchor, int tier)
    -> std::uint32_t
{
    if (!key.framebuffer) // the slot's layer while any camera's band draws it (#132 layered slot draws)
        return managesMask(key, anchor) && lod_views::drawnAnywhere(key.levels, instanceKey, *anchor, unitsPerMetre, tier, key.viewLayer)
            ? render_targets::layerMask(key.targetSlot) : 0u;
    if (!anchor || !key.levels.table) return key.viewLayer;
    return lod_views::layerMask(key.levels, instanceKey, *anchor, unitsPerMetre, tier, key.viewLayer != 0 ? key.viewLayer : 1u,
        key.viewLayer);
}

void applyStackPlace(const godot::RID& instance, const Key& key, double unitsPerMetre)
{
    if (auto* server = godot::RenderingServer::get_singleton(); server && instance.is_valid())
        server->instance_set_pivot_data(instance, key.decal
            ? decal::sortDistance(decal::sortOrder(key.priority, static_cast<std::uint32_t>(key.order)), unitsPerMetre)
            : stackOffset(key.order, unitsPerMetre), false);
}

auto applyInstance(const godot::RID& instance, const Key& key, double unitsPerMetre, const godot::Vector3* anchor, int tier,
    std::uint64_t lodKey) -> std::uint32_t
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !instance.is_valid()) return kLbUnmanagedMask;
    applyStackPlace(instance, key, unitsPerMetre);
    const auto limited = managesMask(key, anchor);
    const auto mask = layerMaskOf(key, lodKey != 0 ? lodKey : static_cast<std::uint64_t>(instance.get_id()), unitsPerMetre,
        anchor, tier);
    if (mask != 0 || limited) server->instance_set_layer_mask(instance, mask);
    return limited ? mask : kLbUnmanagedMask;
}

void applyNode(godot::GeometryInstance3D& node, const Key& key, double unitsPerMetre, const godot::Vector3* anchor, int tier)
{
    const auto offset = static_cast<float>(stackOffset(key.order, unitsPerMetre));
    if (node.is_sorting_use_aabb_center()) node.set_sorting_use_aabb_center(false);
    if (node.get_sorting_offset() != offset) node.set_sorting_offset(offset);
    const auto limited = managesMask(key, anchor);
    if (const auto mask = layerMaskOf(key, static_cast<std::uint64_t>(node.get_instance_id()), unitsPerMetre, anchor, tier);
        (mask != 0 || limited) && node.get_layer_mask() != mask)
        node.set_layer_mask(mask);
}

void prioritize(const godot::Ref<godot::Material>& material, const Key& key)
{
    if (key.priority != 0 && material.is_valid() && material->get_render_priority() != key.priority)
        material->set_render_priority(key.priority);
}

auto prioritized(const godot::Ref<godot::Material>& material, const Key& key) -> godot::Ref<godot::Material>
{
    if (key.priority == 0 || material.is_null() || material->get_render_priority() == key.priority) return material;
    // #300: one copy per (material, priority) for every effect.
    auto shared = godot::Array{};
    shared.append("priority");
    shared.append(key.priority);
    shared_materials::appendState(shared, material);
    if (const auto found = godot::Ref<godot::Material>(shared_materials::find(shared)); found.is_valid()) return found;
    auto copy = godot::Ref<godot::Material>(material->duplicate());
    if (copy.is_null()) return material;
    copy->set_render_priority(key.priority);
    shared_materials::store(shared, copy);
    return copy;
}

auto prioritizedMesh(const godot::Ref<godot::Mesh>& mesh, const Key& key, bool meshOwned,
    const std::vector<godot::Ref<godot::Material>>& owned) -> godot::Ref<godot::Mesh>
{
    if (key.priority == 0 || mesh.is_null()) return mesh;
    auto shared = godot::Array{};
    const auto shares = !meshOwned && owned.empty(); // nothing of this draw's own in it
    if (shares)
    {
        shared.append("mesh priority");
        shared.append(key.priority);
        shared_materials::appendMeshState(shared, mesh);
        if (const auto found = godot::Ref<godot::Mesh>(shared_materials::find(shared)); found.is_valid()) return found;
    }
    auto out = mesh;
    for (auto surface = 0; surface < out->get_surface_count(); ++surface)
    {
        const auto material = out->surface_get_material(surface);
        if (material.is_null() || material->get_render_priority() == key.priority) continue;
        if (std::find(owned.begin(), owned.end(), material) != owned.end())
        {
            material->set_render_priority(key.priority);
            continue;
        }
        if (!meshOwned)
        {
            auto copy = godot::Ref<godot::Mesh>(out->duplicate());
            if (copy.is_null()) return mesh;
            out = copy;
            meshOwned = true;
        }
        out->surface_set_material(surface, prioritized(material, key));
    }
    if (shares && out != mesh) shared_materials::store(shared, out);
    return out;
}

} // namespace liberafx::godot_adapter::draw_order
