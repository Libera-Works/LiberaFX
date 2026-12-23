#include "LiberaFxGodotFluid3DLight.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "LiberaFluid3DLightShader.h"
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <cstring>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;

auto texture(RenderingDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t z) -> RID
{
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_3D);
    format->set_format(RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT);
    format->set_width(x);
    format->set_height(y);
    format->set_depth(z);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    return device.texture_create(format, view);
}

struct Program final {
    RID shader, pipeline;
};

// One program per kernel, shared by every fluid (#311).
auto program(RenderingDevice& device, bool embers, Program& out, String& error) -> bool
{
    namespace shaders = liberafx::gpu::shaders;
    return sharedCompute(device, embers ? shaders::kLbFluid3DLightEmbers : shaders::kLbFluid3DLightLight, "LiberaFX Fluid 3D light",
        out.shader, out.pipeline, error);
}

// fluid-3d-light bindings: 0 Fields, 1 Heat, 2 Embers (sampler3D), 3 EmbersOut, 4 LightGrid (images).
auto uniformSet(RenderingDevice& device, const RID& shader, const RID& sampler, const RID (&textures)[5]) -> RID
{
    auto bindings = TypedArray<RDUniform>{};
    for (auto binding = 0; binding < 5; ++binding)
    {
        auto uniform = Ref<RDUniform>{};
        uniform.instantiate();
        uniform->set_uniform_type(binding < 3 ? RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE : RenderingDevice::UNIFORM_TYPE_IMAGE);
        uniform->set_binding(binding);
        if (binding < 3) uniform->add_id(sampler);
        uniform->add_id(textures[binding]);
        bindings.append(uniform);
    }
    return device.uniform_set_create(bindings, shader, 0);
}
} // namespace

auto createLightGrid(RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings, const RID& fields, const RID& heat,
    LightGrid& out, String& error) -> bool
{
    const auto fire = settings.model == 1 && settings.light.fireStrength > 0;
    auto light = Program{}, ember = Program{};
    if (!program(device, false, light, error) || (fire && !program(device, true, ember, error))) return false;
    const auto cells = liberafx::gpu::fluid3DLightCells(settings);
    auto state = Ref<RDSamplerState>{};
    state.instantiate();
    state->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    state->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    state->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    state->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    state->set_repeat_w(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    out.sampler = device.sampler_create(state);
    out.grid = texture(device, cells[0], cells[1], cells[2]);
    // One texel each: what a kernel declares and does not use. A texture is never read and written in one dispatch.
    out.standIn = texture(device, 1, 1, 1);
    out.output = texture(device, 1, 1, 1);
    if (fire) out.embers = texture(device, cells[0], cells[1], cells[2]);
    if (out.sampler.is_valid() && out.grid.is_valid() && out.standIn.is_valid() && out.output.is_valid() && (!fire || out.embers.is_valid()))
    {
        out.lightSet = uniformSet(device, light.shader, out.sampler, {fields, heat, fire ? out.embers : out.standIn, out.output, out.grid});
        if (fire) out.emberSet = uniformSet(device, ember.shader, out.sampler, {fields, heat, out.standIn, out.embers, out.output});
    }
    if (out.lightSet.is_valid() && (!fire || out.emberSet.is_valid())) return true;
    releaseLightGrid(device, out);
    error = "Could not allocate the light grid of a Fluid 3D";
    return false;
}

auto dispatchLightGrid(RenderingDevice& device, const LightGrid& light, const liberafx::gpu::Fluid3DLightPlan& plan) -> bool
{
    auto push = PackedByteArray{};
    push.resize(sizeof(plan.grid));
    std::memcpy(push.ptrw(), plan.grid.data(), sizeof(plan.grid));
    const auto groups = [](std::uint32_t cells) { return (cells + 3) / 4; };
    auto error = String{};
    for (const auto embers : {true, false})
    {
        if (embers && (plan.embers == 0 || !light.emberSet.is_valid())) continue;
        auto kernel = Program{};
        if (!program(device, embers, kernel, error)) return false;
        const auto list = device.compute_list_begin();
        if (list < 0) return false;
        device.compute_list_bind_compute_pipeline(list, kernel.pipeline);
        device.compute_list_bind_uniform_set(list, embers ? light.emberSet : light.lightSet, 0);
        device.compute_list_set_push_constant(list, push, static_cast<std::uint32_t>(push.size()));
        device.compute_list_dispatch(list, groups(plan.cells[0]), groups(plan.cells[1]), groups(plan.cells[2]));
        device.compute_list_end();
    }
    return true;
}

void releaseLightGrid(RenderingDevice& device, LightGrid& light)
{
    for (auto* set : {&light.emberSet, &light.lightSet})
        if (set->is_valid() && device.uniform_set_is_valid(*set)) device.free_rid(*set);
    for (auto* rid : {&light.grid, &light.embers, &light.standIn, &light.output, &light.sampler})
        if (rid->is_valid()) device.free_rid(*rid);
    light = LightGrid{};
}

} // namespace liberafx::godot_adapter::fluid3d
