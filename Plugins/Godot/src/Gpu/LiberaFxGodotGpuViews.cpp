// #285 per-view evaluation of GPU sprite, model and metaball draws (docs/design/camera-views.md). Godot has no per-view
// hook, so each group of cameras past the first gets a node of its own (shown to that group's camera layers only) with
// its own MultiMesh and instance resources. Two kinds of groups:
//   - a draw that reads the camera has one per camera that draws it; present runs its Render Graph, sort and instance
//     pass once more with that camera's view. Group 0 is the emitter's own node; its passes run after those of the others, so its
//     outputs are what later passes (publish, the lights) read.
//   - a draw whose material reads LOD Fade (quality-lod.md §8.2.9) has one per value its cameras see, while they differ:
//     only the instance pass runs again, and each node's material gets its group's value.
#include "../Renderer/LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotGpuImpl.h"
#include "../Renderer/LiberaFxGodotLodViews.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/object.hpp>

namespace liberafx::godot_adapter {

namespace {

void swapPresentation(EmitterResources& resources, GpuViewVariant& variant)
{
    using std::swap;
    swap(resources.material, variant.material);
    swap(resources.multiMesh, variant.multiMesh);
    swap(resources.visualId, variant.visualId);
    swap(resources.instanceWork, variant.instanceWork);
    swap(resources.spriteCustom, variant.spriteCustom);
    swap(resources.spriteChannels, variant.spriteChannels);
    swap(resources.spriteChannelUniforms, variant.spriteChannelUniforms);
    swap(resources.spriteChannelTexture, variant.spriteChannelTexture);
    swap(resources.parameters, variant.parameters);
    swap(resources.parameterPass, variant.parameterPass);
    swap(resources.mirror, variant.mirror);
}

void hideNode(std::uint64_t visualId)
{
    if (auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(visualId)))
    {
        node->hide();
        node->queue_free();
    }
}

// Main thread: a copy of the emitter's node for one more group of cameras.
auto makeVariant(const EmitterConfig& config, EmitterResources& resources, godot::GeometryInstance3D& source) -> GpuViewVariant
{
    auto variant = GpuViewVariant{};
    if (config.metaball)
    {
        // Its own material (its own surface image); the node comes once present has set the surface up.
        if (resources.material.is_null()) return variant;
        variant.material = godot::Ref<godot::ShaderMaterial>(godot::Object::cast_to<godot::ShaderMaterial>(
            resources.material->duplicate().ptr()));
        variant.metaball = variant.material.is_valid();
        return variant;
    }
    if (resources.multiMesh.is_null()) return variant;
    auto mesh = resources.multiMesh->get_mesh();
    if (!config.model)
    {
        // A sprite: its own material (its own channel texture), on a quad of its own.
        if (resources.material.is_null()) return variant;
        variant.material = resources.materialShared ? resources.material // #300: nothing of this draw's in it
            : godot::Ref<godot::ShaderMaterial>(godot::Object::cast_to<godot::ShaderMaterial>(resources.material->duplicate().ptr()));
        if (variant.material.is_null()) return variant;
        auto quad = godot::Ref<godot::QuadMesh>{};
        quad.instantiate();
        quad->set_size(godot::Vector2(1, 1));
        quad->set_material(variant.material);
        mesh = quad;
        variant.spriteChannelTexture.instantiate();
        if (!resources.materialShared) variant.material->set_shader_parameter("libera_sprite_data", variant.spriteChannelTexture);
    }
    const auto count = resources.multiMesh->get_instance_count();
    variant.multiMesh.instantiate();
    variant.multiMesh->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
    variant.multiMesh->set_use_colors(false);
    variant.multiMesh->set_use_custom_data(true);
    variant.multiMesh->set_instance_count(count);
    variant.multiMesh->set_mesh(mesh);
    allocateInstances(resources.live, **variant.multiMesh); // #295: its own indirect commands, the emitter's count
    variant.multiMesh->set_visible_instance_count(resources.multiMesh->get_visible_instance_count());
    variant.multiMesh->set_custom_aabb(resources.multiMesh->get_custom_aabb());
    auto* node = memnew(godot::MultiMeshInstance3D);
    node->set_as_top_level(true);
    node->set_multimesh(variant.multiMesh);
    node->set_material_override(source.get_material_override());
    node->set_cast_shadows_setting(source.get_cast_shadows_setting());
    // Culled by its MultiMesh box (the emitter's, kept in step by updateViewVariants), never ignore-culling: that also
    // skips the cameras' layer test, and the copy would show to every camera (#285).
    if (auto* parent = source.get_parent()) parent->add_child(node);
    variant.parameters = attachParameters(config, resources.parameters != nullptr, node->get_instance()); // #300
    variant.visualId = node->get_instance_id();
    return variant;
}

// #285: a group's camera as the Render Graph and the sort read it.
void useView(Emitter& emitter, const std::array<float, 20>& view)
{
    std::copy(view.begin(), view.begin() + 16, emitter.renderRows.begin());
    std::copy(view.begin() + 16, view.end(), emitter.renderProjection.begin());
}

void freeDevice(godot::RenderingDevice& device, GpuViewVariant& variant)
{
    if (variant.metaball) releaseMetaball(device, variant.metaballSurface);
    // The uniform sets reference the buffers (and the MultiMesh buffer): free them first.
    releaseParameterPass(device, variant.parameterPass);
    variant.instanceWork.release(device);
    variant.mirror.work.release(device);
    for (auto* set : {&variant.spriteChannelUniforms})
    {
        if (set->is_valid() && device.uniform_set_is_valid(*set)) device.free_rid(*set);
        *set = godot::RID{};
    }
    if (variant.spriteChannelTexture.is_valid()) variant.spriteChannelTexture->set_texture_rd_rid(godot::RID{});
    for (auto* resource : {&variant.spriteCustom, &variant.spriteChannels})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = godot::RID{};
    }
}

