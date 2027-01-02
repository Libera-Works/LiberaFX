// GPU sprites through materials (docs/design/sprite-materials.md): the sprite material of an emitter
// (built-in default, Engine Material or procedural) and the recording of the sprite instance kernel,
// which writes the quad MultiMesh buffer and the material's channel data texture.
#include "../Renderer/LiberaFxGodotLodFadeMaterial.h"
#include "../Renderer/LiberaFxGodotSurface.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotRaster.h"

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
    LIBERA_SURFACE(value.rgb, value.a)
}
)");
    }
    return shader;
}

auto makeSpriteMaterial(const Emitter& emitter) -> Ref<Material>
{
    if (emitter.spriteMaterial.kind != sprites::MaterialKind::Procedural) return sprites::makeMaterial(emitter.spriteMaterial);
    auto material = Ref<ShaderMaterial>{};
    material.instantiate();
    material->set_shader(makeSpriteProceduralShader(surface::Blend::Alpha)); // the material's own blend once it is built (LiberaFxGodotGpu.cpp)
    material->set_shader_parameter("libera_parts", static_cast<int>(std::max(1u, spriteParts(emitter))));
    return material;
}

// GPU Sprite Renderer: the sprite Render Graph outputs become quad instances in the MultiMesh's GPU
// buffer (gpu-sprite-instances), then channels 4-19 are copied into the material's data texture.
auto recordSpriteInstances(RenderingDevice& device, const GpuWorkPrograms& programs, const RID& channelShader, const RID& channelPipeline,
    Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    auto* server = RenderingServer::get_singleton();
    if (emitter.model || resourceOwner.multiMesh.is_null() || !server || !resourceOwner.spriteCustom.is_valid()) return true;
    const auto parts = spriteParts(emitter);
    const auto instances = emitter.capacity * parts;
    if (instances == 0) return true;
    if (!resourceOwner.materialShared && !resourceOwner.spriteChannelUniforms.is_valid())
    {
        auto channelBindings = TypedArray<RDUniform>{};
        channelBindings.append(storageUniform(0, resourceOwner.spriteCustom));
        channelBindings.append(imageUniform(1, resourceOwner.spriteChannels));
        channelBindings.append(storageUniform(2, resourceOwner.particleSort.drawnSlots));
        channelBindings.append(imageUniform(3, resourceOwner.particleSort.slotImage));
        resourceOwner.spriteChannelUniforms = raster::uniformSet(device, channelBindings, channelShader);
        if (!resourceOwner.spriteChannelUniforms.is_valid()) return false;
    }
    auto input = instancesInput(emitter);
    const auto slot = [&](std::size_t index) { return static_cast<std::int32_t>(emitter.renderSlots[index]); };
    input.position = slot(0);
    input.right = slot(1);
    input.up = slot(2);
    input.size = slot(3);
    input.color = slot(4);
    input.parts = parts;
    input.frameBlend = emitter.frameBlend ? 1u : 0u;
    input.animation = emitter.hasSpriteAnimation ? 1u : 0u;
    spriteInstanceRows(input, anchoredRows(emitter).data()); // relative to the sort anchor, where the node sits (sort-order.md)
    auto buffers = instanceBuffers(resourceOwner, server->multimesh_get_buffer_rd_rid(resourceOwner.multiMesh->get_rid()));
    buffers.timeline = resourceOwner.spriteTimeline;
    buffers.channels = resourceOwner.spriteCustom;
    buffers.drawnSlots = resourceOwner.particleSort.drawnSlots;
    buffers.room = instances;
    auto push = PackedByteArray{};
    if (push.resize(16) != OK) return false;
    push.fill(0);
    putWord(push.ptrw(), instances);
    auto list = std::int64_t{-1};
    if (!recordInstances(device, programs, gpu_work::Module::SpriteInstances, input, buffers, resourceOwner.instanceWork, &list)) return false;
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
