// #574 the instances of sprites and models (LiberaFxGodotGpuInstances.h).
#include "LiberaFxGodotGpuInstances.h"
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuRenderGraph.h"
#include "Shaders/LiberaGpuRenderGraphBatch.h"
#include "Shaders/LiberaGpuSpriteInstances.h"

#include <algorithm>

namespace liberafx::godot_adapter::gpu_detail {
using namespace godot;

using namespace gpu::shaders;

void spriteInstanceRows(gpu_work::InstancesInput& input, const float* effectToHost)
{
    std::copy(effectToHost, effectToHost + 12, input.rows[0]);
    input.rows[3][0] = input.rows[4][1] = 1.0f;
    input.rows[5][2] = sprites::quadNormalSign(effectToHost);
}

auto recordInstances(RenderingDevice& device, const GpuWorkPrograms& programs, gpu_work::Module module, const gpu_work::InstancesInput& input,
    const GpuInstanceBuffers& buffers, GpuKeptBuffers& kept, std::int64_t* open) -> bool
{
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    const auto indirect = buffers.groups.is_valid() ? gpu_work::IndirectGroups{5, buffers.groupsOffset} : gpu_work::IndirectGroups{};
    const auto names = gpu_work::InstanceBuffers{0, 1, 2, 3, 4};
    if (module == gpu_work::Module::SpriteInstances)
    {
        kept.lend(module, GpuSpriteSlot::Custom, std::uint64_t{buffers.room} * gpu::kLbSpriteChannelsBytes, buffers.channels);
        kept.lend(module, GpuSpriteSlot::DrawnSlots, std::uint64_t{buffers.room} * 4, buffers.drawnSlots);
        gpu_work::addSpriteInstances(builder, input, names, indirect);
    }
    else gpu_work::addModelInstances(builder, input, names, indirect);
    const RID given[]{buffers.particles, buffers.outputs, buffers.order, buffers.instances, buffers.timeline, buffers.groups};
    auto unused = RID{};
    return recordGpuWork(device, programs, builder.view(), given, 6, kept, gpu_work::kLbUnbound, unused, open);
}

auto reserveGraph(RenderingDevice& device, GpuKeptBuffers& kept, std::uint32_t count, std::uint32_t registers) -> bool
{
    const auto words = std::uint64_t{count} * registers;
    if (words > 256ull * 1024 * 1024) return false; // as addRenderGraph
    const auto buffer = kept.get(device, gpu_work::Module::RenderGraph, GpuRenderSlot::Registers, 4, static_cast<std::uint32_t>(words));
    kept.lend(gpu_work::Module::RenderGraphBatch, GpuRenderBatchSlot::Registers, words * 4, buffer);
    return buffer.is_valid();
}

auto recordGraph(RenderingDevice& device, const GpuWorkPrograms& programs, const gpu_work::RenderGraphInput& input, const GpuGraphBuffers& buffers,
    GpuKeptBuffers& kept) -> bool
{
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    const auto batch = buffers.segments.is_valid();
    if (batch) kept.lend(gpu_work::Module::RenderGraphBatch, GpuRenderBatchSlot::Outputs, buffers.outputBytes, buffers.outputs);
    else kept.lend(gpu_work::Module::RenderGraph, GpuRenderSlot::Outputs, buffers.outputBytes, buffers.outputs);
    auto names = gpu_work::RenderGraphBuffers{0, 1};
    if (batch)
    {
        names.segments = 2;
        names.segmentOf = 3;
    }
    if (gpu_work::addRenderGraph(builder, input, names) == gpu_work::kLbUnbound) return false;
    const RID given[]{buffers.particles, buffers.program, buffers.segments, buffers.segmentOf};
    auto unused = RID{};
    return recordGpuWork(device, programs, builder.view(), given, 4, kept, gpu_work::kLbUnbound, unused);
}

} // namespace liberafx::godot_adapter::gpu_detail
