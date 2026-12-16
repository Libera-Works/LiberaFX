// LiberaPostProcessEffect (#112, docs/design/post-process.md §1.2, §2): the composite pass for one camera.
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotRenderTargetPass.h"
#include "Shaders/LiberaPostProcess.h"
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
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {
// The generated GLSL's push-constant block: uvec4 Size, then InverseSize, Block0..Block3 and Options (vec4 each).
constexpr auto kPushConstantBytes = 112;

RenderingDevice* device()
{
    return RenderingServer::get_singleton() ? RenderingServer::get_singleton()->get_rendering_device() : nullptr;
}

Ref<RDUniform> uniform(RenderingDevice::UniformType type, int binding, const RID& a, const RID& b = RID{})
{
    auto value = Ref<RDUniform>{};
    value.instantiate();
    value->set_uniform_type(type);
    value->set_binding(binding);
    value->add_id(a);
    if (b.is_valid()) {
        value->add_id(b);
    }
    return value;
}

void freeRid(RenderingDevice& rd, RID& rid)
{
    if (rid.is_valid()) {
        rd.free_rid(rid);
    }
    rid = RID{};
}
}

void LiberaPostProcessEffect::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_camera_id", "id"), &LiberaPostProcessEffect::set_camera_id);
    ClassDB::bind_method(D_METHOD("get_camera_id"), &LiberaPostProcessEffect::get_camera_id);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "camera_id"), "set_camera_id", "get_camera_id");
}

LiberaPostProcessEffect::LiberaPostProcessEffect()
    : renderTargets_(std::make_unique<render_targets::RenderTargetPass>())
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
}

LiberaPostProcessEffect::~LiberaPostProcessEffect()
{
    renderTargets_.reset();
    if (auto* rd = device()) {
        freeRid(*rd, source_);
        freeRid(*rd, distortion_);
        freeRid(*rd, pipeline_);
        freeRid(*rd, shader_);
        freeRid(*rd, sampler_);
    }
}

bool LiberaPostProcessEffect::ensurePipeline()
{
    if (pipeline_.is_valid()) {
        return true;
    }
    auto* rd = device();
    if (failed_ || !rd) {
        return false;
    }
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, liberafx::gpu::shaders::kLbPostProcess);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(*rd, source);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty()) {
        failed_ = true;
        UtilityFunctions::push_error("Libera FX Post Process shader failed to compile: ",
                                     spirv.is_null() ? String() : spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE));
        return false;
    }
    shader_ = rd->shader_create_from_spirv(spirv, "LiberaFX Post Process");
    pipeline_ = shader_.is_valid() ? rd->compute_pipeline_create(shader_) : RID{};
    auto samplerState = Ref<RDSamplerState>{};
    samplerState.instantiate();
    samplerState->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    samplerState->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    samplerState->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    samplerState->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    sampler_ = rd->sampler_create(samplerState);
    // Without a drawn Distortion slot (render targets, #131) slot 1 holds a 1x1 zero texture and Options.y stays 0.
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_format(RenderingDevice::DATA_FORMAT_R16G16_SFLOAT);
    format->set_width(1);
    format->set_height(1);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    auto zero = PackedByteArray{};
    zero.resize(4);
    zero.fill(0);
    auto data = TypedArray<PackedByteArray>{};
    data.append(zero);
    distortion_ = rd->texture_create(format, view, data);
    if (!pipeline_.is_valid() || !sampler_.is_valid() || !distortion_.is_valid()) {
        failed_ = true;
        UtilityFunctions::push_error("Libera FX Post Process: could not create the composite pipeline.");
        return false;
    }
    return true;
}

// The intermediate image: the composite writes it from the scene colour, then a neutral composite writes it back
// (Forward+ scene colour is sampled and storage, but not a copy source).
bool LiberaPostProcessEffect::ensureSource(int width, int height, std::int64_t dataFormat)
{
    if (source_.is_valid() && sourceWidth_ == width && sourceHeight_ == height) {
        return true;
    }
    auto* rd = device();
    if (!rd) {
        return false;
    }
    freeRid(*rd, source_);
    sourceWidth_ = sourceHeight_ = 0;
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_format(static_cast<RenderingDevice::DataFormat>(dataFormat));
    format->set_width(width);
    format->set_height(height);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    source_ = rd->texture_create(format, view);
    if (!source_.is_valid()) {
        return false;
    }
    sourceWidth_ = width;
    sourceHeight_ = height;
    return true;
}

// One Composite dispatch: SceneColor sampled from `from`, Output written to `to` (same size).
void LiberaPostProcessEffect::dispatch(RenderingDevice& rd, const RID& from, const RID& to, const PackedByteArray& constants,
    int width, int height, const RID& distortion)
{
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, sampler_, from));
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, sampler_, distortion.is_valid() ? distortion : distortion_));
    bindings.append(uniform(RenderingDevice::UNIFORM_TYPE_IMAGE, 2, to));
    const auto set = rd.uniform_set_create(bindings, shader_, 0);
    if (!set.is_valid()) {
        return;
    }
    const auto list = rd.compute_list_begin();
    rd.compute_list_bind_compute_pipeline(list, pipeline_);
    rd.compute_list_bind_uniform_set(list, set, 0);
    rd.compute_list_set_push_constant(list, constants, uint32_t(constants.size()));
    rd.compute_list_dispatch(list, uint32_t((width + 7) / 8), uint32_t((height + 7) / 8), 1);
    rd.compute_list_end();
    rd.free_rid(set);
}

