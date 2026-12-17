// #258 per-view LOD Fade of GPU ribbons (docs/design/quality-lod.md §8.2.8). A ribbon whose Render Graph reads LOD Fade
// is drawn by one node on the camera layers of the cameras that draw it (lod_views keyed by that node). While those
// cameras see different values, group 0 stays on the ribbon's own node and image, and each further group gets a copy:
// the built points are copied before the Render Graph rewrites them, the copy is evaluated with its group's value and
// published into its own image, and its own node (the same strip mesh, a material reading that image) shows only on its
// group's layers. Trail history and the topology build run once; the copies exist only while the cameras disagree.
// #285: a ribbon whose Render Graph reads the camera splits the same way, one group per camera that draws it, each
// copy evaluated with its camera's view rows and projection.
// Split nodes are culled by their MultiMesh box instead of ignoring culling: Godot's ignore_culling also skips the
// cameras' layer test, so every camera would draw every copy.
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotGpuDetail.h"
#include "../Render/LiberaFxGodotLodViews.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <algorithm>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

static void hideVariantNode(std::uint64_t visualId)
{
    if (auto* node = Object::cast_to<Node3D>(ObjectDB::get_instance(visualId)))
    {
        node->hide();
        node->queue_free();
    }
}

void updateTopologyFadeVariants(const GpuTopologyDraw& draw, GpuTopologyResources& topology)
{
    auto* source = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(topology.visualId));
    const auto key = topology.visualId;
    const auto presentable = source && draw.rendered() && !draw.surface() && !draw.target.renderTexture &&
        topology.material.is_valid() && topology.multiMesh.is_valid();
    const auto fadeOf = [key](int group) {
        const lod_views::ScopedVariant scoped(group);
        double fade[4];
        lod_views::lodFade(key, fade);
        return std::array<float, 4>{static_cast<float>(fade[0]), static_cast<float>(fade[1]), static_cast<float>(fade[2]),
            static_cast<float>(fade[3])};
    };
    // #285 (camera-views.md): a Render Graph that reads the camera is evaluated once per camera that draws the ribbon:
    // group 0 on its own node for the first camera, a copy per further camera on that camera's layer.
    auto masks = std::vector<std::uint32_t>{};
    auto fades = std::vector<std::array<float, 4>>{};
    auto groups = 1;
    topology.viewCameras.clear();
    if (presentable && draw.perCamera())
    {
        auto cameras = std::vector<lod_views::CameraGroup>{};
        lod_views::cameraGroups(key, draw.sort.viewLayer, cameras);
        groups = std::max(1, static_cast<int>(cameras.size()));
        for (const auto& camera : cameras)
        {
            topology.viewCameras.push_back(camera.camera);
            masks.push_back(camera.mask);
            fades.push_back(draw.readsLodFade ? std::array<float, 4>{static_cast<float>(camera.fade[0]),
                static_cast<float>(camera.fade[1]), static_cast<float>(camera.fade[2]), static_cast<float>(camera.fade[3])}
                : std::array<float, 4>{1.0f, 1.0f, 0.0f, 0.0f});
        }
        if (groups > 1) source->set_layer_mask(masks.front());
        else if (topology.cameraSplit && !draw.sort.levels.table)
            source->set_layer_mask(draw.sort.viewLayer != 0 ? draw.sort.viewLayer : 1u); // as placeSortedDraws leaves it
        topology.cameraSplit = groups > 1;
        if (draw.readsLodFade) topology.lodFade = fades.empty() ? fadeOf(-1) : fades.front();
    }
    else
    {
        const auto splits = presentable && draw.readsLodFade;
        if (splits) lod_views::splitsByFade(key);
        groups = splits ? lod_views::fadeVariants(key) : 1;
        if (key != 0 && draw.readsLodFade) topology.lodFade = fadeOf(groups > 1 ? 0 : -1);
        for (auto group = 0; group < groups; ++group)
        {
            masks.push_back(lod_views::variantMask(key, group));
            fades.push_back(group == 0 || !draw.readsLodFade ? topology.lodFade : fadeOf(group));
        }
    }
    // The ribbon's own node ignores culling unless it has a Fixed box, which also skips the cameras' layer test: once
    // split it is culled by its MultiMesh box (the scene-wide or Fixed one placeSortedDraws keeps), so its group's layer
    // mask takes effect.
    if (auto* server = RenderingServer::get_singleton();
        server && groups > 1 && !topology.culledByBox && source && source->get_instance().is_valid())
    {
        server->instance_set_ignore_culling(source->get_instance(), false);
        topology.culledByBox = true;
    }
    while (topology.fadeVariants.size() > static_cast<std::size_t>(groups - 1))
    {
        auto& last = topology.fadeVariants.back();
        hideVariantNode(last.visualId);
        last.visualId = 0;
        topology.retiredFadeVariants.push_back(std::move(last));
        topology.fadeVariants.pop_back();
    }
    while (topology.fadeVariants.size() < static_cast<std::size_t>(groups - 1))
    {
        auto variant = GpuTopologyFadeVariant{};
        variant.texture.instantiate();
        // A material of its own with every parameter of the ribbon's (not duplicate(): its image would stay shared).
        variant.material.instantiate();
        variant.material->set_shader(topology.material->get_shader());
        variant.material->set_render_priority(topology.material->get_render_priority());
        const auto properties = topology.material->get_property_list();
        for (auto property = 0; property < properties.size(); ++property)
        {
            const auto name = String(Dictionary(properties[property])["name"]);
            if (name.begins_with("shader_parameter/")) variant.material->set(name, topology.material->get(name));
        }
        variant.material->set_shader_parameter("topology_state", variant.texture);
        auto* node = memnew(MultiMeshInstance3D);
        node->set_name("LiberaFxGpuTopologyLodFade");
        node->set_as_top_level(source->is_set_as_top_level());
        // Its own MultiMesh: Godot draws instances of one MultiMesh with one material (the first instance's).
        auto multiMesh = Ref<MultiMesh>{};
        multiMesh.instantiate();
        multiMesh->set_transform_format(MultiMesh::TRANSFORM_3D);
        multiMesh->set_mesh(topology.multiMesh->get_mesh());
        multiMesh->set_instance_count(topology.multiMesh->get_instance_count());
        multiMesh->set_buffer(topology.multiMesh->get_buffer());
        multiMesh->set_custom_aabb(topology.multiMesh->get_custom_aabb());
        variant.multiMesh = multiMesh;
        node->set_multimesh(multiMesh);
        node->set_material_override(variant.material); // culled by its MultiMesh box: ignore_culling skips layers too
        if (auto* parent = source->get_parent()) parent->add_child(node);
        variant.visualId = node->get_instance_id();
        topology.fadeVariants.push_back(std::move(variant));
    }
    for (auto index = std::size_t{}; index < topology.fadeVariants.size(); ++index)
    {
        auto& variant = topology.fadeVariants[index];
        const auto group = index + 1;
        variant.lodFade = group < fades.size() ? fades[group] : topology.lodFade;
        for (const auto* name : {"topology_sim_to_host", "topology_width_to_host"})
            variant.material->set_shader_parameter(name, topology.material->get_shader_parameter(name));
        if (auto* copy = Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(variant.visualId)))
        {
            copy->set_transform(source->get_transform());
            copy->set_sorting_offset(source->get_sorting_offset());
            copy->set_visible(source->is_visible());
            copy->set_layer_mask(group < masks.size() ? masks[group] : 0u);
            if (variant.multiMesh.is_valid() && variant.multiMesh->get_custom_aabb() != topology.multiMesh->get_custom_aabb())
                variant.multiMesh->set_custom_aabb(topology.multiMesh->get_custom_aabb());
        }
    }
}

