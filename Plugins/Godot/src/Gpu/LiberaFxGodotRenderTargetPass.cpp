// Render targets in Godot (#131): slot textures and the RenderTargetSprite draws of one view.
#include "LiberaFxGodotRenderTargetPass.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "Shaders/LiberaRenderTargetSprite.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::render_targets {

namespace {
using namespace godot;

// The module's constants as a std140 uniform buffer: ViewProjection, Origin, Info, ProgramInfo, Options, DepthMap.
constexpr auto constantBytes = 64u + 16u * 5;

auto uniform(RenderingDevice::UniformType type, int binding, const RID& a, const RID& b = RID{}) -> Ref<RDUniform>
{
    auto value = Ref<RDUniform>{};
    value.instantiate();
    value->set_uniform_type(type);
    value->set_binding(binding);
    value->add_id(a);
    if (b.is_valid()) value->add_id(b);
    return value;
}

void freeRid(RenderingDevice& rd, RID& rid)
{
    if (rid.is_valid()) rd.free_rid(rid);
    rid = RID{};
}

auto viewSize(const Vector2i& internal, float scale) -> Vector2i
{
    scale = std::clamp(scale, 0.0625f, 1.0f);
    return Vector2i(std::max(int(std::ceil(internal.x * scale)), 1), std::max(int(std::ceil(internal.y * scale)), 1));
}

auto dataFormat(Format format) -> RenderingDevice::DataFormat
{
    switch (format)
    {
    case Format::RGBA16F: return RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT;
    case Format::RGBA8: return RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM;
    default: return RenderingDevice::DATA_FORMAT_R16G16_SFLOAT;
    }
}

// A RenderingServer texture as the RenderingDevice texture it draws with (render thread), else the fallback.
auto resolve(const RID& texture, const RID& fallback) -> RID
{
    auto* server = RenderingServer::get_singleton();
    const auto rd = texture.is_valid() && server ? server->texture_get_rd_texture(texture) : RID{};
    return rd.is_valid() ? rd : fallback;
}

void putWords(std::uint8_t* target, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d)
{
    const std::uint32_t words[4] = {a, b, c, d};
    std::memcpy(target, words, 16);
}

void putFloats(std::uint8_t* target, float a, float b, float c, float d)
{
    const float values[4] = {a, b, c, d};
    std::memcpy(target, values, 16);
}

} // namespace

auto slotBlendState(std::int8_t blend) -> Ref<RDPipelineColorBlendState>
{
    auto attachment = Ref<RDPipelineColorBlendStateAttachment>{};
    attachment.instantiate();
    attachment->set_enable_blend(true);
    auto factors = [&](RenderingDevice::BlendFactor srcColor, RenderingDevice::BlendFactor dstColor,
        RenderingDevice::BlendFactor srcAlpha, RenderingDevice::BlendFactor dstAlpha, RenderingDevice::BlendOperation op)
    {
        attachment->set_src_color_blend_factor(srcColor);
        attachment->set_dst_color_blend_factor(dstColor);
        attachment->set_src_alpha_blend_factor(srcAlpha);
        attachment->set_dst_alpha_blend_factor(dstAlpha);
        attachment->set_color_blend_op(op);
        attachment->set_alpha_blend_op(op);
    };
    switch (blend)
    {
    case 1: // Max
        factors(RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_FACTOR_ONE,
            RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_OP_MAXIMUM);
        break;
    case 2: // Alpha
        factors(RenderingDevice::BLEND_FACTOR_SRC_ALPHA, RenderingDevice::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, RenderingDevice::BLEND_OP_ADD);
        break;
    case 3: // Multiply: destination × source (a fade quad drawn first, post-process.md §4)
        factors(RenderingDevice::BLEND_FACTOR_ZERO, RenderingDevice::BLEND_FACTOR_SRC_COLOR, RenderingDevice::BLEND_FACTOR_ZERO,
            RenderingDevice::BLEND_FACTOR_SRC_ALPHA, RenderingDevice::BLEND_OP_ADD);
        break;
    default: // Add
        factors(RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_FACTOR_ONE,
            RenderingDevice::BLEND_FACTOR_ONE, RenderingDevice::BLEND_OP_ADD);
        break;
    }
    auto state = Ref<RDPipelineColorBlendState>{};
    state.instantiate();
    auto attachments = TypedArray<RDPipelineColorBlendStateAttachment>{};
    attachments.append(attachment);
    state->set_attachments(attachments);
    return state;
}

