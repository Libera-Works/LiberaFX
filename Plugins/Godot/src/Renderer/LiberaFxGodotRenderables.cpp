// Direct RenderingServer instances of draws and CPU particle batches, and their materials.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotSharedMaterials.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotGpuCpuSprites.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaProceduralMaterialShader.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Host/LbSceneBindings.h"
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <algorithm>
#include <map>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter {


using render_detail::sameId;
using render_detail::toReal;
auto PackageRenderRenderer::makeRenderable(godot::Node3D& parent, const Draw& definition,
    RenderInstance& out, const std::array<std::uint8_t, 16>& container,
    const std::uint64_t instance) -> Result
{
    auto draw = definition;
    auto mainTexture = godot::Ref<godot::Texture2D>{};
    for (const auto& binding : draw.generatedTextures)
    {
        auto texture = gpu_ ? gpu_->outputTexture(binding.producerNodeId, container, instance, binding.output)
            : godot::Ref<godot::Texture2D>{};
        if (texture.is_null())
        {
            return Result::InvalidArgument;
        }
        if (binding.mainTexture)
        {
            mainTexture = texture;
            draw.ribbonTexture = texture;
        }
        else
        {
            for (auto& parameter : draw.parameters)
            {
                if (parameter.slot == binding.slot && parameter.name == godot::StringName(binding.name))
                {
                    parameter.texture = texture;
                }
            }
        }
    }
    if (draw.ribbon) {
        auto error = godot::String{};
        const auto hostMatIt = draw.materials.find(0);
        const auto hostMaterial = hostMatIt != draw.materials.end()
            ? hostMatIt->second
            : godot::Ref<godot::Material>{};
        if (!RibbonRenderer::create(parent, draw.ribbonDefinition,
                draw.ribbonTexture, out.ribbon, error, hostMaterial, draw.target.adds, draw.ribbonPicture))
        {
            godot::UtilityFunctions::push_error(error.is_empty()
                ? godot::String("Ribbon scope is unavailable.") : error);
            return Result::InvalidArgument;
        }
        out.ribbon->setSort(draw.sort, coordinates_.unitsPerMetre);
        out.ribbon->setViewDependent(draw.ribbonViewDependent);
        out.ribbon->setBounds(draw.bounds);
        if (draw.target.renderTexture)
        {
            // Under a Render Texture target the strip draws only into the slot's layer view (#132).
            out.layer = std::make_unique<render_targets::LayerHandle>(draw.target, parent);
            out.layer->apply(out.ribbon->renderingInstance());
        }
        for (const auto& parameter : draw.parameters)
        {
            if (parameter.texture.is_valid())
            {
                out.ribbon->setShaderParameter(parameter.name, parameter.texture);
            }
        }
        return Result::Ok;
    }
    // Models draw through their CPU renderers (makeCpuModelRenderable); only ribbons are scope draws.
    return Result::UnsupportedBinary;
}

