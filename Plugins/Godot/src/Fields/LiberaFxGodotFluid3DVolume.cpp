#include "LiberaFxGodotFluid3DVolume.h"
#include "../Gpu/LiberaFxGodotColourTarget.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "LiberaFluid3DVolumeLitShader.h"
#include "LiberaFluid3DVolumeShader.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <algorithm>
#include <cstring>
#include <vector>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;

// Module constants (std140): DomainToHost, ViewProjection, then seven vectors, and five more for the lit draw.
constexpr auto constantBytes = 64u * 2 + 16u * 7;
constexpr auto litConstantBytes = constantBytes + 16u * 5;

std::mutex registryMutex;
std::vector<std::weak_ptr<VolumeDraw>>& registry()
{
    static std::vector<std::weak_ptr<VolumeDraw>> volumes;
    return volumes;
}

RenderingDevice* device()
{
    auto* server = RenderingServer::get_singleton();
    return server ? server->get_rendering_device() : nullptr;
}

void putMatrix(std::uint8_t* target, const float* columns)
{
    std::memcpy(target, columns, 64);
}

void transformColumns(const Transform3D& t, float* columns)
{
    for (auto column = 0; column < 3; ++column)
    {
        const auto axis = t.basis.get_column(column);
        columns[column * 4 + 0] = float(axis.x);
        columns[column * 4 + 1] = float(axis.y);
        columns[column * 4 + 2] = float(axis.z);
        columns[column * 4 + 3] = 0;
    }
    columns[12] = float(t.origin.x);
    columns[13] = float(t.origin.y);
    columns[14] = float(t.origin.z);
    columns[15] = 1;
}

auto compile(RenderingDevice& rd, bool lit) -> RID
{
    namespace shaders = liberafx::gpu::shaders;
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_VERTEX, String::utf8(lit ? shaders::kLbFluid3DVolumeLitVolumeVertex : shaders::kLbFluid3DVolumeVolumeVertex));
    source->set_stage_source(RenderingDevice::SHADER_STAGE_FRAGMENT, String::utf8(lit ? shaders::kLbFluid3DVolumeLitVolumeFragment : shaders::kLbFluid3DVolumeVolumeFragment));
    const auto spirv = liberafx::godot_adapter::cachedSpirv(rd, source);
    if (spirv.is_null()) return RID{};
    for (const auto stage : {RenderingDevice::SHADER_STAGE_VERTEX, RenderingDevice::SHADER_STAGE_FRAGMENT})
    {
        const auto message = spirv->get_stage_compile_error(stage);
        if (!message.is_empty())
        {
            ERR_PRINT("LiberaFX Fluid 3D volume shader: " + message);
            return RID{};
        }
    }
    return rd.shader_create_from_spirv(spirv, "LiberaFX Fluid 3D volume");
}

auto pipeline(RenderingDevice& rd, const RID& shader, std::int64_t format, float light) -> RID
{
    auto raster = Ref<RDPipelineRasterizationState>{};
    raster.instantiate();
    raster->set_cull_mode(RenderingDevice::POLYGON_CULL_DISABLED);
    auto multisample = Ref<RDPipelineMultisampleState>{};
    multisample.instantiate();
    auto depth = Ref<RDPipelineDepthStencilState>{};
    depth.instantiate();
    depth->set_enable_depth_test(false);
    depth->set_enable_depth_write(false);
    // Premultiplied: colour + destination × (1 - alpha).
    auto attachment = Ref<RDPipelineColorBlendStateAttachment>{};
    attachment.instantiate();
    attachment->set_enable_blend(true);
    attachment->set_src_color_blend_factor(RenderingDevice::BLEND_FACTOR_CONSTANT_COLOR);
    attachment->set_dst_color_blend_factor(RenderingDevice::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    attachment->set_color_blend_op(RenderingDevice::BLEND_OP_ADD);
    attachment->set_src_alpha_blend_factor(RenderingDevice::BLEND_FACTOR_ONE);
    attachment->set_dst_alpha_blend_factor(RenderingDevice::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    attachment->set_alpha_blend_op(RenderingDevice::BLEND_OP_ADD);
    auto blend = Ref<RDPipelineColorBlendState>{};
    blend.instantiate();
    blend->set_blend_constant(Color(light, light, light, 1));
    auto attachments = TypedArray<RDPipelineColorBlendStateAttachment>{};
    attachments.append(attachment);
    blend->set_attachments(attachments);
    return rd.render_pipeline_create(shader, format, RenderingDevice::INVALID_FORMAT_ID, RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,
        raster, multisample, depth, blend);
}
} // namespace

auto drawsVolumes() -> bool
{
    std::lock_guard<std::mutex> lock(registryMutex);
    return !registry().empty();
}

void registerVolume(const std::shared_ptr<VolumeDraw>& volume)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    auto& volumes = registry();
    volumes.erase(std::remove_if(volumes.begin(), volumes.end(), [](const auto& item) { return item.expired(); }), volumes.end());
    volumes.push_back(volume);
}

