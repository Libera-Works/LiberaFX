#include "LiberaFxGodotPostProcessDraw.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaPostProcessDraw.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace liberafx::godot_adapter {
using namespace godot;

namespace {

auto makeShader(RenderingDevice& rd, const char* vertex, const char* fragment) -> RID
{
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_VERTEX, String::utf8(vertex));
    source->set_stage_source(RenderingDevice::SHADER_STAGE_FRAGMENT, String::utf8(fragment));
    const auto spirv = cachedSpirv(rd, source);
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

} // namespace

auto PostProcessDraw::ensure(RenderingDevice& rd) -> bool
{
    if (failed_) return false;
    if (shaders_[Composite].is_valid()) return true;
    namespace text = liberafx::gpu::shaders;
    shaders_[Composite] = makeShader(rd, text::kLbPostProcessDrawCompositeVertex, text::kLbPostProcessDrawCompositeFragment);
    shaders_[Copy] = makeShader(rd, text::kLbPostProcessDrawCopyVertex, text::kLbPostProcessDrawCopyFragment);
    failed_ = !shaders_[Composite].is_valid() || !shaders_[Copy].is_valid();
    return !failed_;
}

void PostProcessDraw::draw(RenderingDevice& rd, Pass pass, const RID& from, const RID& to, const RID& distortion,
    const RID& sampler, const PackedByteArray& constants)
{
    auto targets = TypedArray<RID>{};
    targets.append(to);
    auto framebuffer = rd.framebuffer_create(targets);
    if (!framebuffer.is_valid()) return;
    const auto format = rd.framebuffer_get_format(framebuffer);
    auto& pipeline = pipelines_[pass][format];
    if (!pipeline.is_valid()) pipeline = makePipeline(rd, shaders_[pass], format);
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(sampled(0, sampler, from));
    bindings.append(sampled(1, sampler, distortion)); // both passes declare it, and Godot wants every binding
    const auto set = rd.uniform_set_create(bindings, shaders_[pass], 0);
    if (pipeline.is_valid() && set.is_valid())
    {
        // Every pixel is written, so what the target held need not be loaded.
        const auto list = rd.draw_list_begin(framebuffer, RenderingDevice::DRAW_IGNORE_COLOR_0);
        rd.draw_list_bind_render_pipeline(list, pipeline);
        rd.draw_list_bind_uniform_set(list, set, 0);
        rd.draw_list_set_push_constant(list, constants, std::uint32_t(constants.size()));
        rd.draw_list_draw(list, false, 1, 3);
        rd.draw_list_end();
    }
    if (set.is_valid()) rd.free_rid(set);
    rd.free_rid(framebuffer);
}

void PostProcessDraw::release(RenderingDevice& rd)
{
    for (auto pass : {Composite, Copy})
    {
        for (const auto& [format, pipeline] : pipelines_[pass])
            if (pipeline.is_valid()) rd.free_rid(pipeline);
        pipelines_[pass].clear();
        if (shaders_[pass].is_valid()) rd.free_rid(shaders_[pass]);
        shaders_[pass] = RID{};
    }
}

}