namespace {

// World to clip, column-major: the render projection (Vulkan-corrected: y down, reversed [0, 1] depth) after the view.
void viewProjection(RenderSceneData& scene, float* out)
{
    const auto projection = scene.get_cam_projection();
    const auto view = scene.get_cam_transform().affine_inverse();
    float viewColumns[16];
    for (auto column = 0; column < 3; ++column)
    {
        const auto axis = view.basis.get_column(column);
        viewColumns[column * 4 + 0] = float(axis.x);
        viewColumns[column * 4 + 1] = float(axis.y);
        viewColumns[column * 4 + 2] = float(axis.z);
        viewColumns[column * 4 + 3] = 0;
    }
    viewColumns[12] = float(view.origin.x);
    viewColumns[13] = float(view.origin.y);
    viewColumns[14] = float(view.origin.z);
    viewColumns[15] = 1;
    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 4; ++row)
        {
            auto sum = 0.0f;
            for (auto k = 0; k < 4; ++k) sum += float(projection.columns[k][row]) * viewColumns[column * 4 + k];
            out[column * 4 + row] = sum;
        }
}
} // namespace

RenderTargetPass::~RenderTargetPass()
{
    auto* server = RenderingServer::get_singleton();
    auto* rd = server ? server->get_rendering_device() : nullptr;
    if (!rd) return;
    for (auto& [name, slot] : slots_) release(*rd, slot);
    for (auto& [key, rid] : pipelines_) freeRid(*rd, rid);
    for (auto* pool : {&instanceBuffers_, &customBuffers_, &constantBuffers_})
        for (auto& [rid, bytes] : *pool) freeRid(*rd, rid);
    for (auto* rid : {&shader_, &white_, &linearSampler_, &pointSampler_}) freeRid(*rd, *rid);
}

void RenderTargetPass::release(RenderingDevice& rd, SlotTexture& slot)
{
    if (slot.framebuffer.is_valid() && rd.framebuffer_is_valid(slot.framebuffer)) rd.free_rid(slot.framebuffer);
    slot.framebuffer = RID{};
    slot = SlotTexture{};
}

auto RenderTargetPass::ensureShared(RenderingDevice& rd) -> bool
{
    if (shader_.is_valid()) return true;
    if (failed_) return false;
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_VERTEX, String::utf8(liberafx::gpu::shaders::kLbRenderTargetSpriteSpriteVertex));
    source->set_stage_source(RenderingDevice::SHADER_STAGE_FRAGMENT, String::utf8(liberafx::gpu::shaders::kLbRenderTargetSpriteSpriteFragment));
    const auto spirv = liberafx::godot_adapter::cachedSpirv(rd, source);
    for (const auto stage : {RenderingDevice::SHADER_STAGE_VERTEX, RenderingDevice::SHADER_STAGE_FRAGMENT})
    {
        const auto message = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(stage);
        if (!message.is_empty())
        {
            failed_ = true;
            UtilityFunctions::push_error("LiberaFX render target sprite shader: ", message);
            return false;
        }
    }
    shader_ = rd.shader_create_from_spirv(spirv, "LiberaFX Render Target Sprite");
    auto linear = Ref<RDSamplerState>{};
    linear.instantiate();
    linear->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    linear->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    linear->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_REPEAT);
    linear->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_REPEAT);
    linearSampler_ = rd.sampler_create(linear);
    auto point = Ref<RDSamplerState>{};
    point.instantiate();
    point->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    point->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    pointSampler_ = rd.sampler_create(point);
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_format(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM);
    format->set_width(1);
    format->set_height(1);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT);
    auto texel = PackedByteArray{};
    texel.resize(4);
    texel.fill(255);
    auto data = TypedArray<PackedByteArray>{};
    data.append(texel);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    white_ = rd.texture_create(format, view, data);
    if (!shader_.is_valid() || !linearSampler_.is_valid() || !pointSampler_.is_valid() || !white_.is_valid())
    {
        failed_ = true;
        UtilityFunctions::push_error("LiberaFX render targets: could not create the sprite pass resources.");
        return false;
    }
    return true;
}