// A CPU sprite: one MultiMesh of the built-in unit quad drawn with the sprite's material. Each
// instance is a particle (times its composition parts): transform, then INSTANCE_CUSTOM = color.
auto PackageRenderRenderer::makeCpuRenderable(godot::Node3D& parent,
    const CpuParticleDraw& draw, CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container,
    std::uint64_t instance, const CpuParticleRenderInstance* first) -> Result
{
    out.bounds = draw.bounds; // bounds.md: resolved by updateCpuBounds / updateCpuMetaball
    // Under a Render Texture target, models, metaballs and Engine Material sprites draw with their own materials into
    // the slot's layer view only (#132): their instances sit on the slot's layer, which no game camera sees.
    const auto layered = [&](Result result) {
        if (result != Result::Ok || !draw.target.layer) return result;
        out.layer = std::make_unique<render_targets::LayerHandle>(draw.target, parent);
        out.layer->apply(out.instance.get());
        out.layer->apply(out.mirrorInstance.get());
        return result;
    };
    if (draw.light) return makeCpuLightRenderable(draw, out); // #150
    if (draw.decal) return makeCpuDecalRenderable(draw, out); // #171 framebuffer only (Core)
    if (draw.metaball) return layered(makeCpuMetaballRenderable(parent, draw, out, container, instance, first));
    if (draw.model) return layered(makeCpuModelRenderable(parent, draw, out, container, instance, first));
    auto quad = godot::Ref<godot::QuadMesh>{};
    quad.instantiate();
    quad->set_size(godot::Vector2(1, 1));
    if (draw.material.kind == sprites::MaterialKind::Procedural)
    {
        out.spriteMaterial.instantiate();
        out.spriteMaterial->set_shader(sprites::proceduralCpuShader(procedural_adapter::Blend::Alpha));
        out.drawMaterial = out.spriteMaterial;
    }
    else if (auto shared = material_parameters::sharedSpriteMaterial(draw.material, draw.sort.priority); shared.is_valid())
    {
        out.spriteMaterial = shared; // #300
        out.drawMaterial = shared;
        out.materialShared = true;
    }
    else
    {
        out.drawMaterial = sprites::makeMaterial(draw.material, draw.sort.viewLayer,
            coordinates_.unitsPerMetre > 0.0 ? 1.0 / coordinates_.unitsPerMetre : 1.0);
        out.spriteMaterial = godot::Ref<godot::ShaderMaterial>(out.drawMaterial);
    }
    if (out.drawMaterial.is_null()) return Result::InvalidArgument;
    // Global Order: on the renderer's own material, or (#300) a copy shared per priority of one it does not own.
    if (godot::Object::cast_to<godot::ShaderMaterial>(out.drawMaterial.ptr())) draw_order::prioritize(out.drawMaterial, draw.sort);
    else out.drawMaterial = draw_order::prioritized(out.drawMaterial, draw.sort);
    quad->set_material(out.drawMaterial);
    out.quad = quad;
    out.parameters = material_parameters::make(material_parameters::reads(out.drawMaterial), true, draw.materialParameters);
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok) {
        return Result::InvalidBinary;
    }
    out.renderEvaluator = std::move(evaluator);
    const auto batch = makeCpuBatch(parent, quad, out);
    // #151 fix 2b, #285 stage 1: a sprite with a GPU program draws through the GPU sprite chain wherever there is
    // compute, with any material and under a Render Texture target too (cpuSpriteOnGpu decides per frame).
    if (batch == Result::Ok && draw.gpuProgram && out.drawMaterial.is_valid())
    {
        auto config = gpu_detail::CpuSpriteGpuConfig{};
        config.program = draw.gpuProgram;
        config.parts = draw.hasSpriteAnimation ? static_cast<std::uint32_t>(draw.spriteAnimation.partCount()) : 1u;
        if (draw.hasSpriteAnimation)
            for (const auto value : draw.spriteAnimation.values()) config.timeline.push_back(static_cast<float>(value));
        config.frameBlend = draw.frameBlend;
        config.parameters = out.parameters ? out.parameters->layout() : nullptr; // #300
        config.channelImage = !out.materialShared;
        config.sortMode = static_cast<std::uint32_t>(draw.sortMode);
        config.sortMethod = static_cast<std::uint32_t>(draw.sortMethod);
        config.sortResolution = draw.sortResolution;
        config.sortBox = draw.bounds.present && draw.bounds.fixed && !draw.bounds.camera;
        config.sortCenter = draw.bounds.center;
        config.sortExtent = draw.bounds.extent;
        out.gpuSprites = std::make_shared<gpu_detail::CpuSpriteGpu>(std::move(config));
    }
    if (draw.target.layer) return layered(batch);
    if (batch != Result::Ok || !draw.target.renderTexture) return batch;
    // Under a Render Texture target (#131): the quads go to the slot, never into the scene (no camera sees layer 0).
    godot::RenderingServer::get_singleton()->instance_set_layer_mask(out.instance.get(), 0);
    out.renderTarget = std::make_unique<render_targets::Handle>(draw.target.slot, draw.target.blend, draw.target.order);
    return Result::Ok;
}

