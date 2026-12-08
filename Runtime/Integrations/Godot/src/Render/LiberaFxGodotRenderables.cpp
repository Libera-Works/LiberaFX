// Direct RenderingServer instances of draws and CPU particle batches, and their materials.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxParticleSprite.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotCoordinates.h"
#include "LiberaProceduralMaterialShader.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/procedural/LbParticleMaterial.h"
#include "liberafx/LbSceneBindings.h"
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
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
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter {


using render_detail::makeWhiteTexture;
using render_detail::readAnimation;
using render_detail::readArray;
using render_detail::readInteger;
using render_detail::readNumber;
using render_detail::readString;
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
        auto texture = gpu_ ? gpu_->outputTexture(binding.producerNodeId, container, instance, binding.outputId)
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
                draw.ribbonTexture, out.ribbon, error, hostMaterial))
        {
            godot::UtilityFunctions::push_error(error.is_empty()
                ? godot::String("Ribbon scope is unavailable.") : error);
            return Result::InvalidArgument;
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
    if (draw.sprite) {
        auto texture = textureBindings_.find(draw.assetIdentity);
        if (mainTexture.is_null() && (texture == textureBindings_.end() || !texture->second.is_valid())) {
            return Result::InvalidArgument;
        }
        auto quad = godot::Ref<godot::QuadMesh>{};
        quad.instantiate();
        quad->set_size(godot::Vector2(1, 1));
        auto material = godot::Ref<godot::StandardMaterial3D>{};
        material.instantiate();
        material->set_texture(godot::BaseMaterial3D::TEXTURE_ALBEDO,
            mainTexture.is_valid() ? mainTexture : texture->second);
        material->set_shading_mode(godot::BaseMaterial3D::SHADING_MODE_UNSHADED);
        material->set_transparency(godot::BaseMaterial3D::TRANSPARENCY_ALPHA);
        material->set_cull_mode(godot::BaseMaterial3D::CULL_DISABLED);
        material->set_billboard_mode(draw.billboard
            ? godot::BaseMaterial3D::BILLBOARD_ENABLED
            : godot::BaseMaterial3D::BILLBOARD_DISABLED);
        if (draw.animation.version == 2) {
            material->set_render_priority(draw.animation.drawOrder);
        }
        quad->set_material(material);
        out.quad = quad;
        out.material = material;
        out.mesh = quad;
    } else {
        auto mesh = meshBindings_.find(draw.assetIdentity);
        if (mesh == meshBindings_.end() || !mesh->second.is_valid()) {
            return Result::InvalidArgument;
        }
        out.mesh = mesh->second;
        out.modelBatchCandidate = draw.materials.empty() && draw.parameters.empty();
        auto result = applyMaterials(out.mesh, draw, out);
        if (result != Result::Ok) {
            return result;
        }
    }
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || out.mesh.is_null()) {
        return Result::InvalidArgument;
    }
    out.instance = OwnedRenderingRid(server->instance_create());
    if (!out.instance.isValid()) {
        return Result::InsufficientWork;
    }
    server->instance_set_base(out.instance.get(), out.mesh->get_rid());
    auto world = parent.get_world_3d();
    server->instance_set_scenario(out.instance.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(out.instance.get(), parent.get_global_transform());
    server->instance_set_visible(out.instance.get(), false);
    return Result::Ok;
}