auto RenderTargetPass::pipeline(RenderingDevice& rd, std::int8_t blend, std::int64_t framebufferFormat) -> RID
{
    auto& rid = pipelines_[{blend, framebufferFormat}];
    if (rid.is_valid()) return rid;
    auto raster = Ref<RDPipelineRasterizationState>{};
    raster.instantiate();
    raster->set_cull_mode(RenderingDevice::POLYGON_CULL_DISABLED);
    auto multisample = Ref<RDPipelineMultisampleState>{};
    multisample.instantiate();
    auto depth = Ref<RDPipelineDepthStencilState>{};
    depth.instantiate();
    depth->set_enable_depth_test(false); // the pixel stage tests against the scene depth
    depth->set_enable_depth_write(false);
    rid = rd.render_pipeline_create(shader_, framebufferFormat, RenderingDevice::INVALID_FORMAT_ID,
        RenderingDevice::RENDER_PRIMITIVE_TRIANGLES, raster, multisample, depth, slotBlendState(blend));
    return rid;
}

auto RenderTargetPass::buffer(RenderingDevice& rd, std::vector<std::pair<RID, std::uint32_t>>& pool, std::size_t index,
    std::uint32_t bytes, bool uniform) -> RID
{
    if (pool.size() <= index) pool.resize(index + 1);
    auto& [rid, capacity] = pool[index];
    if (rid.is_valid() && capacity >= bytes) return rid;
    freeRid(rd, rid);
    capacity = uniform ? bytes : std::max<std::uint32_t>(bytes, 1024u) * 2u;
    rid = uniform ? rd.uniform_buffer_create(capacity) : rd.storage_buffer_create(capacity);
    if (!rid.is_valid()) capacity = 0;
    return rid;
}

