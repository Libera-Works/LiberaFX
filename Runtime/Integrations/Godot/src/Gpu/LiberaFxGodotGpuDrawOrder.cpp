// Draw order of GPU draws (docs/design/sort-order.md §2, #130): every sprite, model and metaball node and every
// GPU topology (ribbon) node sits at the sort anchor with its sort offset; the kernels and the topology shader
// place geometry relative to it (anchoredRows), and a Sort Group's Global Order is its materials' render_priority.
#include "LiberaFxGodotGpuInternal.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/core/object.hpp>

namespace liberafx::godot_adapter::gpu_detail {

namespace {

// A top-level draw node at the anchor (identity basis: the rows carry the coordinate basis) with its sort offset.
void placeNode(std::uint64_t visualId, const godot::Vector3& anchor, const draw_order::Key& key)
{
    auto* node = godot::Object::cast_to<godot::GeometryInstance3D>(godot::ObjectDB::get_instance(visualId));
    if (!node) return;
    const auto transform = godot::Transform3D(godot::Basis(), anchor);
    if (node->get_transform() != transform) node->set_transform(transform);
    draw_order::applyNode(*node, key);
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

void placeSortedDraws(std::vector<Emitter>& emitters, godot::Node3D* root)
{
    const auto anchor = draw_order::anchorOf(root ? root->get_parent() : nullptr);
    for (auto& emitter : emitters)
    {
        emitter.sortAnchor = anchor;
        auto& resources = emitter.particleResources();
        if (resources.visualId != 0)
        {
            placeNode(resources.visualId, anchor, emitter.sort);
            if (emitter.model) prioritizeModel(emitter);
            else draw_order::prioritize(resources.material, emitter.sort); // the emitter's own sprite / metaball material
        }
        for (auto index = std::size_t{}; index < resources.topologies.size() && index < emitter.topologyDraws.size(); ++index)
        {
            auto& topology = resources.topologies[index];
            if (topology.visualId == 0) continue;
            placeNode(topology.visualId, anchor, emitter.topologyDraws[index].sort);
            draw_order::prioritize(topology.material, emitter.topologyDraws[index].sort);
        }
    }
}

auto anchoredRows(const Emitter& emitter) -> std::array<float, 12>
{
    auto rows = emitter.effectToHost;
    for (auto row = 0; row < 3; ++row)
        rows[static_cast<std::size_t>(row * 4 + 3)] -= static_cast<float>(emitter.sortAnchor[row]);
    return rows;
}

auto gpuDrawBounds() -> godot::AABB
{
    constexpr auto extent = 1.0e5f;
    return godot::AABB(godot::Vector3(-extent, -extent, -extent), godot::Vector3(2 * extent, 2 * extent, 2 * extent));
}

void hideSkippedDraw(const EmitterConfig& emitter, std::uint64_t visualId)
{
    if (!emitter.drawSkipped) return;
    if (auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(visualId)))
        node->hide();
}

} // namespace liberafx::godot_adapter::gpu_detail
