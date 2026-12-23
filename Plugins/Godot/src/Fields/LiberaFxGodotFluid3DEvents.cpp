#include "LiberaFxGodotFluid3DEvents.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "LiberaFluid3DSurfaceEventsShader.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <cstring>

namespace liberafx::godot_adapter::fluid3d {
namespace {
using namespace godot;

auto program(RenderingDevice& device, RID& shader, RID& pipeline, String& error) -> bool
{
    return sharedCompute(device, liberafx::gpu::shaders::kLbFluid3DSurfaceEvents, "LiberaFX Fluid 3D surface events", shader, pipeline, error);
}

auto storage(int binding, const RID& buffer) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(buffer);
    return uniform;
}
} // namespace

auto createSurfaceEvents(RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings, const RID& published,
    const std::vector<SurfaceEventsConfig>& configs, SurfaceEventsList& out, String& error) -> bool
{
    out.clear();
    if (configs.empty()) return true;
    auto shader = RID{}, pipeline = RID{};
    if (!program(device, shader, pipeline, error)) return false;
    const auto bytes = liberafx::gpu::fluid3DEventPoints(settings) * liberafx::gpu::kLbGpuParticleStrideBytes;
    auto zero = PackedByteArray{};
    if (zero.resize(bytes) != OK)
    {
        error = "Could not allocate the spray of a Fluid 3D";
        return false;
    }
    zero.fill(0);
    for (const auto& config : configs)
    {
        auto item = std::make_shared<SurfaceEvents>();
        out.push_back(item);
        item->config = config;
        item->records = device.storage_buffer_create(bytes, zero);
        if (item->records.is_valid())
        {
            auto bindings = TypedArray<RDUniform>{};
            bindings.append(storage(0, published));
            bindings.append(storage(1, item->records));
            item->uniforms = device.uniform_set_create(bindings, shader, 0);
        }
        if (!item->uniforms.is_valid())
        {
            releaseSurfaceEvents(device, out);
            error = "Could not allocate the spray of a Fluid 3D";
            return false;
        }
        item->source.config = config.publish;
        item->source.records = item->records;
    }
    return true;
}

auto dispatchSurfaceEvents(RenderingDevice& device, const SurfaceEvents& item, const liberafx::gpu::Fluid3DSettings& settings,
    const liberafx::gpu::Fluid3DEventConstants& constants) -> bool
{
    auto shader = RID{}, pipeline = RID{};
    auto error = String{};
    if (!program(device, shader, pipeline, error)) return false;
    auto push = PackedByteArray{};
    push.resize(sizeof(constants));
    std::memcpy(push.ptrw(), &constants, sizeof(constants));
    const auto blocks = liberafx::gpu::fluid3DEventBlocks(settings);
    const auto groups = [](std::uint32_t threads) { return (threads + 3) / 4; };
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, item.uniforms, 0);
    device.compute_list_set_push_constant(list, push, static_cast<std::uint32_t>(push.size()));
    device.compute_list_dispatch(list, groups(blocks[0]), groups(blocks[1]), groups(blocks[2]));
    device.compute_list_end();
    return true;
}

void releaseSurfaceEvents(RenderingDevice& device, SurfaceEventsList& items)
{
    for (auto& item : items)
    {
        gpu_detail::releaseFluidPointSet(device, item->source);
        if (item->uniforms.is_valid() && device.uniform_set_is_valid(item->uniforms)) device.free_rid(item->uniforms);
        if (item->records.is_valid()) device.free_rid(item->records);
        item->uniforms = item->records = RID{};
    }
    items.clear();
}

} // namespace liberafx::godot_adapter::fluid3d