auto PackageRenderRenderer::makeCpuBatch(godot::Node3D& parent, const godot::Ref<godot::Mesh>& mesh,
    CpuParticleRenderInstance& out) -> Result
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return Result::InvalidArgument;
    out.instanceStride = 16;
    out.multiMesh = OwnedRenderingRid(server->multimesh_create());
    if (!out.multiMesh.isValid()) return Result::InsufficientWork;
    // The Render Graph color is the instance's custom data (INSTANCE_CUSTOM), for materials to use.
    server->multimesh_allocate_data(out.multiMesh.get(), 1, godot::RenderingServer::MULTIMESH_TRANSFORM_3D, false, true);
    if (mesh.is_valid()) server->multimesh_set_mesh(out.multiMesh.get(), mesh->get_rid());
    server->multimesh_set_visible_instances(out.multiMesh.get(), 0);
    out.instance = OwnedRenderingRid(server->instance_create());
    if (!out.instance.isValid()) return Result::InsufficientWork;
    server->instance_set_base(out.instance.get(), out.multiMesh.get());
    auto world = worldOf(parent);
    server->instance_set_scenario(out.instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(out.instance.get(), parent.get_global_transform());
    server->instance_geometry_set_cast_shadows_setting(out.instance.get(), godot::RenderingServer::SHADOW_CASTING_SETTING_OFF);
    server->instance_set_visible(out.instance.get(), false);
    out.buffer.resize(out.instanceStride);
    if (out.buffer.size() != static_cast<std::int64_t>(out.instanceStride)) return Result::InsufficientWork;
    out.capacity = 1;
    return Result::Ok;
}

namespace
{
// A material parameter's value from its lanes, as the parameter's Godot type.
auto parameterValue(godot::Variant::Type type, const std::array<double, 4>& lanes) -> godot::Variant
{
    if (type == godot::Variant::FLOAT)
    {
        return godot::Variant(lanes[0]);
    }
    if (type == godot::Variant::COLOR)
    {
        return godot::Variant(godot::Color(lanes[0], lanes[1], lanes[2], lanes[3]));
    }
    return godot::Variant(godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]));
}
} // namespace

// A CPU model renderer: one MultiMesh of the bound model (with its material overrides and
// authored parameters); each instance is a particle placed and coloured by the Render Graph.
// A Procedural Model takes its mesh from the procedural scope on the first update. first (#300): the draw this one is a
// view's copy of; its materials hold nothing of a view, so every copy draws with them.
auto PackageRenderRenderer::makeCpuModelRenderable(godot::Node3D& parent,
    const CpuParticleDraw& draw, CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container,
    std::uint64_t instance, const CpuParticleRenderInstance* first) -> Result
{
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok) {
        return Result::InvalidBinary;
    }
    out.renderEvaluator = std::move(evaluator);
    if (!draw.proceduralModel.empty())
    {
        if (draw.engineMaterialOnProcedural())
        {
            const auto result = makeProceduralModelMaterial(draw, out, container, instance, first);
            return result == Result::Ok ? makeCpuBatch(parent, {}, out) : result;
        }
        if (first) out.spriteMaterial = first->spriteMaterial;
        out.parameters = material_parameters::make(!draw.materialParameters.empty(), false, draw.materialParameters); // #337
        return makeCpuBatch(parent, {}, out);
    }
    auto found = meshBindings_.find(draw.modelDraw.assetIdentity);
    if (found == meshBindings_.end() || !found->second.is_valid()) {
        return Result::InvalidArgument;
    }
    auto mesh = found->second;
    // #300: a model with constant parameters is one mesh and material set for every effect.
    const auto procedural = draw.proceduralOnEngineModel(); // #380: its material is made with the first update, as a Procedural Model's
    if (procedural && first) out.spriteMaterial = first->spriteMaterial;
    const auto constant = !procedural && hasConstantMaterials(draw.modelDraw);
    const auto key = constant ? modelKey(mesh, draw.modelDraw, draw.sort.priority) : godot::Array{};
    const auto shared = first ? first->modelMesh
        : constant ? godot::Ref<godot::Mesh>(shared_materials::find(key)) : godot::Ref<godot::Mesh>{};
    auto materials = RenderInstance{};
    if (first) materials.shaderMaterials = first->modelMaterials;
    auto result = Result::Ok;
    if (shared.is_valid()) mesh = shared;
    else if (!procedural) result = applyMaterials(mesh, draw.modelDraw, materials);
    // first or shared: its values are set already.
    if (result == Result::Ok && shared.is_null() && !procedural) result = setMaterialValues(draw.modelDraw, materials, container, instance);
    if (result != Result::Ok) return result;
    out.modelMaterials = materials.shaderMaterials;
    // Global Order (sort-order.md): this renderer's material copies change in place, shared ones are copied.
    auto ownedMaterials = std::vector<godot::Ref<godot::Material>>{};
    for (const auto& [slot, material] : materials.shaderMaterials) ownedMaterials.push_back(material);
    if (shared.is_null() && !procedural)
    {
        mesh = draw_order::prioritizedMesh(mesh, draw.sort, mesh != found->second, ownedMaterials);
        if (constant) shared_materials::store(key, mesh);
    }
    out.modelMesh = mesh;
    out.parameters = material_parameters::make(procedural ? !draw.materialParameters.empty() : material_parameters::reads(mesh), false, draw.materialParameters);
    out.modelRadius = static_cast<double>(mesh->get_aabb().get_size().length() * 0.5f +
        mesh->get_aabb().get_center().length());
    const auto batch = makeCpuBatch(parent, mesh, out);
    // #285 stage 2: with a GPU program the model draws through the GPU chain wherever there is compute (the MultiMesh
    // route: Godot draws GPU-written instances with any material); cpuSpriteOnGpu decides per frame.
    if (batch == Result::Ok && draw.gpuProgram)
    {
        auto config = gpu_detail::CpuSpriteGpuConfig{};
        config.program = draw.gpuProgram;
        config.model = true;
        config.parameters = out.parameters ? out.parameters->layout() : nullptr; // #300
        const auto box = mesh->get_aabb();
        for (auto axis = 0; axis < 3; ++axis)
        {
            config.meshCentre[axis] = static_cast<double>(box.get_center()[axis]);
            config.meshExtent[axis] = static_cast<double>(box.get_size()[axis]) * 0.5;
        }
        config.sortMode = static_cast<std::uint32_t>(draw.sortMode);
        config.sortMethod = static_cast<std::uint32_t>(draw.sortMethod);
        config.sortResolution = draw.sortResolution;
        config.sortBox = draw.bounds.present && draw.bounds.fixed && !draw.bounds.camera;
        config.sortCenter = draw.bounds.center;
        config.sortExtent = draw.bounds.extent;
        out.gpuSprites = std::make_shared<gpu_detail::CpuSpriteGpu>(std::move(config));
    }
    return batch;
}