auto prepareTopologyFadeVariants(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology) -> bool
{
    releaseTopologyFadeVariants(device, topology, false);
    for (auto& variant : topology.fadeVariants)
    {
        if (variant.output.is_valid()) continue;
        variant.points = device.storage_buffer_create(static_cast<std::uint32_t>(std::uint64_t{48} * topology.pointCapacity));
        auto format = device.texture_get_format(topology.output);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        variant.output = format.is_valid() ? device.texture_create(format, view) : RID{};
        // Its own Render Graph registers and outputs: the device may run its passes beside the ribbon's own.
        variant.renderRegisters = device.storage_buffer_create(
            static_cast<std::uint32_t>(std::uint64_t{topology.pointCapacity} * draw.renderRegisters * 4u));
        variant.renderOutputs = device.storage_buffer_create(static_cast<std::uint32_t>(std::uint64_t{topology.pointCapacity} * 12u * 4u));
        if (!variant.points.is_valid() || !variant.output.is_valid() || !variant.renderRegisters.is_valid() ||
            !variant.renderOutputs.is_valid())
            return false;
        auto publish = TypedArray<RDUniform>{};
        publish.append(gpu_runtime_detail::storageUniform(0, variant.points));
        publish.append(gpu_runtime_detail::storageUniform(1, topology.segments));
        publish.append(gpu_runtime_detail::storageUniform(2, topology.counters));
        publish.append(gpu_runtime_detail::imageUniform(3, variant.output));
        variant.publish = device.uniform_set_create(publish, pipelines.shaders[GpuTopologyPipelines::publish], 0);
        for (auto kernel = 0u; kernel < 2u; ++kernel)
        {
            auto bindings = TypedArray<RDUniform>{};
            for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, variant.points},
                     {1, topology.counters}, {2, topology.renderProgram}, {3, variant.renderRegisters},
                     {4, variant.renderOutputs}})
                bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
            variant.renderUniforms[kernel] = device.uniform_set_create(bindings, pipelines.renderShaders[kernel], 0);
        }
        if (!variant.publish.is_valid() || !variant.renderUniforms[0].is_valid() || !variant.renderUniforms[1].is_valid())
            return false;
        if (variant.texture.is_valid()) variant.texture->set_texture_rd_rid(variant.output);
    }
    return true;
}