// Render thread: a sprite group's channel storage, as the emitter's own (LiberaFxGodotGpuResources.cpp).
auto ensureSpriteStorage(godot::RenderingDevice& device, const Emitter& emitter, GpuViewVariant& variant) -> bool
{
    const auto& resources = emitter.particleResources();
    if (variant.spriteCustom.is_valid() && variant.spriteChannels.is_valid()) return true;
    const auto customBytes = static_cast<std::int64_t>(emitter.capacity) * spriteParts(emitter) * gpu::kLbSpriteChannelsBytes; // as the emitter's
    if (customBytes <= 0) return false;
    auto custom = godot::PackedByteArray{};
    custom.resize(customBytes);
    custom.fill(0);
    variant.spriteCustom = device.storage_buffer_create(static_cast<std::uint32_t>(customBytes), custom);
    auto format = device.texture_get_format(resources.spriteChannels);
    auto view = godot::Ref<godot::RDTextureView>{};
    view.instantiate();
    variant.spriteChannels = format.is_valid() ? device.texture_create(format, view) : godot::RID{};
    if (!variant.spriteCustom.is_valid() || !variant.spriteChannels.is_valid() ||
        device.texture_clear(variant.spriteChannels, godot::Color(0, 0, 0, 0), 0, 1, 0, 1) != godot::OK)
        return false;
    if (variant.spriteChannelTexture.is_valid()) variant.spriteChannelTexture->set_texture_rd_rid(variant.spriteChannels);
    return true;
}

} // namespace

auto PackageGpuRenderer::Impl::materialReadsLodFade(Emitter& emitter) -> bool
{
    const auto& levels = emitter.sort.levels;
    if (!levels.table || levels.entry < 0 || emitter.withoutNode() || emitter.target.renderTexture) return false;
    auto& resources = emitter.particleResources();
    if (lod_fade_material::reads(godot::Ref<godot::Material>(resources.material))) return true;
    if (lod_fade_material::reads(emitter.modelMaterial)) return true; // #380
    return emitter.model && emitter.ownMaterials() && resources.multiMesh.is_valid() &&
        lod_fade_material::reads(resources.multiMesh->get_mesh());
}