auto PackageRenderRenderer::makeCpuRenderable(godot::Node3D& parent,
    const CpuParticleDraw& draw, CpuParticleRenderInstance& out) -> Result
{
    if (draw.model) return makeCpuModelRenderable(parent, draw, out);
    auto quad = godot::Ref<godot::QuadMesh>{};
    quad.instantiate();
    quad->set_size(godot::Vector2(1, 1));
    auto material = godot::Ref<godot::StandardMaterial3D>{};
    material.instantiate();
    material->set_texture(godot::BaseMaterial3D::TEXTURE_ALBEDO, draw.texture);
    material->set_shading_mode(godot::BaseMaterial3D::SHADING_MODE_UNSHADED);
    material->set_transparency(godot::BaseMaterial3D::TRANSPARENCY_ALPHA);
    material->set_blend_mode(draw.additive
        ? godot::BaseMaterial3D::BLEND_MODE_ADD
        : godot::BaseMaterial3D::BLEND_MODE_MIX);
    material->set_flag(godot::BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    material->set_cull_mode(godot::BaseMaterial3D::CULL_DISABLED);
    // No engine billboard: each instance transform carries its Render Graph corners
    // (center, right x width, up x height) in the instance's local space.
    quad->set_material(material);
    if (draw.hasSpriteAnimation)
    {
        auto shader = godot::Ref<godot::Shader>{};
        shader.instantiate();
        shader->set_code(
            godot::String(
                "shader_type spatial; render_mode unshaded,cull_disabled,depth_draw_never,") +
            (draw.additive ? "blend_add;" : "blend_mix;") +
            "uniform sampler2D particle_texture : source_color,filter_linear,repeat_disable;"
            "void vertex(){UV=INSTANCE_CUSTOM.xy+UV*INSTANCE_CUSTOM.zw;}"
            "void fragment(){vec4 tint=texture(particle_texture,UV)*COLOR;ALBEDO=tint.rgb;ALPHA=tint.a;}");
        out.spriteMaterial.instantiate();
        out.spriteMaterial->set_shader(shader);
        out.spriteMaterial->set_shader_parameter("particle_texture", draw.texture);
        quad->set_material(out.spriteMaterial);
    }
    if (draw.customMaterial.is_valid())
    {
        quad->set_material(draw.customMaterial);
    }
    if (!draw.proceduralMaterial.empty())
    {
        auto shader = godot::Ref<godot::Shader>{}; shader.instantiate();
        auto vertex = godot::String(draw.hasSpriteAnimation
            ? "void vertex(){particle_index=INSTANCE_ID;UV=INSTANCE_CUSTOM.xy+UV*INSTANCE_CUSTOM.zw;}"
            : "void vertex(){particle_index=INSTANCE_ID;}");
        shader->set_code(godot::String("shader_type spatial;render_mode unshaded,cull_disabled,depth_draw_never,") +
            (draw.additive ? "blend_add;" : "blend_mix;") +
            procedural_shader::material +
            "uniform sampler2D particle_material_values : filter_nearest,repeat_disable;varying flat int particle_index;uniform int particle_source_count=1;"
            "vec4 particle_value(int block){return texelFetch(particle_material_values,ivec2((particle_index%256)*6+block,particle_index/256),0);}" + vertex +
            "void fragment(){ParticleMaterialValues p=ParticleMaterialValues(particle_value(0),particle_value(1),particle_value(2),particle_value(3),particle_value(4),particle_value(5),float(particle_index%particle_source_count));"
            "vec4 value=EvaluatePixel(UV,p)*COLOR;ALBEDO=value.rgb*pixel_emission;ALPHA=value.a;}");
        out.spriteMaterial.instantiate(); out.spriteMaterial->set_shader(shader);
        quad->set_material(out.spriteMaterial);
    }
    out.instanceStride = draw.hasSpriteAnimation ? 20 : 16;
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok) {
        return Result::InvalidBinary;
    }
    out.renderEvaluator = std::move(evaluator);
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || quad.is_null()) {
        return Result::InvalidArgument;
    }
    out.quad = quad;
    out.material = material;
    out.multiMesh = OwnedRenderingRid(server->multimesh_create());
    if (!out.multiMesh.isValid()) {
        return Result::InsufficientWork;
    }
    server->multimesh_allocate_data(out.multiMesh.get(), 1, godot::RenderingServer::MULTIMESH_TRANSFORM_3D, true,
                                    draw.hasSpriteAnimation);
    server->multimesh_set_mesh(out.multiMesh.get(), quad->get_rid());
    server->multimesh_set_visible_instances(out.multiMesh.get(), 0);
    out.instance = OwnedRenderingRid(server->instance_create());
    if (!out.instance.isValid()) {
        return Result::InsufficientWork;
    }
    server->instance_set_base(out.instance.get(), out.multiMesh.get());
    auto world = parent.get_world_3d();
    server->instance_set_scenario(out.instance.get(),
        world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(out.instance.get(), parent.get_global_transform());
    server->instance_geometry_set_cast_shadows_setting(out.instance.get(),
        godot::RenderingServer::SHADOW_CASTING_SETTING_OFF);
    server->instance_set_visible(out.instance.get(), false);
    out.buffer.resize(out.instanceStride);
    if (out.buffer.size() != static_cast<std::int64_t>(out.instanceStride)) {
        return Result::InsufficientWork;
    }
    out.capacity = 1;
    return Result::Ok;
}

