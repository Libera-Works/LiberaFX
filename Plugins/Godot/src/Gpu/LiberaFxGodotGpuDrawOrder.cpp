// Draw order of GPU draws (docs/design/sort-order.md §2, #130): every sprite, model and metaball node and every
// GPU topology (ribbon) node sits at the sort anchor with its sort offset; the kernels and the topology shader
// place geometry relative to it (anchoredRows), and a Sort Group's Global Order is its materials' render_priority.
// Bounds (docs/design/bounds.md, #133): each node's MultiMesh custom AABB is its package box (Fixed, in the scope
// owner's space) re-expressed at the anchor, and Godot culls with it. Without a Fixed box (older packages) the
// node keeps gpuDrawBounds and ignores culling.
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaFxGodotRenderTargetLayers.h"

#include <cmath>

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/visual_instance3d.hpp>
#include <godot_cpp/core/object.hpp>

namespace liberafx::godot_adapter::gpu_detail {

namespace {

// A top-level draw node at the anchor (identity basis: the rows carry the coordinate basis) with its sort offset
// and its package box.
void placeNode(std::uint64_t visualId, const godot::Vector3& anchor, const draw_order::Key& key,
    const bounds::Box& box, const bounds::Owner& owner, int tier)
{
    auto* node = godot::Object::cast_to<godot::GeometryInstance3D>(godot::ObjectDB::get_instance(visualId));
    if (!node) return;
    const auto transform = godot::Transform3D(godot::Basis(), anchor);
    if (node->get_transform() != transform)
    {
        node->set_transform(transform);
        draw_order::jumped(node->get_instance());
    }
    draw_order::applyNode(*node, key, owner.coordinates.unitsPerMetre, &anchor, tier); // #146/#185 LOD view layers
    // GPU positions never reach the CPU: only a Fixed box replaces the scene-wide one (Auto is a compile error).
    auto* instance = godot::Object::cast_to<godot::MultiMeshInstance3D>(node);
    const auto multiMesh = instance ? instance->get_multimesh() : godot::Ref<godot::MultiMesh>{};
    if (multiMesh.is_null()) return;
    auto aabb = godot::AABB{};
    const auto fixed = box.present && box.fixed && bounds::resolve(box, owner, transform, {}, aabb);
    // #162: without a package box the scene-wide box is metres, so it follows the effect's units per metre.
    if (!fixed) aabb = gpuDrawBounds(owner.coordinates.unitsPerMetre);
    if (multiMesh->get_custom_aabb() == aabb) return;
    multiMesh->set_custom_aabb(aabb);
    if (!fixed) return;
    if (auto* server = godot::RenderingServer::get_singleton()) server->instance_set_ignore_culling(node->get_instance(), false);
}

// A GPU Model Renderer's mesh with Global Order: its driven material copies change in place, other surfaces
// get copies (once: afterwards every surface already carries the priority).
void prioritizeModel(Emitter& emitter)
{
    auto& resources = emitter.particleResources();
    if (emitter.sort.priority == 0 || resources.multiMesh.is_null()) return;
    const auto mesh = resources.multiMesh->get_mesh();
    auto owned = std::vector<godot::Ref<godot::Material>>{};
    for (const auto& material : emitter.modelInputMaterials) owned.push_back(material);
    const auto prioritized = draw_order::prioritizedMesh(mesh, emitter.sort,
        mesh.is_valid() && mesh == emitter.modelInputMesh, owned);
    if (prioritized != mesh) resources.multiMesh->set_mesh(prioritized);
}

} // namespace

auto prioritizedModelMaterial(const Emitter& emitter) -> godot::Ref<godot::Material>
{
    if (emitter.modelInputMaterials.empty()) return draw_order::prioritized(emitter.modelMaterial, emitter.sort);
    draw_order::prioritize(emitter.modelMaterial, emitter.sort);
    return emitter.modelMaterial;
}

void placeSortedDraws(std::vector<Emitter>& emitters, godot::Node3D* root, const SpawnableHost& host, int tier)
{
    const auto rootAnchor = draw_order::anchorOf(root ? root->get_parent() : nullptr);
    const auto owner = bounds::ownerOf(root ? root->get_parent() : nullptr, host.coordinateBasis());
    for (auto& emitter : emitters)
    {
        const auto anchor = scopeAnchor(host, emitter.containerId.data(), emitter.instanceId, rootAnchor); // #262
        auto scopeOwner = owner; // #262: a Fixed box sits at the instance's anchor
        if (emitter.instanceId != 0) scopeOwner.transform.origin = anchor;
        emitter.sortAnchor = anchor;
        emitter.lodTier = tier;
        emitter.lodUnitsPerMetre = owner.coordinates.unitsPerMetre;
        auto& resources = emitter.particleResources();
        if (resources.lights) // #150
        {
            auto box = godot::AABB{};
            const auto at = godot::Transform3D(godot::Basis(), anchor);
            if (emitter.bounds.present && emitter.bounds.fixed) bounds::resolve(emitter.bounds, scopeOwner, at, {}, box);
            resources.lights->box = box.size == godot::Vector3() ? godot::AABB{} : at.xform(box);
        }
        if (resources.visualId != 0)
        {
            placeNode(resources.visualId, anchor, emitter.sort, emitter.bounds, scopeOwner, tier);
            // #181: a Procedural Model or Material draws with its own override material.
            if (emitter.model && emitter.ownMaterials()) prioritizeModel(emitter);
            else draw_order::prioritize(resources.material, emitter.sort); // the emitter's own sprite / metaball material
        }
        for (auto index = std::size_t{}; index < resources.topologies.size() && index < emitter.topologyDraws.size(); ++index)
        {
            auto& topology = resources.topologies[index];
            if (topology.visualId == 0) continue;
            placeNode(topology.visualId, anchor, emitter.topologyDraws[index].sort, emitter.topologyDraws[index].bounds, scopeOwner, tier);
            draw_order::prioritize(topology.material, emitter.topologyDraws[index].sort);
        }
    }
}

auto anchoredRows(const Emitter& emitter) -> std::array<float, 12>
{
    auto rows = emitter.effectToHost;
    for (auto row = 0; row < 3; ++row)
    {
        auto& lane = rows[static_cast<std::size_t>(row * 4 + 3)];
        lane = static_cast<float>(static_cast<double>(lane) + emitter.originHost[static_cast<std::size_t>(row)] -
            static_cast<double>(emitter.sortAnchor[row]));
    }
    return rows;
}

auto unitsPerMetreOf(const Emitter& emitter) -> double
{
    const auto& rows = emitter.effectToHost;
    const auto units = std::sqrt(static_cast<double>(rows[0]) * rows[0] + static_cast<double>(rows[4]) * rows[4] +
        static_cast<double>(rows[8]) * rows[8]);
    return units > 0.0 && std::isfinite(units) ? units : 1.0;
}

auto gpuDrawBounds(double unitsPerMetre) -> godot::AABB
{
    const auto units = unitsPerMetre > 0.0 && std::isfinite(unitsPerMetre) ? unitsPerMetre : 1.0;
    const auto extent = static_cast<float>(kLbGpuDrawExtentMetres * units);
    return godot::AABB(godot::Vector3(-extent, -extent, -extent), godot::Vector3(2 * extent, 2 * extent, 2 * extent));
}

void hideSkippedDraw(const EmitterConfig& emitter, std::uint64_t visualId)
{
    if (!emitter.target.renderTexture) return;
    if (emitter.target.layer)
    {
        if (auto* node = godot::Object::cast_to<godot::VisualInstance3D>(godot::ObjectDB::get_instance(visualId)))
            node->set_layer_mask(render_targets::layerMask(emitter.target.slot));
        return;
    }
    if (auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(visualId)))
        node->hide();
}

} // namespace liberafx::godot_adapter::gpu_detail