void PackageGpuRenderer::Impl::updateViewVariants(Emitter& emitter, godot::GeometryInstance3D* node)
{
    const auto fades = emitter.materialReadsLodFade;
    auto& resources = emitter.particleResources();
    const auto key = node ? static_cast<std::uint64_t>(node->get_instance_id()) : 0u;
    const auto presentable = node && !emitter.withoutNode() && !emitter.target.renderTexture &&
        (emitter.metaball ? resources.material.is_valid() : resources.multiMesh.is_valid());
    // #285: a draw that reads the camera (view rows, projection, a View Depth / Distance sort) splits per camera.
    constexpr auto kPerCamera = draw::kLbViewDependentViewRows | draw::kLbViewDependentProjection | draw::kLbViewDependentSort;
    const auto perCamera = presentable && (emitter.viewDependent & kPerCamera) != 0;
    emitter.viewCameras.clear();
    auto masks = std::vector<std::uint32_t>{};
    auto groups = 1;
    if (perCamera)
    {
        auto cameras = std::vector<lod_views::CameraGroup>{};
        lod_views::cameraGroups(key, emitter.sort.viewLayer, cameras);
        groups = std::max(1, static_cast<int>(cameras.size()));
        emitter.lodFadeGroups.assign(static_cast<std::size_t>(groups), std::array<float, 4>{1.0f, 1.0f, 0.0f, 0.0f});
        for (auto index = std::size_t{}; index < cameras.size(); ++index)
        {
            emitter.viewCameras.push_back(cameras[index].camera);
            masks.push_back(cameras[index].mask);
            if (fades)
                for (auto lane = 0; lane < 4; ++lane)
                    emitter.lodFadeGroups[index][static_cast<std::size_t>(lane)] = static_cast<float>(cameras[index].fade[lane]);
        }
        // Group 0 (the emitter's own node) shows to its camera only while the draw splits. A node without a Fixed box
        // ignores culling, which also skips the cameras' layer test: once split it is culled by its MultiMesh box (the
        // scene-wide one placeSortedDraws keeps) instead, so the layer mask takes effect (as GPU ribbons do).
        if (groups > 1)
        {
            node->set_layer_mask(masks.front());
            if (auto* server = godot::RenderingServer::get_singleton()) server->instance_set_ignore_culling(node->get_instance(), false);
        }
        else if (resources.cameraSplit && !emitter.sort.levels.table)
            node->set_layer_mask(emitter.sort.viewLayer != 0 ? emitter.sort.viewLayer : 1u); // as placeSortedDraws leaves it
        resources.cameraSplit = groups > 1;
    }
    else
    {
        const auto eligible = presentable && fades;
        if (eligible) lod_views::splitsByFade(key);
        groups = eligible ? lod_views::viewVariants(key) : 1;
        // #249: the emitter's own node, too, is culled by its box while split (ignore-culling skips the layer test).
        if (groups > 1)
            if (auto* server = godot::RenderingServer::get_singleton()) server->instance_set_ignore_culling(node->get_instance(), false);
        emitter.lodFadeGroups.assign(static_cast<std::size_t>(groups), std::array<float, 4>{1.0f, 1.0f, 0.0f, 0.0f});
        for (auto group = 0; group < groups && node && fades; ++group)
        {
            const lod_views::ScopedVariant scoped(group);
            double fade[4];
            lod_views::lodFade(key, fade);
            for (auto lane = 0; lane < 4; ++lane)
                emitter.lodFadeGroups[static_cast<std::size_t>(group)][static_cast<std::size_t>(lane)] = static_cast<float>(fade[lane]);
        }
        for (auto group = 0; group < groups; ++group) masks.push_back(lod_views::variantMask(key, group));
    }
    while (resources.viewVariants.size() > static_cast<std::size_t>(groups - 1))
    {
        hideNode(resources.viewVariants.back().visualId);
        resources.viewVariants.back().visualId = 0;
        if (resources.viewVariants.back().metaball) detachMetaball(resources.viewVariants.back().metaballSurface);
        resources.retiredViewVariants.push_back(std::move(resources.viewVariants.back()));
        resources.viewVariants.pop_back();
    }
    while (resources.viewVariants.size() < static_cast<std::size_t>(groups - 1))
    {
        auto variant = makeVariant(emitter, resources, *node);
        if (variant.visualId == 0 && !variant.metaball)
        {
            emitter.lodFadeGroups.resize(resources.viewVariants.size() + 1);
            if (emitter.viewCameras.size() > emitter.lodFadeGroups.size()) emitter.viewCameras.resize(emitter.lodFadeGroups.size());
            break;
        }
        resources.viewVariants.push_back(std::move(variant));
    }
    // A metaball group set up by present gets its node.
    for (auto& variant : resources.viewVariants)
        if (variant.metaball && variant.visualId == 0 && variant.metaballSurface.output.is_valid() && node->get_parent())
            if (auto* parent = godot::Object::cast_to<godot::Node3D>(node->get_parent()))
            {
                variant.visualId = attachMetaball(*parent, variant.material, variant.metaballSurface, emitter.castShadows);
                // Culled by its scene-wide box instead: ignore-culling also skips the cameras' layer test (#285).
                if (auto* copy = godot::Object::cast_to<godot::GeometryInstance3D>(godot::ObjectDB::get_instance(variant.visualId)))
                    if (auto* server = godot::RenderingServer::get_singleton())
                        server->instance_set_ignore_culling(copy->get_instance(), false);
            }
    const auto applyFade = [&](godot::GeometryInstance3D& drawn, std::size_t group)
    {
        if (!emitter.materialReadsLodFade || group >= emitter.lodFadeGroups.size()) return;
        double fade[4];
        std::copy(emitter.lodFadeGroups[group].begin(), emitter.lodFadeGroups[group].end(), fade);
        lod_fade_material::apply(drawn.get_instance(), fade);
    };
    if (node) applyFade(*node, 0);
    // Each group's node sits where the emitter's does and shows to its group's cameras only.
    for (auto index = std::size_t{}; index < resources.viewVariants.size(); ++index)
        if (auto* copy = godot::Object::cast_to<godot::GeometryInstance3D>(
                godot::ObjectDB::get_instance(resources.viewVariants[index].visualId)))
        {
            if (const auto placed = node->get_global_transform(); copy->get_global_transform() != placed)
            {
                copy->set_global_transform(placed);
                draw_order::jumped(copy->get_instance());
            }
            copy->set_visible(node->is_visible());
            applyFade(*copy, index + 1);
            copy->set_layer_mask(index + 1 < masks.size() ? masks[index + 1] : 0u);
            auto* instance = godot::Object::cast_to<godot::MultiMeshInstance3D>(copy);
            if (instance && instance->get_multimesh().is_valid() && resources.multiMesh.is_valid() &&
                instance->get_multimesh()->get_custom_aabb() != resources.multiMesh->get_custom_aabb())
                instance->get_multimesh()->set_custom_aabb(resources.multiMesh->get_custom_aabb());
        }
    if (!emitter.model || !node) return;
    // #631: last, when each node is as this frame draws it.
    const auto follow = [&](GpuMirror& mirror, const godot::Ref<godot::MultiMesh>& multiMesh, std::uint64_t visualId,
        const std::shared_ptr<material_parameters::Values>& parameters, std::size_t group) {
        if (auto* drawn = godot::Object::cast_to<godot::GeometryInstance3D>(godot::ObjectDB::get_instance(visualId)))
            updateMirror(resources.live, mirror, multiMesh, *drawn, parameters.get(),
                emitter.materialReadsLodFade && group < emitter.lodFadeGroups.size() ? &emitter.lodFadeGroups[group] : nullptr);
    };
    follow(resources.mirror, resources.multiMesh, resources.visualId, resources.parameters, 0);
    for (auto index = std::size_t{}; index < resources.viewVariants.size(); ++index)
    {
        auto& variant = resources.viewVariants[index];
        follow(variant.mirror, variant.multiMesh, variant.visualId, variant.parameters, index + 1);
    }
}

