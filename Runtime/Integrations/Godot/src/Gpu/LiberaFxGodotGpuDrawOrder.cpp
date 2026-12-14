// Draw order of GPU draws (docs/design/sort-order.md §2, #130): every sprite, model and metaball node and every
// GPU topology (ribbon) node sits at the sort anchor with its sort offset; the kernels and the topology shader
// place geometry relative to it (anchoredRows), and a Sort Group's Global Order is its materials' render_priority.
// Bounds (docs/design/bounds.md, #133): each node's MultiMesh custom AABB is its package box (Fixed, in the scope
// owner's space) re-expressed at the anchor, and Godot culls with it. Without a Fixed box (older packages) the
// node keeps gpuDrawBounds and ignores culling.
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotRenderTargetLayers.h"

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
    const bounds::Box& box, const bounds::Owner& owner)
{
    auto* node = godot::Object::cast_to<godot::GeometryInstance3D>(godot::ObjectDB::get_instance(visualId));
    if (!node) return;
    const auto transform = godot::Transform3D(godot::Basis(), anchor);
    if (node->get_transform() != transform) node->set_transform(transform);
    draw_order::applyNode(*node, key, owner.coordinates.unitsPerMetre);
    // GPU positions never reach the CPU: only a Fixed box replaces the scene-wide one (Auto is a compile error).
    auto* instance = godot::Object::cast_to<godot::MultiMeshInstance3D>(node);
    const auto multiMesh = instance ? instance->get_multimesh() : godot::Ref<godot::MultiMesh>{};
    auto aabb = godot::AABB{};
    if (!box.present || !box.fixed || multiMesh.is_null() || !bounds::resolve(box, owner, transform, {}, aabb)) return;
    if (multiMesh->get_custom_aabb() == aabb) return;
    multiMesh->set_custom_aabb(aabb);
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

void placeSortedDraws(std::vector<Emitter>& emitters, godot::Node3D* root, const CoordinateBasis& coordinates)
{
    const auto anchor = draw_order::anchorOf(root ? root->get_parent() : nullptr);
    const auto owner = bounds::ownerOf(root ? root->get_parent() : nullptr, coordinates);
    for (auto& emitter : emitters)
    {
        emitter.sortAnchor = anchor;
        auto& resources = emitter.particleResources();
        if (resources.visualId != 0)
        {
            placeNode(resources.visualId, anchor, emitter.sort, emitter.bounds, owner);
            // #181: a Procedural Model draws with its own override material.
            if (emitter.model && emitter.proceduralModel.empty()) prioritizeModel(emitter);
            else draw_order::prioritize(resources.material, emitter.sort); // the emitter's own sprite / metaball material
        }
        for (auto index = std::size_t{}; index < resources.topologies.size() && index < emitter.topologyDraws.size(); ++index)
        {
            auto& topology = resources.topologies[index];
            if (topology.visualId == 0) continue;
            placeNode(topology.visualId, anchor, emitter.topologyDraws[index].sort, emitter.topologyDraws[index].bounds, owner);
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

auto gpuDrawBounds() -> godot::AABB
{
    constexpr auto extent = 1.0e5f;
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