auto RenderTargetPass::render(RenderingDevice& rd, RenderSceneBuffersRD& buffers, RenderSceneData& scene,
    std::uint64_t scenario, std::uint64_t camera) -> RID
{
    auto frame = snapshot(scenario);
    const auto internal = buffers.get_internal_size();
    if (frame.slots.empty() || internal.x <= 0 || internal.y <= 0) return RID{};
    auto anyDraw = std::any_of(frame.sprites.begin(), frame.sprites.end(), [](const auto& draws) { return !draws.empty(); });
    auto anyKept = std::any_of(slots_.begin(), slots_.end(), [](const auto& item) { return item.second.hasContent; });
    if (!anyDraw && !anyKept) return RID{};
    if (!ensureShared(rd)) return RID{};
    float matrix[16];
    viewProjection(scene, matrix);
    const auto kLbSceneDepth = buffers.get_depth_texture(false);
    const auto cameraTransform = scene.get_cam_transform();
    // #132: layer views depth-test against this view's depth (of this frame, used by their next frame).
    for (auto index = std::size_t{}; index < frame.slots.size(); ++index)
        if (frame.slots[index].definition.depthTest &&
            std::any_of(frame.sprites[index].begin(), frame.sprites[index].end(), [](const auto& draw) { return draw->layer; }))
        {
            layers_.publishDepth(rd, kLbSceneDepth, internal, camera, cameraTransform);
            break;
        }
    // The view's textures that a new format or scale of a slot does not fit any more: all of them go, before any is drawn into.
    const auto context = StringName("LiberaFX");
    for (const auto& pass : frame.slots)
    {
        const auto name = StringName(pass.definition.name.c_str());
        if (pass.texture.is_valid() || !buffers.has_texture(context, name)) continue;
        const auto format = buffers.get_texture_format(context, name);
        if (format.is_valid() && format->get_format() == dataFormat(pass.format) &&
            Vector2i(int(format->get_width()), int(format->get_height())) == viewSize(internal, pass.scale)) continue;
        buffers.clear_context(context);
        break;
    }
    // What this pass remembers of a view is gone with the view's textures.
    const auto view = "/" + std::to_string(static_cast<std::uint64_t>(buffers.get_instance_id()));
    for (auto item = slots_.begin(); item != slots_.end();)
        if (item->second.framebuffer.is_valid() && rd.framebuffer_is_valid(item->second.framebuffer)) ++item;
        else item = slots_.erase(item);
    auto distortion = RID{};
    auto drawIndex = std::size_t{};
    for (auto index = std::size_t{}; index < frame.slots.size(); ++index)
    {
        const auto& pass = frame.slots[index];
        const auto& definition = pass.definition;
        const auto& draws = frame.sprites[index];
        auto& slot = slots_[pass.texture.is_valid() ? definition.name : definition.name + view];
        const auto clearColor = Color(definition.clear[0], definition.clear[1], definition.clear[2], definition.clear[3]);
        // The texture of this view: the game's (its own size) or ours (the view's internal size × scale).
        auto target = RID{};
        auto size = Vector2i{};
        if (pass.texture.is_valid())
        {
            if (!rd.texture_is_valid(pass.texture)) continue;
            const auto format = rd.texture_get_format(pass.texture);
            if (format.is_null()) continue;
            target = pass.texture;
            size = Vector2i(int(format->get_width()), int(format->get_height()));
        }
        else
        {
            size = viewSize(internal, pass.scale);
            const auto name = StringName(definition.name.c_str());
            if (buffers.has_texture(context, name))
                target = buffers.get_texture(context, name);
            else if (!draws.empty())
                target = buffers.create_texture(context, name, dataFormat(pass.format),
                    std::uint32_t(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT |
                        RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT),
                    RenderingDevice::TEXTURE_SAMPLES_1, size, 1, 1, true, false);
            if (!target.is_valid()) continue;
        }
        if (slot.target != target || !slot.framebuffer.is_valid() || !rd.framebuffer_is_valid(slot.framebuffer))
        {
            if (slot.framebuffer.is_valid() && rd.framebuffer_is_valid(slot.framebuffer)) rd.free_rid(slot.framebuffer);
            auto textures = TypedArray<RID>{};
            textures.append(target);
            slot.framebuffer = rd.framebuffer_create(textures);
            slot.target = target;
            slot.hasContent = false;
            if (!slot.framebuffer.is_valid()) continue;
        }
        const auto region = Rect2(0, 0, size.x, size.y);
        auto clearColors = PackedColorArray{};
        clearColors.push_back(clearColor);
        if (draws.empty())
        {
            // Nothing draws into the slot in this view: a game texture still shows the clear value, an In Use slot is
            // cleared once (a finished effect leaves no stale image), and nothing reads it.
            if ((pass.texture.is_valid() && !definition.inUse) || slot.hasContent)
            {
                const auto list = rd.draw_list_begin(slot.framebuffer, RenderingDevice::DRAW_CLEAR_COLOR_0, clearColors, 1.0, 0, region);
                rd.draw_list_end();
                (void)list;
            }
            slot.hasContent = false;
            continue;
        }
        // Per draw: its instances (uploaded, or the GPU renderer's buffers), constants and uniform set.
        const auto framebufferFormat = rd.framebuffer_get_format(slot.framebuffer);
        struct Prepared final { RID set, pipeline; std::uint32_t vertices = 0; PackedByteArray push; };
        auto prepared = std::vector<Prepared>{};
        const auto depthTest = definition.depthTest && kLbSceneDepth.is_valid();
        auto layerDrawn = false;
        for (const auto& sprites : draws)
        {
            if (sprites->layer)
            {
                // #132: the slot's layer view, once, at its first renderer's order and with its blend.
                if (layerDrawn) continue;
                layerDrawn = true;
                auto layerSize = Vector2i{};
                const auto texture = layerTexture(camera, cameraTransform, definition.name, layerSize);
                auto draw = LayerComposite::Draw{};
                if (layers_.prepare(rd, framebufferFormat, sprites->blend >= 0 ? sprites->blend : render_targets::blendIndex(definition.blend), texture, size, draw))
                    prepared.push_back(Prepared{draw.set, draw.pipeline, 3u, draw.push});
                else if (draw.set.is_valid())
                    rd.free_rid(draw.set);
                continue;
            }
            auto instances = sprites->gpuInstances, custom = sprites->gpuCustom;
            auto count = sprites->count;
            const auto drawSlot = drawIndex++;
            if (!sprites->gpuInstances.is_valid())
            {
                const auto rows = static_cast<std::uint32_t>(sprites->instances.size() / 16);
                count = std::min(count, rows);
                if (count == 0 || sprites->custom.size() < std::size_t(count) * sprites->customStride * 4) continue;
                const auto instanceBytes = static_cast<std::uint32_t>(count * 16 * sizeof(float));
                const auto customBytes = static_cast<std::uint32_t>(count * sprites->customStride * 4 * sizeof(float));
                instances = buffer(rd, instanceBuffers_, drawSlot, instanceBytes, false);
                custom = buffer(rd, customBuffers_, drawSlot, customBytes, false);
                if (!instances.is_valid() || !custom.is_valid()) continue;
                auto bytes = PackedByteArray{};
                bytes.resize(instanceBytes);
                std::memcpy(bytes.ptrw(), sprites->instances.data(), instanceBytes);
                rd.buffer_update(instances, 0, instanceBytes, bytes);
                bytes.resize(customBytes);
                std::memcpy(bytes.ptrw(), sprites->custom.data(), customBytes);
                rd.buffer_update(custom, 0, customBytes, bytes);
            }
            if (count == 0 || !instances.is_valid() || !custom.is_valid()) continue;
            const auto& material = sprites->material;
            const auto program = material.program.is_valid() ? material.count : 0u;
            const auto values = program ? resolve(material.values, RID{}) : RID{};
            const auto extra = program && material.extraCount ? resolve(material.extra, RID{}) : RID{};
            auto constants = PackedByteArray{};
            constants.resize(constantBytes);
            constants.fill(0);
            auto* data = constants.ptrw();
            std::memcpy(data, matrix, 64);
            putFloats(data + 64, float(sprites->origin[0]), float(sprites->origin[1]), float(sprites->origin[2]), 0.0f);
            putWords(data + 80, count, sprites->customStride, sprites->particlesPerPart,
                (depthTest ? 1u : 0u) | (values.is_valid() ? 2u : 0u));
            putWords(data + 96, program, static_cast<std::uint32_t>(material.result), extra.is_valid() ? material.extraCount : 0u,
                extra.is_valid() ? material.extraWidth : 0u);
            // Godot's device depth is reversed as Unreal's: a fragment is visible when z >= the scene's z.
            putFloats(data + 112, material.time, material.emission, 1.0f, program ? material.surface : -2.0f);
            // Slot pixel -> scene depth uv: the slot texture covers the whole view.
            putFloats(data + 128, 1.0f / float(size.x), 1.0f / float(size.y), 0.0f, 0.0f);
            const auto parameters = buffer(rd, constantBuffers_, drawSlot, constantBytes, true);
            if (!parameters.is_valid() || rd.buffer_update(parameters, 0, constantBytes, constants) != OK) continue;
            auto bindings = TypedArray<RDUniform>{};
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 0, instances));
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, 1, custom));
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, pointSampler_, depthTest ? kLbSceneDepth : white_));
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, pointSampler_, program ? resolve(material.program, white_) : white_));
            for (auto texture = 0; texture < LIBERA_PIXEL_MAX_TEXTURES; ++texture)
                bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 4 + texture, linearSampler_,
                    resolve(material.textures[static_cast<std::size_t>(texture)], white_)));
            constexpr auto kLbAfterTextures = 4 + LIBERA_PIXEL_MAX_TEXTURES;
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, kLbAfterTextures, pointSampler_, extra.is_valid() ? extra : white_));
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, kLbAfterTextures + 1, pointSampler_, values.is_valid() ? values : white_));
            bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER, kLbAfterTextures + 2, parameters));
            const auto set = rd.uniform_set_create(bindings, shader_, 0);
            const auto blend = sprites->blend >= 0 ? sprites->blend : render_targets::blendIndex(definition.blend);
            const auto drawPipeline = pipeline(rd, blend, framebufferFormat);
            if (!set.is_valid() || !drawPipeline.is_valid())
            {
                if (set.is_valid()) rd.free_rid(set);
                continue;
            }
            prepared.push_back(Prepared{set, drawPipeline, count * 6u});
        }
        // Every Frame clears at the start of each view; In Use keeps its content while anything draws into it.
        const auto clear = !definition.inUse || !slot.hasContent;
        const auto list = rd.draw_list_begin(slot.framebuffer,
            clear ? RenderingDevice::DRAW_CLEAR_COLOR_0 : RenderingDevice::DRAW_DEFAULT_ALL, clearColors, 1.0, 0, region);
        for (const auto& draw : prepared)
        {
            rd.draw_list_bind_render_pipeline(list, draw.pipeline);
            rd.draw_list_bind_uniform_set(list, draw.set, 0);
            if (!draw.push.is_empty()) rd.draw_list_set_push_constant(list, draw.push, std::uint32_t(draw.push.size()));
            rd.draw_list_draw(list, false, 1, draw.vertices);
        }
        rd.draw_list_end();
        for (const auto& draw : prepared) rd.free_rid(draw.set);
        slot.hasContent = true;
        if (definition.name == liberafx::draw::kLbDistortionSlot && !distortion.is_valid())
        {
            distortion = target;
        }
    }
    return distortion;
}

} // namespace liberafx::godot_adapter::render_targets
