#include "LiberaFxGodotScreenDraw.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaPostModulesDraw.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <map>

namespace liberafx::godot_adapter::screen_draw {
using namespace godot;

namespace {

namespace text = liberafx::gpu::shaders;
struct Source final { const char *vertex, *fragment; };
constexpr auto kLbCopy = std::size_t{0}; // then the modules, by number

auto source(std::size_t pass) -> Source
{
    using post_process::Module;
    switch (static_cast<Module>(pass))
    {
    case Module::Distortion: return {text::kLbPostModulesDrawDistortionVertex, text::kLbPostModulesDrawDistortionFragment};
    case Module::RadialBlur: return {text::kLbPostModulesDrawRadialBlurVertex, text::kLbPostModulesDrawRadialBlurFragment};
    case Module::ChromaticAberration: return {text::kLbPostModulesDrawChromaticAberrationVertex, text::kLbPostModulesDrawChromaticAberrationFragment};
    case Module::Negative: return {text::kLbPostModulesDrawNegativeVertex, text::kLbPostModulesDrawNegativeFragment};
    case Module::Vignette: return {text::kLbPostModulesDrawVignetteVertex, text::kLbPostModulesDrawVignetteFragment};
    case Module::Flash: return {text::kLbPostModulesDrawFlashVertex, text::kLbPostModulesDrawFlashFragment};
    }
    return {text::kLbPostModulesDrawCopyVertex, text::kLbPostModulesDrawCopyFragment};
}

struct Pass final
{
    RID shader;
    std::map<std::int64_t, RID> pipelines; // by framebuffer format
    bool failed = false;
};

struct Shared final
{
    std::array<Pass, post_process::kLbModules + 1> passes;
    RID sampler;
};

auto shared() -> Shared&
{
    static auto value = Shared{};
    return value;
}

auto makeShader(RenderingDevice& rd, const Source& code) -> RID
{
    auto stages = Ref<RDShaderSource>{};
    stages.instantiate();
    stages->set_stage_source(RenderingDevice::SHADER_STAGE_VERTEX, String::utf8(code.vertex));
    stages->set_stage_source(RenderingDevice::SHADER_STAGE_FRAGMENT, String::utf8(code.fragment));
    const auto spirv = cachedSpirv(rd, stages);
    for (const auto stage : {RenderingDevice::SHADER_STAGE_VERTEX, RenderingDevice::SHADER_STAGE_FRAGMENT})
    {
        const auto message = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(stage);
        if (message.is_empty()) continue;
        UtilityFunctions::push_error("Libera FX Post Process: ", message);
        return {};
    }
    return rd.shader_create_from_spirv(spirv, "LiberaFX Post Process");
}

auto makePipeline(RenderingDevice& rd, const RID& shader, std::int64_t format) -> RID
{
    auto raster = Ref<RDPipelineRasterizationState>{};
    raster.instantiate();
    raster->set_cull_mode(RenderingDevice::POLYGON_CULL_DISABLED);
    auto multisample = Ref<RDPipelineMultisampleState>{};
    multisample.instantiate();
    auto depth = Ref<RDPipelineDepthStencilState>{};
    depth.instantiate();
    auto attachment = Ref<RDPipelineColorBlendStateAttachment>{};
    attachment.instantiate(); // writes every channel, no blending
    auto attachments = TypedArray<RDPipelineColorBlendStateAttachment>{};
    attachments.append(attachment);
    auto blend = Ref<RDPipelineColorBlendState>{};
    blend.instantiate();
    blend->set_attachments(attachments);
    return rd.render_pipeline_create(shader, format, RenderingDevice::INVALID_FORMAT_ID,
        RenderingDevice::RENDER_PRIMITIVE_TRIANGLES, raster, multisample, depth, blend);
}

auto sampled(int binding, const RID& sampler, const RID& texture) -> Ref<RDUniform>
{
    auto value = Ref<RDUniform>{};
    value.instantiate();
    value->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
    value->set_binding(binding);
    value->add_id(sampler);
    value->add_id(texture);
    return value;
}

auto draw(RenderingDevice& rd, std::size_t number, const RID& from, const RID& to, const RID& buffer, float light, const float* values) -> bool
{
    auto& state = shared();
    if (number >= state.passes.size() || state.passes[number].failed) return false;
    auto& pass = state.passes[number];
    if (!state.sampler.is_valid())
    {
        auto sampler = Ref<RDSamplerState>{};
        sampler.instantiate(); // clamps by default
        sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
        sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
        state.sampler = rd.sampler_create(sampler);
    }
    if (!pass.shader.is_valid()) pass.shader = makeShader(rd, source(number));
    pass.failed = !pass.shader.is_valid() || !state.sampler.is_valid();
    if (pass.failed) return false;
    auto targets = TypedArray<RID>{};
    targets.append(to);
    const auto framebuffer = rd.framebuffer_create(targets);
    if (!framebuffer.is_valid()) return false;
    const auto format = rd.framebuffer_get_format(framebuffer);
    auto& pipeline = pass.pipelines[format];
    if (!pipeline.is_valid()) pipeline = makePipeline(rd, pass.shader, format);
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(sampled(0, state.sampler, from));
    bindings.append(sampled(1, state.sampler, buffer.is_valid() ? buffer : from)); // every pass declares it, and Godot wants every binding
    const auto set = rd.uniform_set_create(bindings, pass.shader, 0);
    const auto size = rd.texture_get_format(to);
    const auto ready = pipeline.is_valid() && set.is_valid() && size.is_valid();
    if (ready)
    {
        const float constants[8] = {1.0f / float(size->get_width()), 1.0f / float(size->get_height()), light, 0,
            values ? values[0] : 0, values ? values[1] : 0, values ? values[2] : 0, values ? values[3] : 0};
        auto bytes = PackedByteArray{};
        bytes.resize(sizeof(constants));
        std::memcpy(bytes.ptrw(), constants, sizeof(constants));
        // Every pixel is written, so what the target held need not be loaded.
        const auto list = rd.draw_list_begin(framebuffer, RenderingDevice::DRAW_IGNORE_COLOR_0);
        rd.draw_list_bind_render_pipeline(list, pipeline);
        rd.draw_list_bind_uniform_set(list, set, 0);
        rd.draw_list_set_push_constant(list, bytes, std::uint32_t(bytes.size()));
        rd.draw_list_draw(list, false, 1, 3);
        rd.draw_list_end();
    }
    if (set.is_valid()) rd.free_rid(set);
    rd.free_rid(framebuffer);
    return ready;
}

} // namespace

auto module(RenderingDevice& rd, const post_process::ModuleEntry& entry, const RID& from, const RID& to, const RID& buffer, float light) -> bool
{
    return draw(rd, static_cast<std::size_t>(entry.module), from, to, buffer, light, entry.values.data());
}

auto copy(RenderingDevice& rd, const RID& from, const RID& to) -> bool
{
    return draw(rd, kLbCopy, from, to, RID{}, 1, nullptr);
}

void release()
{
    auto* rd = RenderingServer::get_singleton() ? RenderingServer::get_singleton()->get_rendering_device() : nullptr;
    auto& state = shared();
    if (rd)
    {
        for (auto& pass : state.passes)
        {
            for (const auto& [format, pipeline] : pass.pipelines)
                if (pipeline.is_valid()) rd->free_rid(pipeline);
            if (pass.shader.is_valid()) rd->free_rid(pass.shader);
        }
        if (state.sampler.is_valid()) rd->free_rid(state.sampler);
    }
    state = Shared{};
}

} // namespace liberafx::godot_adapter::screen_draw