// A CPU model renderer: one MultiMesh of the bound model (with its material overrides and
// authored parameters); each instance is a particle placed and coloured by the Render Graph.
auto PackageRenderRenderer::makeCpuModelRenderable(godot::Node3D& parent,
    const CpuParticleDraw& draw, CpuParticleRenderInstance& out) -> Result
{
    auto found = meshBindings_.find(draw.modelDraw.assetIdentity);
    if (found == meshBindings_.end() || !found->second.is_valid()) {
        return Result::InvalidArgument;
    }
    auto mesh = found->second;
    auto materials = RenderInstance{};
    auto result = applyMaterials(mesh, draw.modelDraw, materials);
    if (result != Result::Ok) return result;
    for (const auto& parameter : draw.modelDraw.parameters) {
        if (parameter.texture.is_valid()) continue;
        const auto& lanes = parameter.input.defaults;
        const auto value = parameter.type == godot::Variant::FLOAT ? godot::Variant(lanes[0])
            : parameter.type == godot::Variant::COLOR ? godot::Variant(godot::Color(lanes[0], lanes[1], lanes[2], lanes[3]))
            : godot::Variant(godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]));
        materials.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name, value);
    }
    out.modelMesh = mesh;
    out.modelRadius = static_cast<double>(mesh->get_aabb().get_size().length() * 0.5f +
        mesh->get_aabb().get_center().length());
    out.instanceStride = 16;
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok) {
        return Result::InvalidBinary;
    }
    out.renderEvaluator = std::move(evaluator);
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return Result::InvalidArgument;
    out.multiMesh = OwnedRenderingRid(server->multimesh_create());
    if (!out.multiMesh.isValid()) return Result::InsufficientWork;
    // The Render Graph color is the instance's custom data (INSTANCE_CUSTOM), for materials to use.
    server->multimesh_allocate_data(out.multiMesh.get(), 1, godot::RenderingServer::MULTIMESH_TRANSFORM_3D, false, true);
    server->multimesh_set_mesh(out.multiMesh.get(), mesh->get_rid());
    server->multimesh_set_visible_instances(out.multiMesh.get(), 0);
    out.instance = OwnedRenderingRid(server->instance_create());
    if (!out.instance.isValid()) return Result::InsufficientWork;
    server->instance_set_base(out.instance.get(), out.multiMesh.get());
    auto world = parent.get_world_3d();
    server->instance_set_scenario(out.instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
    server->instance_set_transform(out.instance.get(), parent.get_global_transform());
    server->instance_set_visible(out.instance.get(), false);
    out.buffer.resize(out.instanceStride);
    if (out.buffer.size() != static_cast<std::int64_t>(out.instanceStride)) return Result::InsufficientWork;
    out.capacity = 1;
    return Result::Ok;
}

auto PackageRenderRenderer::applyMaterials(godot::Ref<godot::Mesh>& mesh, const Draw& draw,
    RenderInstance& out) -> Result
{
    if (draw.materials.empty()) {
        return Result::Ok;
    }
    auto duplicate = godot::Ref<godot::Mesh>(mesh->duplicate());
    if (duplicate.is_null()) {
        return Result::InvalidArgument;
    }
    for (const auto& [slot, material] : draw.materials) {
        if (slot < 0 || slot >= duplicate->get_surface_count()) {
            return Result::InvalidArgument;
        }
        auto needsInstance = std::any_of(draw.parameters.begin(), draw.parameters.end(),
            [slot](const auto& parameter) { return parameter.slot == slot; });
        if (!needsInstance) {
            duplicate->surface_set_material(slot, material);
            continue;
        }
        auto instance = godot::Ref<godot::ShaderMaterial>(material->duplicate());
        if (instance.is_null()) {
            return Result::InvalidArgument;
        }
        duplicate->surface_set_material(slot, instance);
        out.shaderMaterials.emplace(slot, instance);
    }
    for (const auto& parameter : draw.parameters) {
        if (parameter.texture.is_valid()) {
            out.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name, parameter.texture);
        }
    }
    mesh = duplicate;
    return Result::Ok;
}