auto recordTopologyFadeVariants(RenderingDevice& device, const GpuTopologyPipelines& pipelines,
    const GpuTopologyRenderFrame& frame, GpuTopologyResources& topology, const PackedByteArray& publishPush,
    std::uint32_t publishPushBytes) -> bool
{
    const auto ownFade = topology.lodFade;
    const auto ownUniforms = topology.renderUniforms;
    auto ok = true;
    auto view = frame;
    for (auto index = std::size_t{}; index < topology.fadeVariants.size(); ++index)
    {
        auto& variant = topology.fadeVariants[index];
        // #285: a copy per camera reads its camera's rows (group index + 1).
        if (index + 1 < topology.viewGroupRows.size()) useTopologyView(view, topology.viewGroupRows[index + 1]);
        if (!variant.publish.is_valid()) continue;
        const auto list = device.compute_list_begin();
        if (list < 0) { ok = false; break; }
        topology.lodFade = variant.lodFade;
        topology.renderUniforms = variant.renderUniforms;
        recordTopologyRender(device, list, pipelines, view, topology);
        device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[GpuTopologyPipelines::publish]);
        device.compute_list_bind_uniform_set(list, variant.publish, 0);
        device.compute_list_set_push_constant(list, publishPush, publishPushBytes);
        device.compute_list_dispatch(list, (topology.texels + 63u) / 64u, 1, 1);
        device.compute_list_end();
    }
    topology.lodFade = ownFade;
    topology.renderUniforms = ownUniforms;
    return ok;
}

static void freeVariant(RenderingDevice& device, GpuTopologyFadeVariant& variant)
{
    if (variant.texture.is_valid()) variant.texture->set_texture_rd_rid(RID{});
    // Godot frees a uniform set with any resource it references: free only live sets.
    for (auto* uniforms : {&variant.publish, &variant.renderUniforms[0], &variant.renderUniforms[1]})
    {
        if (uniforms->is_valid() && device.uniform_set_is_valid(*uniforms)) device.free_rid(*uniforms);
        *uniforms = RID{};
    }
    for (auto* resource : {&variant.output, &variant.points, &variant.renderRegisters, &variant.renderOutputs})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
}

void releaseTopologyFadeVariants(RenderingDevice& device, GpuTopologyResources& topology, bool all)
{
    for (auto& retired : topology.retiredFadeVariants) freeVariant(device, retired);
    topology.retiredFadeVariants.clear();
    if (!all) return;
    for (auto& variant : topology.fadeVariants) freeVariant(device, variant);
}

void detachTopologyFadeVariants(GpuTopologyResources& topology)
{
    for (auto& variant : topology.fadeVariants)
    {
        hideVariantNode(variant.visualId);
        variant.visualId = 0;
        topology.retiredFadeVariants.push_back(std::move(variant));
    }
    topology.fadeVariants.clear();
}

} // namespace liberafx::godot_adapter::gpu_detail