auto PackageRenderRenderer::setMaterialValues(const Draw& draw, const RenderInstance& materials,
    const std::array<std::uint8_t, 16>& container, std::uint64_t instance) const -> Result
{
    for (const auto& parameter : draw.parameters)
        if (parameter.texture.is_null())
            materials.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name,
                parameterValue(parameter.type, parameter.input.defaults));
    // Generated textures (Fluid 2D outputs) bound to the renderer's Engine Material, from this scope's producer.
    for (const auto& binding : draw.generatedTextures)
    {
        if (binding.mainTexture) continue;
        const auto texture = gpu_ ? gpu_->outputTexture(binding.producerNodeId, container, instance, binding.output)
            : godot::Ref<godot::Texture2D>{};
        const auto material = materials.shaderMaterials.find(binding.slot);
        if (texture.is_null() || material == materials.shaderMaterials.end()) return Result::InvalidArgument;
        material->second->set_shader_parameter(godot::StringName(binding.name), texture);
    }
    return Result::Ok;
}

// #380: a Procedural Model with an Engine Material. Its mesh comes from the scope later and changes there, so the material is
// the instance's override (updateCpuParticle sets it with the mesh) and never touches the mesh.
auto PackageRenderRenderer::makeProceduralModelMaterial(const CpuParticleDraw& draw, CpuParticleRenderInstance& out,
    const std::array<std::uint8_t, 16>& container, std::uint64_t instance, const CpuParticleRenderInstance* first) const -> Result
{
    const auto& model = draw.modelDraw;
    if (first)
    {
        out.drawMaterial = first->drawMaterial;
        out.modelMaterials = first->modelMaterials;
    }
    else
    {
        // #300: one material for every effect while nothing sets a value on it later.
        const auto constant = hasConstantMaterials(model);
        const auto key = constant ? modelKey({}, model, draw.sort.priority) : godot::Array{};
        if (constant) out.drawMaterial = godot::Ref<godot::Material>(shared_materials::find(key));
        if (out.drawMaterial.is_null())
        {
            auto materials = RenderInstance{};
            auto prepared = std::map<std::int32_t, godot::Ref<godot::Material>>{};
            auto result = prepareMaterials(model, materials, prepared);
            if (result == Result::Ok) result = setMaterialValues(model, materials, container, instance);
            if (result != Result::Ok) return result;
            auto material = prepared.at(0);
            // Global Order (sort-order.md): this renderer's copy changes in place, a bound material is copied.
            if (!materials.shaderMaterials.empty()) draw_order::prioritize(material, draw.sort);
            else material = draw_order::prioritized(material, draw.sort);
            out.drawMaterial = material;
            out.modelMaterials = materials.shaderMaterials;
            // A material nobody copied is the user's own: it needs no entry.
            if (constant && !materials.shaderMaterials.empty()) shared_materials::store(key, material);
        }
    }
    out.parameters = material_parameters::make(material_parameters::reads(out.drawMaterial), false, draw.materialParameters);
    return Result::Ok;
}