void unregisterVolume(const std::shared_ptr<VolumeDraw>& volume)
{
    std::lock_guard<std::mutex> lock(registryMutex);
    auto& volumes = registry();
    volumes.erase(std::remove_if(volumes.begin(), volumes.end(), [&](const auto& item) {
        const auto locked = item.lock();
        return !locked || locked == volume;
    }), volumes.end());
}

void ensureVolumeDrawing(Viewport* viewport)
{
    auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
    if (!camera) return;
    auto compositor = camera->get_compositor();
    if (compositor.is_null())
    {
        compositor.instantiate();
        camera->set_compositor(compositor);
    }
    auto effects = compositor->get_compositor_effects();
    for (auto index = std::int64_t{}; index < effects.size(); ++index)
        if (Object::cast_to<LiberaFluid3DVolumeEffect>(effects[index].operator Object*())) return;
    auto effect = Ref<LiberaFluid3DVolumeEffect>{};
    effect.instantiate();
    effects.append(effect);
    compositor->set_compositor_effects(effects);
}

void registerVolumeClasses()
{
    ClassDB::register_class<LiberaFluid3DVolumeEffect>();
}

LiberaFluid3DVolumeEffect::LiberaFluid3DVolumeEffect()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
}

LiberaFluid3DVolumeEffect::~LiberaFluid3DVolumeEffect()
{
    if (auto* rd = device())
    {
        for (auto* program : {&plain_, &lit_})
        {
            for (auto& [format, rid] : program->pipelines) if (rid.is_valid()) rd->free_rid(rid);
            if (program->shader.is_valid()) rd->free_rid(program->shader);
        }
        for (auto* rid : {&framebuffer_, &constants_, &sampler_, &blackVolume_}) if (rid->is_valid()) rd->free_rid(*rid);
    }
}

