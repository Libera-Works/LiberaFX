#include "LiberaFxGodotFluid3DLight.h"
#include "../Gpu/LiberaFxGodotGpuWork.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>

namespace liberafx::godot_adapter::fluid3d {
struct LightWork final {
    gpu_detail::GpuWorkPrograms programs;
    gpu_detail::GpuKeptBuffers kept;
    gpu_work::Builder builder;
    gpu_work::Fluid3DLightTextures textures;
    godot::RID given[6], sampler, unread, unwritten;
};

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

} // namespace

auto createLightGrid(RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings, const RID& fields, const RID& heat,
    LightGrid& out, String& error) -> bool
{
    const auto fire = settings.model == 1 && settings.light.fireStrength > 0;
    out.work = std::make_shared<LightWork>();
    auto& work = *out.work;
    // Fluid3DLight.shader.json: kernel 0 Embers, 1 Light.
    if (work.programs.create(device, gpu_work::Module::Fluid3DLight, error, fire ? 3u : 2u) != Result::Ok)
    {
        out = LightGrid{};
        return false;
    }
    const auto cells = liberafx::gpu::fluid3DLightCells(settings);
    auto state = Ref<RDSamplerState>{};
    state.instantiate();
    state->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    state->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
    state->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    state->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    state->set_repeat_w(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
    work.sampler = work.kept.sampler = device.sampler_create(state);
    out.grid = texture(device, cells[0], cells[1], cells[2]);
    // One texel each: what a kernel declares and does not use. A texture is never read and written in one dispatch.
    work.unread = texture(device, 1, 1, 1);
    work.unwritten = texture(device, 1, 1, 1);
    if (fire) out.embers = texture(device, cells[0], cells[1], cells[2]);
    if (work.sampler.is_valid() && out.grid.is_valid() && work.unread.is_valid() && work.unwritten.is_valid() && (!fire || out.embers.is_valid()))
    {
        const RID given[]{fields, heat, out.grid, work.unread, work.unwritten, out.embers};
        for (auto index = 0; index < 6; ++index) work.given[index] = given[index];
        work.textures.fields = 0;
        work.textures.heat = 1;
        work.textures.grid = 2;
        work.textures.unread = 3;
        work.textures.unwritten = 4;
        if (fire) work.textures.embers = 5;
        return true;
    }
    releaseLightGrid(device, out);
    error = "Could not allocate the light grid of a Fluid 3D";
    return false;
}

auto dispatchLightGrid(RenderingDevice& device, const LightGrid& light, const liberafx::gpu::Fluid3DLightPlan& plan) -> bool
{
    if (!light.work) return false;
    auto& work = *light.work;
    work.builder.reset();
    auto unused = RID{};
    return gpu_work::addFluid3DLight(work.builder, plan, work.textures) &&
        gpu_detail::recordGpuWork(device, work.programs, work.builder.view(), work.given, 6, work.kept, gpu_work::kLbUnbound, unused);
}

void releaseLightGrid(RenderingDevice& device, LightGrid& light)
{
    if (light.work)
    {
        light.work->kept.release(device);
        for (const auto& rid : {light.work->unread, light.work->unwritten, light.work->sampler})
            if (rid.is_valid()) device.free_rid(rid);
    }
    for (const auto& rid : {light.grid, light.embers})
        if (rid.is_valid()) device.free_rid(rid);
    light = LightGrid{};
}

} // namespace liberafx::godot_adapter::fluid3d