auto PackageRenderRenderer::updateCpuModelInputs(SpawnableHost& host, const SpawnableScope& scope,
    const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable) -> Result
{
    for (const auto& parameter : draw.modelDraw.parameters)
    {
        if (parameter.texture.is_valid() || !parameter.input.connected)
        {
            continue;
        }
        const auto material = renderable.modelMaterials.find(parameter.slot);
        if (material == renderable.modelMaterials.end() || material->second.is_null())
        {
            return Result::InvalidBinary;
        }
        auto source = std::array<double, 4>{};
        auto width = std::uint8_t{};
        const auto& input = parameter.input;
        const auto result = scope.kind == SpawnableScopeKind::Effect
            ? host.rootValue(input.sourceNodeId.data(), source.data(), width)
            : host.childValue(scope.containerId, scope.instanceId, input.sourceNodeId.data(), source.data(), width);
        if (result != Result::Ok)
        {
            return result;
        }
        if (static_cast<std::size_t>(input.sourceComponent) + input.width > width)
        {
            return Result::InvalidBinary;
        }
        auto lanes = std::array<double, 4>{};
        for (auto lane = std::size_t{}; lane < input.width; ++lane)
        {
            lanes[lane] = source[input.sourceComponent + lane];
            if (!std::isfinite(lanes[lane]))
            {
                return Result::NonFinite;
            }
        }
        material->second->set_shader_parameter(parameter.name, parameterValue(parameter.type, lanes));
    }
    return Result::Ok;
}

// #300: nothing sets a material value after the model is made (no wired input, no texture another node generates).
auto PackageRenderRenderer::hasConstantMaterials(const Draw& draw) -> bool
{
    return !draw.materials.empty() && draw.generatedTextures.empty() &&
        std::none_of(draw.parameters.begin(), draw.parameters.end(),
            [](const auto& parameter) { return parameter.texture.is_null() && parameter.input.connected; });
}

// Everything that makes two prepared models differ: the mesh, its materials as they are now, the values and the priority.
auto PackageRenderRenderer::modelKey(const godot::Ref<godot::Mesh>& mesh, const Draw& draw, int priority) -> godot::Array
{
    auto key = godot::Array{};
    key.append("model");
    key.append(priority);
    shared_materials::appendMeshState(key, mesh);
    auto slots = std::map<std::int32_t, godot::Ref<godot::Material>>(draw.materials.begin(), draw.materials.end());
    for (const auto& [slot, material] : slots)
    {
        key.append(slot);
        shared_materials::appendState(key, material);
    }
    for (const auto& parameter : draw.parameters)
    {
        key.append(parameter.slot);
        key.append(parameter.name);
        if (parameter.texture.is_valid()) key.append(shared_materials::id(parameter.texture));
        else key.append(parameterValue(parameter.type, parameter.input.defaults));
    }
    return key;
}

