#include "LiberaFxGodotRaster.h"

#include "LiberaFxGodotShaderCache.h"

#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <atomic>

namespace liberafx::godot_adapter::raster {

using namespace godot;

namespace raster_detail {
template <typename T>
auto made() -> Ref<T>
{
    auto value = Ref<T>{};
    value.instantiate();
    return value;
}
} // namespace raster_detail
using raster_detail::made;

auto device() -> Device*
{
    auto* server = RenderingServer::get_singleton();
    return server ? server->get_rendering_device() : nullptr;
}

void freeRid(Device& device, RID& rid)
{
    if (rid.is_valid()) device.free_rid(rid);
    rid = RID{};
}

auto shader(Device& device, const String& vertex, const String& fragment, const String& name, String& error) -> RID
{
    auto source = made<RDShaderSource>();
    source->set_stage_source(Device::SHADER_STAGE_VERTEX, vertex);
    source->set_stage_source(Device::SHADER_STAGE_FRAGMENT, fragment);
    const auto spirv = cachedSpirv(device, source);
    for (const auto stage : {Device::SHADER_STAGE_VERTEX, Device::SHADER_STAGE_FRAGMENT})
    {
        error = spirv.is_null() ? String("no SPIR-V") : spirv->get_stage_compile_error(stage);
        if (!error.is_empty()) return {};
    }
    const auto rid = device.shader_create_from_spirv(spirv, name);
    if (!rid.is_valid()) error = "a shader was not made.";
    return rid;
}

auto pipeline(Device& device, const RID& shader, std::int64_t framebufferFormat, const Ref<RDPipelineColorBlendState>& blend, const PipelineOptions& options) -> RID
{
    auto raster = made<RDPipelineRasterizationState>();
    raster->set_cull_mode(options.cull);
    auto multisample = made<RDPipelineMultisampleState>();
    multisample->set_sample_count(options.samples);
    if (options.everySample)
    {
        multisample->set_enable_sample_shading(true);
        multisample->set_min_sample_shading(1);
    }
    auto depth = made<RDPipelineDepthStencilState>();
    if (options.depthGreater)
    {
        depth->set_enable_depth_test(true);
        depth->set_enable_depth_write(true);
        depth->set_depth_compare_operator(Device::COMPARE_OP_GREATER);
    }
    return device.render_pipeline_create(shader, framebufferFormat, Device::INVALID_FORMAT_ID, Device::RENDER_PRIMITIVE_TRIANGLES, raster, multisample, depth, blend);
}

auto blendState(Ref<RDPipelineColorBlendStateAttachment> attachment) -> Ref<RDPipelineColorBlendState>
{
    if (attachment.is_null()) attachment.instantiate();
    auto attachments = TypedArray<RDPipelineColorBlendStateAttachment>{};
    attachments.append(attachment);
    auto state = made<RDPipelineColorBlendState>();
    state->set_attachments(attachments);
    return state;
}

auto sampler(Device& device, bool linear, bool repeat) -> RID
{
    auto state = made<RDSamplerState>();
    const auto filter = linear ? Device::SAMPLER_FILTER_LINEAR : Device::SAMPLER_FILTER_NEAREST;
    const auto mode = repeat ? Device::SAMPLER_REPEAT_MODE_REPEAT : Device::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE;
    state->set_min_filter(filter);
    state->set_mag_filter(filter);
    state->set_mip_filter(filter);
    state->set_repeat_u(mode);
    state->set_repeat_v(mode);
    return device.sampler_create(state);
}

auto texture(Device& device, Device::DataFormat format, std::int64_t usage, const Extent& extent, const PackedByteArray& data) -> RID
{
    auto wanted = made<RDTextureFormat>();
    wanted->set_texture_type(extent.depth > 0 ? Device::TEXTURE_TYPE_3D : Device::TEXTURE_TYPE_2D);
    wanted->set_format(format);
    wanted->set_width(static_cast<std::uint32_t>(extent.width));
    wanted->set_height(static_cast<std::uint32_t>(extent.height));
    if (extent.depth > 0) wanted->set_depth(static_cast<std::uint32_t>(extent.depth));
    wanted->set_usage_bits(usage);
    auto layers = TypedArray<PackedByteArray>{};
    if (!data.is_empty()) layers.append(data);
    return device.texture_create(wanted, made<RDTextureView>(), layers);
}

auto uniform(Device::UniformType type, std::int32_t binding, const RID& a, const RID& b) -> Ref<RDUniform>
{
    auto value = made<RDUniform>();
    value->set_uniform_type(type);
    value->set_binding(binding);
    value->add_id(a);
    if (b.is_valid()) value->add_id(b);
    return value;
}

namespace raster_detail {
std::atomic<std::uint64_t> setsMade{0}, setsRefused{0}; // a test reads them on the main thread
}

auto uniformSet(Device& device, const TypedArray<RDUniform>& uniforms, const RID& shader) -> RID
{
    const auto set = device.uniform_set_create(uniforms, shader, 0);
    if (set.is_valid())
    {
        ++raster_detail::setsMade;
        return set;
    }
    if (raster_detail::setsRefused++ != 0) return set;
    const auto* server = RenderingServer::get_singleton();
    if (server && server->get_current_rendering_driver_name() == "d3d12")
    {
        constexpr auto setting = "rendering/rendering_device/d3d12/max_resource_descriptors";
        const auto now = ProjectSettings::get_singleton()->get_setting(setting);
        UtilityFunctions::push_error("LIBERA FX: some effects are not drawn. If Godot says above that the RESOURCES descriptor heap has no room, raise the project setting ",
            setting, " (now ", now, ", at most 1000000) and start the project again. This is said once.");
    }
    else UtilityFunctions::push_error("LIBERA FX: some effects are not drawn: Godot did not make a uniform set, and says why above. This is said once.");
    return set;
}

auto uniformSets() -> UniformSets
{
    return {raster_detail::setsMade.load(), raster_detail::setsRefused.load()};
}

} // namespace liberafx::godot_adapter::raster