auto PackageGpuRenderer::Impl::recordViewVariants(godot::RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    for (auto& retired : resources.retiredViewVariants) freeDevice(device, retired);
    resources.retiredViewVariants.clear();
    if (resources.viewVariants.empty()) return true;
    // Only a group per camera evaluates the Render Graph again; LOD Fade groups read the outputs of the emitter's own run.
    const auto perCamera = !emitter.viewCameras.empty();
    auto ok = true;
    for (auto index = std::size_t{}; ok && index < resources.viewVariants.size(); ++index)
    {
        auto& variant = resources.viewVariants[index];
        if (index + 1 < emitter.viewGroupRows.size()) useView(emitter, emitter.viewGroupRows[index + 1]);
        if (variant.metaball)
        {
            if (!variant.metaballSurface.publishSet.is_valid())
            {
                auto error = godot::String{};
                if (setupMetaball(device, metaballPipelines,
                        emitter.metaballMaxGridResolution, variant.metaballSurface, error) != Result::Ok)
                    return false;
            }
            ok = (!perCamera || recordRenderGraph(device, graphPrograms, emitter)) &&
                recordMetaball(device, metaballPipelines, emitter, variant.metaballSurface);
            continue;
        }
        if (!emitter.model && !ensureSpriteStorage(device, emitter, variant)) return false;
        swapPresentation(resources, variant);
        // #285 a per-camera group sorts for its own camera (the sort reads the view rows).
        ok = (!perCamera || recordRenderGraph(device, graphPrograms, emitter) &&
                recordParticleSort(device, sortPrograms, emitter)) &&
            recordModelInstances(device, modelPrograms, emitter) && recordMirror(device, mirrorPrograms, emitter) &&
            recordSpriteInstances(device, spritePrograms, channelShader, channelPipeline, emitter);
        swapPresentation(resources, variant);
    }
    if (!emitter.viewGroupRows.empty()) useView(emitter, emitter.viewGroupRows.front());
    return ok;
}

void PackageGpuRenderer::Impl::releaseViewVariants(EmitterResources& resources)
{
    for (auto& variant : resources.viewVariants)
    {
        hideNode(variant.visualId);
        variant.visualId = 0;
        if (variant.metaball) detachMetaball(variant.metaballSurface);
        resources.retiredViewVariants.push_back(std::move(variant));
    }
    resources.viewVariants.clear();
}

void PackageGpuRenderer::Impl::freeViewVariants(godot::RenderingDevice& device, EmitterResources& resources)
{
    for (auto& retired : resources.retiredViewVariants) freeDevice(device, retired);
    resources.retiredViewVariants.clear();
}

} // namespace liberafx::godot_adapter
