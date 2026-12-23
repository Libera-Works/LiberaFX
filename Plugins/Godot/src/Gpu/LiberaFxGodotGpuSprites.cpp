// GPU sprites through materials (docs/design/sprite-materials.md): the sprite material of an emitter
// (built-in default, Engine Material or procedural) and the recording of the sprite instance kernel,
// which writes the quad MultiMesh buffer and the material's channel data texture.
#include "../Renderer/LiberaFxGodotLodFadeMaterial.h"
#include "../Renderer/LiberaFxGodotSurface.h"
#include "LiberaFxGodotGpuDetail.h"

namespace liberafx::godot_adapter {
namespace gpu_runtime_detail {
using namespace godot;
using namespace gpu_detail;

namespace
{
// Built once per process; released by releaseSpriteShaders when the extension unloads.
std::array<Ref<Shader>, 2 * surface::kLbBlends> spriteProceduralShaders; // per blend; the second one reads LOD Fade (#285)
} // namespace

void releaseSpriteShaders()
{
    for (auto& shader : spriteProceduralShaders) shader.unref();
}

auto makeSpriteProceduralShader(surface::Blend blend, bool lodFade) -> Ref<Shader>
{
    auto& shader = spriteProceduralShaders[static_cast<std::size_t>(blend) * 2 + (lodFade ? 1 : 0)];
    if (shader.is_null())
    {
        shader.instantiate();
        shader->set_code(String("shader_type spatial;\n"
            "render_mode unshaded, cull_disabled, shadows_disabled") + surface::renderModes(blend) + ";\n" + surface::defines(blend) + sprites::includeText() +
            lod_fade_material::declaration(lodFade) + kLbParticleCustomSource + procedural_shader::kLbMaterial + R"(
uniform int libera_parts = 1;
// #168 with a Sort Mode: the slot each instance draws (gpu-sprite-instances DrawnSlots), 1024 instances per row.
uniform bool libera_sorted = false;
uniform sampler2D libera_slots : filter_nearest, repeat_disable;
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    // The particle slot of this quad instance (a composition draws parts quads per slot).
    int drawn = LiberaInstance(); // not "instance": a shading language keyword
    int slot = libera_sorted ? int(texelFetch(libera_slots, ivec2(drawn % 1024, drawn / 1024), 0).r + 0.5)
        : drawn / max(libera_parts, 1);
    ivec2 base = ivec2((slot % particle_state_columns) * particle_state_stride, slot / particle_state_columns);
    vec4 position_age = texelFetch(particle_state, base, 0);
    vec4 velocity_life = texelFetch(particle_state, base + ivec2(1, 0), 0);
    vec4 size_rotation = texelFetch(particle_state, base + ivec2(3, 0), 0);
    vec4 seed_alive = texelFetch(particle_state, base + ivec2(4, 0), 0);
    ParticleMaterialValues particle = ParticleMaterialValues(ParticleMaterialStandard(position_age.w, velocity_life.w, seed_alive.x),
        LiberaColor(), vec4(size_rotation.w, seed_alive.zw, 0.0), vec4(0), vec4(0), vec4(0), float(slot),
        libera_rect_current, libera_rect_next, libera_times, LiberaSceneView(SCREEN_UV, VERTEX, INV_PROJECTION_MATRIX), libera_lod_fade, LIBERA_SURFACE_ANGLE);
    vec4 texel = vec4(1.0);
    if (pixel_count > 0) { texel = EvaluatePixel(UV, particle); texel.rgb *= pixel_emission; }
    vec4 value = texel * LiberaColor();
    LIBERA_SURFACE(value.rgb, clamp(value.a, 0.0, 1.0))
}
)");
    }
    return shader;
}

auto makeSpriteMaterial(const Emitter& emitter) -> Ref<Material>
{
    if (emitter.spriteMaterial.kind != sprites::MaterialKind::Procedural) return sprites::makeMaterial(emitter.spriteMaterial, emitter.sort.viewLayer);
    auto material = Ref<ShaderMaterial>{};
    material.instantiate();
    material->set_shader(makeSpriteProceduralShader(surface::Blend::Alpha)); // the material's own blend once it is built (LiberaFxGodotGpu.cpp)
    material->set_shader_parameter("libera_parts", static_cast<int>(std::max(1u, spriteParts(emitter))));
    return material;
}

// GPU Sprite Renderer: the sprite Render Graph outputs become quad instances in the MultiMesh's GPU
// buffer (gpu-sprite-instances), then channels 4-19 are copied into the material's data texture.
auto recordSpriteInstances(RenderingDevice& device, const RID& shader, const RID& pipeline, const RID& channelShader,
    const RID& channelPipeline, Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    auto* server = RenderingServer::get_singleton();
    if (emitter.model || resourceOwner.multiMesh.is_null() || !server || !resourceOwner.spriteCustom.is_valid()) return true;
    const auto parts = spriteParts(emitter);
    const auto instances = emitter.capacity * parts;
    if (instances == 0) return true;
    if (!resourceOwner.modelUniforms.is_valid())
    {
        const auto buffer = server->multimesh_get_buffer_rd_rid(resourceOwner.multiMesh->get_rid());
        resourceOwner.modelParameters = device.uniform_buffer_create(kLbSpriteParameterBytes);
        if (!buffer.is_valid() || !resourceOwner.modelParameters.is_valid()) return false;
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, resourceOwner.drawParticles())); // #250
        bindings.append(storageUniform(1, resourceOwner.renderOutputs));
        bindings.append(storageUniform(2, resourceOwner.spriteTimeline));
        bindings.append(storageUniform(3, buffer));
        bindings.append(storageUniform(4, resourceOwner.spriteCustom));
        bindings.append(storageUniform(5, resourceOwner.drawOrder()));
        bindings.append(storageUniform(6, resourceOwner.particleSort.drawnSlots));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(7);
        parameters->add_id(resourceOwner.modelParameters);
        bindings.append(parameters);
        resourceOwner.modelUniforms = device.uniform_set_create(bindings, shader, 0);
        auto channelBindings = TypedArray<RDUniform>{};
        channelBindings.append(storageUniform(0, resourceOwner.spriteCustom));
        channelBindings.append(imageUniform(1, resourceOwner.spriteChannels));
        channelBindings.append(storageUniform(2, resourceOwner.particleSort.drawnSlots));
        channelBindings.append(imageUniform(3, resourceOwner.particleSort.slotImage));
        resourceOwner.spriteChannelUniforms = device.uniform_set_create(channelBindings, channelShader, 0);
        if (!resourceOwner.modelUniforms.is_valid() || !resourceOwner.spriteChannelUniforms.is_valid()) return false;
    }
    auto parameters = PackedByteArray{};
    if (parameters.resize(kLbSpriteParameterBytes) != OK) return false;
    parameters.fill(0);
    auto* data = parameters.ptrw();
    putWord(data, emitter.capacity);
    putWord(data + 4, emitter.renderStride);
    putWord(data + 8, emitter.particleResources().drawBase()); // #278 ParticleBase
    // Slots: position, right, up; MoreSlots: size, color; SpriteInfo: parts, frame blending, has a timeline.
    for (auto slot = 0u; slot < 3; ++slot) putWord(data + 16 + slot * 4, emitter.renderSlots[slot]);
    putWord(data + 32, emitter.renderSlots[3]);
    putWord(data + 36, emitter.renderSlots[4]);
    putWord(data + 48, std::max(1u, parts));
    putWord(data + 52, emitter.frameBlend ? 1u : 0u);
    putWord(data + 56, emitter.hasSpriteAnimation ? 1u : 0u);
    putWord(data + 60, resourceOwner.ordered() ? 1u : 0u); // SpriteInfo.w: sorted (#168)
    // Rows 0-2: effect world to host world; rows 3-5: the quad's own axes (its Z toward the viewer).
    const auto rows = anchoredRows(emitter); // relative to the sort anchor, where the node sits (sort-order.md)
    for (auto index = 0u; index < 12; ++index) putFloat(data + 64 + index * 4, rows[index]);
    for (auto row = 0u; row < 3; ++row) putFloat(data + 112 + (row * 4 + row) * 4, row == 2 ? sprites::quadNormalSign(rows.data()) : 1.0f);
    if (device.buffer_update(resourceOwner.modelParameters, 0, kLbSpriteParameterBytes, parameters) != OK) return false;
    auto push = PackedByteArray{};
    if (push.resize(16) != OK) return false;
    push.fill(0);
    putWord(push.ptrw(), instances);
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, resourceOwner.modelUniforms, 0);
    dispatchInstances(device, list, resourceOwner.live, kLbLiveInstanceGroups, (instances + 63) / 64);
    if (!resourceOwner.materialShared) // #300: a shared material has no channel texture of this draw
    {
        device.compute_list_add_barrier(list);
        device.compute_list_bind_compute_pipeline(list, channelPipeline);
        device.compute_list_bind_uniform_set(list, resourceOwner.spriteChannelUniforms, 0);
        device.compute_list_set_push_constant(list, push, 16);
        dispatchInstances(device, list, resourceOwner.live, kLbLiveChannelGroups, (instances * 4 + 63) / 64);
    }
    device.compute_list_end();
    return recordEmitterParameters(device, emitter) && recordLiveCommands(device, emitter);
}

} // namespace gpu_runtime_detail