auto PackageRenderRenderer::prepareMaterials(const Draw& draw, RenderInstance& out,
    std::map<std::int32_t, godot::Ref<godot::Material>>& prepared) -> Result
{
    for (const auto& [slot, material] : draw.materials) {
        auto needsInstance = std::any_of(draw.parameters.begin(), draw.parameters.end(),
            [slot = slot](const auto& parameter) { return parameter.slot == slot; });
        if (!needsInstance) {
            prepared[slot] = material;
            continue;
        }
        auto instance = godot::Ref<godot::ShaderMaterial>(material->duplicate());
        if (instance.is_null()) {
            return Result::InvalidArgument;
        }
        prepared[slot] = instance;
        out.shaderMaterials.emplace(slot, instance);
    }
    for (const auto& parameter : draw.parameters) {
        if (parameter.texture.is_valid()) {
            out.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name, parameter.texture);
        }
    }
    return Result::Ok;
}

auto PackageRenderRenderer::applyMaterials(godot::Ref<godot::Mesh>& mesh, const Draw& draw,
    RenderInstance& out) -> Result
{
    if (draw.materials.empty()) {
        return Result::Ok;
    }
    auto prepared = std::map<std::int32_t, godot::Ref<godot::Material>>{};
    if (const auto result = prepareMaterials(draw, out, prepared); result != Result::Ok) return result;
    auto duplicate = godot::Ref<godot::Mesh>(mesh->duplicate());
    if (duplicate.is_null()) {
        return Result::InvalidArgument;
    }
    for (const auto& [slot, material] : prepared) {
        if (slot < 0 || slot >= duplicate->get_surface_count()) {
            return Result::InvalidArgument;
        }
        duplicate->surface_set_material(slot, material);
    }
    mesh = duplicate;
    return Result::Ok;
}

} // namespace liberafx::godot_adapter

namespace liberafx::godot_adapter {
auto PackageRenderRenderer::prepareModelMesh(const draw::Model& model, const MeshBindings& meshBindings,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    godot::Ref<godot::Mesh>& mesh, godot::Ref<godot::Material>& material, std::vector<GpuModelInput>& inputs) -> Result
{
    inputs.clear();
    // Read exactly like a CPU model renderer's model.
    auto draw = Draw{};
    const auto procedural = model.assetPath.empty();
    auto result = procedural ? readModelMaterials(model, 1, {}, textureBindings, materialBindings, nullptr, draw)
        : readModel(model, {}, meshBindings, textureBindings, materialBindings, nullptr, draw);
    if (result != Result::Ok) return result;
    auto prepared = godot::Ref<godot::Mesh>{};
    if (!procedural)
    {
        const auto found = meshBindings.find(draw.assetIdentity);
        if (found == meshBindings.end() || !found->second.is_valid()) return Result::InvalidArgument;
        prepared = found->second;
    }
    else if (draw.materials.empty()) return Result::InvalidBinary;
    const auto constant = hasConstantMaterials(draw); // #300
    const auto key = constant ? modelKey(prepared, draw, 0) : godot::Array{};
    if (constant)
    {
        if (procedural) material = godot::Ref<godot::Material>(shared_materials::find(key));
        else mesh = godot::Ref<godot::Mesh>(shared_materials::find(key));
        if (mesh.is_valid() || material.is_valid()) return Result::Ok;
    }
    auto materials = RenderInstance{};
    auto surface = std::map<std::int32_t, godot::Ref<godot::Material>>{};
    result = procedural ? prepareMaterials(draw, materials, surface) : applyMaterials(prepared, draw, materials);
    if (result != Result::Ok) return result;
    for (const auto& parameter : draw.parameters)
    {
        if (parameter.texture.is_valid()) continue;
        materials.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name,
            parameterValue(parameter.type, parameter.input.defaults));
        if (parameter.input.connected)
        {
            auto input = GpuModelInput{};
            input.slot = parameter.slot;
            input.name = parameter.name;
            input.type = parameter.type;
            input.source = parameter.input.sourceNodeId;
            input.component = parameter.input.sourceComponent;
            input.width = parameter.input.width;
            inputs.push_back(input);
        }
    }
    mesh = prepared;
    if (procedural) material = surface.at(0);
    // A material nobody copied is the user's own: it needs no entry.
    if (constant && !procedural) shared_materials::store(key, mesh);
    else if (constant && !materials.shaderMaterials.empty()) shared_materials::store(key, material);
    return Result::Ok;
}
}