void LiberaFluid3DVolumeEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = device();
    if (type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT || !rd || !data) return;
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) return;
    auto volumes = std::vector<std::shared_ptr<VolumeDraw>>{};
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        for (const auto& item : registry()) if (auto locked = item.lock()) volumes.push_back(locked);
    }
    if (volumes.empty()) return;
    const auto color = buffers->get_color_texture(false);
    if (!color.is_valid()) return;
    if (target_ != color || !framebuffer_.is_valid() || !rd->framebuffer_is_valid(framebuffer_))
    {
        if (framebuffer_.is_valid() && rd->framebuffer_is_valid(framebuffer_)) rd->free_rid(framebuffer_);
        auto textures = TypedArray<RID>{};
        textures.append(color);
        framebuffer_ = rd->framebuffer_create(textures);
        target_ = color;
        if (!framebuffer_.is_valid()) return;
    }
    const auto format = rd->framebuffer_get_format(framebuffer_);
    const auto pipelineOf = [&](Program& program, bool lit) -> RID {
        if (!program.shader.is_valid()) program.shader = compile(*rd, lit);
        if (!program.shader.is_valid()) return RID{};
        auto& rid = program.pipelines[format];
        if (!rid.is_valid()) rid = pipeline(*rd, program.shader, format, colourTargetLight(*rd, color));
        return rid;
    };
    if (!constants_.is_valid())
    {
        constants_ = rd->uniform_buffer_create(litConstantBytes);
        if (!constants_.is_valid()) return;
    }
    if (!sampler_.is_valid())
    {
        // Hardware trilinear, clamped: the shader keeps uvw inside the outer cell centres.
        auto state = Ref<RDSamplerState>{};
        state.instantiate();
        state->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
        state->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
        state->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
        state->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
        state->set_repeat_w(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
        sampler_ = rd->sampler_create(state);
        if (!sampler_.is_valid()) return;
    }
    if (!blackVolume_.is_valid())
    {
        // The Heat stand-in of an asset source without one.
        auto format = Ref<RDTextureFormat>{};
        format.instantiate();
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_3D);
        format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
        format->set_width(1);
        format->set_height(1);
        format->set_depth(1);
        format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
        auto zero = PackedByteArray{};
        zero.resize(8);
        zero.fill(0);
        auto layers = TypedArray<PackedByteArray>{};
        layers.append(zero);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        blackVolume_ = rd->texture_create(format, view, layers);
        if (!blackVolume_.is_valid()) return;
    }
    // World to clip: the render projection (already Vulkan-corrected: y down, reversed [0, 1] depth) after the view.
    const auto projection = scene->get_cam_projection();
    const auto view = scene->get_cam_transform().affine_inverse();
    float viewColumns[16];
    transformColumns(view, viewColumns);
    float viewProjection[16];
    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 4; ++row)
        {
            auto sum = 0.0f;
            for (auto k = 0; k < 4; ++k) sum += float(projection.columns[k][row]) * viewColumns[column * 4 + k];
            viewProjection[column * 4 + row] = sum;
        }
    // Perspective: the camera's position (w 1). Orthographic: the direction toward the viewer, the camera's +Z (w 0).
    const auto orthographic = projection.columns[2][3] == 0;
    const auto camera = scene->get_cam_transform();
    const auto size = buffers->get_internal_size();
    for (const auto& volume : volumes)
    {
        auto domainToWorld = Transform3D{};
        const auto& source = volume->source;
        auto light = VolumeDraw::Lit{};
        if (!volume->read(domainToWorld, light) || !source.fields.is_valid() || source.width == 0 || source.height == 0 || source.depth == 0) continue;
        if (std::abs(domainToWorld.basis.determinant()) < 1e-12) continue;
        const auto lit = source.light.is_valid();
        auto& program = lit ? lit_ : plain_;
        const auto pipelineRid = pipelineOf(program, lit);
        if (!pipelineRid.is_valid()) continue;
        const auto byteCount = lit ? litConstantBytes : constantBytes;
        const auto& s = volume->settings;
        auto bytes = PackedByteArray{};
        bytes.resize(byteCount);
        bytes.fill(0);
        float columns[16];
        transformColumns(domainToWorld, columns);
        putMatrix(bytes.ptrw(), columns);
        putMatrix(bytes.ptrw() + 64, viewProjection);
        const auto worldToDomain = domainToWorld.affine_inverse();
        const auto local = orthographic ? worldToDomain.basis.xform(camera.basis.get_column(2)) : worldToDomain.xform(camera.origin);
        const float vectors[7][4] = {
            {0, 0, 0, 0},
            {float(local.x), float(local.y), float(local.z), orthographic ? 0.0f : 1.0f},
            {float(source.width), float(source.height), float(source.depth), float(s.marchSteps)},
            {s.domainWidth, s.domainHeight, s.domainDepth, s.absorption},
            {s.colorR, s.colorG, s.colorB, s.colorA},
            {float(s.model), std::max(s.sourceTemperature, 1.e-3f), s.emission, s.foam},
            {0.35f, 1.0f, 0.25f, 0}};
        std::memcpy(bytes.ptrw() + 128, vectors, sizeof(vectors));
        if (lit) std::memcpy(bytes.ptrw() + constantBytes, light.data(), sizeof(light));
        if (rd->buffer_update(constants_, 0, byteCount, bytes) != OK) continue;
        // Bindings: 0 Fields, 1 Heat, 2 LightGrid when lit (sampler3D), then the constants.
        const auto textures = lit ? 3 : 2;
        auto bindings = TypedArray<RDUniform>{};
        for (auto binding = 0; binding < textures; ++binding)
        {
            auto texture = Ref<RDUniform>{};
            texture.instantiate();
            texture->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
            texture->set_binding(binding);
            texture->add_id(sampler_);
            texture->add_id(binding == 0 ? source.fields : binding == 2 ? source.light : source.heat.is_valid() ? source.heat : blackVolume_);
            bindings.append(texture);
        }
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(textures);
        parameters->add_id(constants_);
        bindings.append(parameters);
        const auto set = rd->uniform_set_create(bindings, program.shader, 0);
        if (!set.is_valid()) continue;
        const auto list = rd->draw_list_begin(framebuffer_, 0, PackedColorArray(), 1.0, 0, Rect2(0, 0, size.x, size.y));
        rd->draw_list_bind_render_pipeline(list, pipelineRid);
        rd->draw_list_bind_uniform_set(list, set, 0);
        rd->draw_list_draw(list, false, 1, 36); // 6 faces × 2 triangles
        rd->draw_list_end();
        rd->free_rid(set);
    }
}

} // namespace liberafx::godot_adapter::fluid3d