namespace gpu_detail {

auto attachParameters(const EmitterConfig& emitter, bool reads, const godot::RID& instance)
    -> std::shared_ptr<material_parameters::Values>
{
    auto values = std::shared_ptr<material_parameters::Values>(
        material_parameters::make(reads, !emitter.model, emitter.materialParameters));
    if (!values) return values;
    values->reserve(emitter.capacity * (emitter.model ? 1u : std::max(1u, gpu_runtime_detail::spriteParts(emitter))));
    values->place(instance);
    return values;
}

auto recordEmitterParameters(godot::RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    if (!resources.parameters || !resources.parameters->range()) return true;
    auto draw = GpuParameterDraw{};
    draw.layout = resources.parameters->layout().get();
    draw.firstTexel = resources.parameters->range()->first();
    draw.capacity = emitter.capacity;
    draw.parts = emitter.model ? 1u : std::max(1u, gpu_runtime_detail::spriteParts(emitter));
    draw.outputStride = emitter.renderStride;
    draw.ordered = resources.ordered();
    draw.outputs = resources.renderOutputs;
    draw.order = resources.drawOrder();
    draw.channels = resources.spriteCustom;
    draw.live = &resources.live;
    draw.axes = worldAxes(emitter.effectToHost);
    return recordMaterialParameters(device, resources.parameterPass, draw);
}

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