auto PackageRenderRenderer::updateMaterials(SpawnableHost& host, const Draw& draw,
    const RenderInstance& renderable, const VisualScope* child) const -> Result
{
    for (const auto& parameter : draw.parameters) {
        if (parameter.texture.is_valid()) {
            continue;
        }
        auto value = std::array<double, 4>{};
        auto result = updateInput(host, parameter.input, child, value);
        if (result != Result::Ok) {
            return result;
        }
        auto formatted = godot::Variant{};
        if (parameter.type == godot::Variant::FLOAT) {
            if (std::abs(value[0]) > std::numeric_limits<float>::max()) {
                return Result::NonFinite;
            }
            formatted = value[0];
        } else if (parameter.type == godot::Variant::COLOR) {
            if (std::any_of(value.begin(), value.end(), [](auto lane) {
                return std::abs(lane) > std::numeric_limits<float>::max();
            })) {
                return Result::NonFinite;
            }
            formatted = godot::Color(static_cast<float>(value[0]), static_cast<float>(value[1]),
                static_cast<float>(value[2]), static_cast<float>(value[3]));
        } else {
            auto vector = godot::Vector4{};
            if (!toReal(value[0], vector.x) || !toReal(value[1], vector.y) ||
                !toReal(value[2], vector.z) || !toReal(value[3], vector.w)) {
                return Result::NonFinite;
            }
            formatted = vector;
        }
        renderable.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name, formatted);
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter

namespace liberafx::godot_adapter {
auto PackageRenderRenderer::prepareModelMesh(const godot::Dictionary& model, const MeshBindings& meshBindings,
    const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
    godot::Ref<godot::Mesh>& mesh) -> Result
{
    // Read the node exactly like a model draw of a render configuration.
    auto config = godot::Dictionary{};
    config["type"] = "render_config";
    auto nodes = godot::Array{};
    nodes.push_back(model);
    config["nodes"] = nodes;
    const auto text = godot::JSON::stringify(config).utf8();
    const auto bytes = std::vector<std::uint8_t>(reinterpret_cast<const std::uint8_t*>(text.get_data()),
        reinterpret_cast<const std::uint8_t*>(text.get_data()) + text.length());
    auto draws = std::vector<Draw>{};
    auto result = readDraws(bytes, meshBindings, textureBindings, materialBindings, draws, nullptr, nullptr);
    if (result != Result::Ok) return result;
    if (draws.size() != 1 || draws[0].sprite || draws[0].ribbon) return Result::InvalidBinary;
    const auto& draw = draws[0];
    auto found = meshBindings.find(draw.assetIdentity);
    if (found == meshBindings.end() || !found->second.is_valid()) return Result::InvalidArgument;
    auto prepared = found->second;
    auto materials = RenderInstance{};
    result = applyMaterials(prepared, draw, materials);
    if (result != Result::Ok) return result;
    for (const auto& parameter : draw.parameters)
    {
        if (parameter.texture.is_valid()) continue;
        const auto& lanes = parameter.input.defaults;
        const auto value = parameter.type == godot::Variant::FLOAT ? godot::Variant(lanes[0])
            : parameter.type == godot::Variant::COLOR ? godot::Variant(godot::Color(lanes[0], lanes[1], lanes[2], lanes[3]))
            : godot::Variant(godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]));
        materials.shaderMaterials.at(parameter.slot)->set_shader_parameter(parameter.name, value);
    }
    mesh = prepared;
    return Result::Ok;
}
}