void LiberaPostProcessEffect::_render_callback(int32_t type, RenderData* data)
{
    auto* rd = device();
    if (type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT || !rd || !data) {
        return;
    }
    auto* buffers = Object::cast_to<RenderSceneBuffersRD>(data->get_render_scene_buffers().ptr());
    auto* scene = data->get_render_scene_data();
    if (!buffers || !scene) {
        return;
    }
    // Render target slots first (#131): every bound slot of this view is drawn; the Distortion slot feeds the composite.
    auto distortionSize = Vector2i{};
    const auto slotDistortion = renderTargets_ ? renderTargets_->render(*rd, *buffers, *scene, scenario_.load(),
        static_cast<std::uint64_t>(camera_), distortionSize) : RID{};
    auto block = post_process::Block{};
    if (!mergedPostProcessBlock(static_cast<std::uint64_t>(camera_), scene->get_cam_transform(), block)) {
        if (!slotDistortion.is_valid()) {
            return;
        }
        block = post_process::neutral(); // a distortion with no Screen: the colour part stays neutral
    }
    // TODO(#112): Bloom (parameter 14) should raise the camera Environment's glow intensity; Godot applies glow
    // after this callback, so it needs a main-thread Environment change (and a baseline to restore), not this pass.
    const auto size = buffers->get_internal_size();
    if (size.x <= 0 || size.y <= 0 || !ensurePipeline()) {
        return;
    }
    const auto color = buffers->get_color_texture(false);
    if (!color.is_valid()) {
        return;
    }
    const auto colorFormat = rd->texture_get_format(color);
    if (colorFormat.is_null()) {
        return;
    }
    // The generated shader stores rgba16f; the scene colour must be that format, sampled and writable as storage
    // (Forward+). Other renderers skip the pass.
    const auto usage = colorFormat->get_usage_bits();
    if (colorFormat->get_format() != RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT ||
        !usage.has_flag(RenderingDevice::TEXTURE_USAGE_STORAGE_BIT) || !usage.has_flag(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT)) {
        if (!warnedFormat_) {
            warnedFormat_ = true;
            UtilityFunctions::push_warning("Libera FX Post Process needs an RGBA16F storage scene colour (Forward+); skipped. Format ",
                static_cast<std::int64_t>(colorFormat->get_format()), ", usage ", static_cast<std::int64_t>(usage));
        }
        return;
    }
    if (!ensureSource(size.x, size.y, static_cast<std::int64_t>(colorFormat->get_format()))) {
        return;
    }

    auto constants = PackedByteArray{};
    constants.resize(kPushConstantBytes);
    const std::uint32_t sizeWords[4] = {std::uint32_t(size.x), std::uint32_t(size.y), 0, 0};
    // The Distortion slot covers the whole view at its own size (resolution scale or the game's texture).
    const float inverseSize[4] = {1.0f / float(size.x), 1.0f / float(size.y),
        slotDistortion.is_valid() ? 1.0f / float(std::max(distortionSize.x, 1)) : 1.0f,
        slotDistortion.is_valid() ? 1.0f / float(std::max(distortionSize.y, 1)) : 1.0f};
    // Options.x = 1: this pass applies the colour part; Options.y = 1: a distortion buffer is bound.
    const float options[4] = {1, slotDistortion.is_valid() ? 1.0f : 0.0f, 0, 0};
    std::memcpy(constants.ptrw(), sizeWords, 16);
    std::memcpy(constants.ptrw() + 16, inverseSize, 16);
    std::memcpy(constants.ptrw() + 32, block.data(), sizeof(float) * post_process::kLbParameters);
    std::memcpy(constants.ptrw() + 96, options, 16);
    // The write-back pass: a neutral block (no blur, no colour, no distortion) copies the intermediate image.
    auto copyConstants = constants;
    const auto neutral = post_process::neutral();
    const float copyOptions[4] = {0, 0, 0, 0};
    std::memcpy(copyConstants.ptrw() + 32, neutral.data(), sizeof(float) * post_process::kLbParameters);
    std::memcpy(copyConstants.ptrw() + 96, copyOptions, 16);

    const auto views = buffers->get_view_count();
    for (auto view = 0u; view < views; ++view) {
        const auto target = buffers->get_color_layer(view, false);
        if (!target.is_valid()) {
            continue;
        }
        dispatch(*rd, target, source_, constants, size.x, size.y, slotDistortion);
        dispatch(*rd, source_, target, copyConstants, size.x, size.y, RID{});
    }
}

}
