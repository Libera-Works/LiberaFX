// GPU Render Graph passes: the particles' (sprite, model and metaball renderers; gpu-render-graph) and a GPU ribbon's
// (#128, #574; a list of Core, addTopologyRender: Evaluate runs the Ribbon renderer's packet once per built strip point, Frame keeps the
// Normal-twisted sides of each strip continuous and writes the points back before Args and Publish).
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuInstances.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuTopology.h"
#include "Shaders/LiberaGpuTopologyRender.h"

#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter {

namespace gpu_runtime_detail {

auto recordRenderGraph(RenderingDevice& device, const gpu_detail::GpuWorkPrograms& programs, Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    if (!resourceOwner.renderStorage.is_valid()) return true;
    auto input = gpu_work::RenderGraphInput{};
    input.count = emitter.capacity;
    input.particleBase = resourceOwner.drawBase(); // #278
    input.particleLayout = emitter.particleLayout;
    input.outputStride = emitter.renderStride;
    input.qualityTier = emitter.qualityTier; // #109: the same tier as the simulation
    input.packetSize = static_cast<std::uint64_t>(emitter.renderPacket.size());
    input.packet = emitter.renderPacket.ptr();
    input.time = emitter.renderTime;
    input.sizeScale = emitter.sizeScale;
    input.finishTime = emitter.finish[0]; // #290
    input.finishProgress = emitter.finish[1];
    std::copy(emitter.clock.begin(), emitter.clock.end(), input.clock);
    std::copy_n(emitter.renderRows.begin(), 16, input.view);
    std::copy_n(emitter.renderRows.begin() + 16, 16, input.draw);
    std::copy_n(emitter.renderProjection.begin(), 4, input.projection);
    auto buffers = gpu_detail::GpuGraphBuffers{};
    buffers.particles = resourceOwner.drawParticles(); // #250
    buffers.program = resourceOwner.renderStorage;
    buffers.outputs = resourceOwner.renderOutputs;
    buffers.outputBytes = std::uint64_t{emitter.capacity} * std::max(1u, emitter.renderStride) * 4;
    return gpu_detail::recordGraph(device, programs, input, buffers, resourceOwner.graphWork);
}

} // namespace gpu_runtime_detail

namespace gpu_detail {

using namespace godot;

auto topologyRenderFrame(const Emitter& emitter) -> GpuTopologyRenderFrame
{
    auto frame = GpuTopologyRenderFrame{};
    frame.time = emitter.renderTime;
    frame.clock = emitter.clock;
    frame.qualityTier = emitter.qualityTier;
    frame.finish = emitter.finish;
    std::copy_n(emitter.renderRows.begin(), frame.viewRows.size(), frame.viewRows.begin());
    frame.projection = emitter.renderProjection;
    return frame;
}

auto setupTopologyRender(RenderingDevice& device, const GpuTopologyDraw& draw, GpuTopologyResources& topology, String& error) -> Result
{
    constexpr auto most = std::uint64_t{512} * 1024 * 1024;
    if (draw.renderRegisters == 0 || std::uint64_t{topology.pointCapacity} * draw.renderRegisters * 4u > most || // #225: register words
        std::uint64_t{topology.pointCapacity} * draw.renderStride * 4u > most)
        return fail(error, "GPU ribbon Render Graph register budget exceeded", Result::InsufficientWork);
    topology.renderRegisters = draw.renderRegisters;
    topology.renderStride = draw.renderStride;
    topology.renderProgram = device.storage_buffer_create(static_cast<std::uint32_t>(draw.renderPacket.size()), draw.renderPacket);
    return topology.renderProgram.is_valid() && reserveTopologyRender(device, topology, topology.work) ? Result::Ok : fail(error, "Could not allocate GPU ribbon Render Graph buffers", Result::InsufficientWork);
}

auto reserveTopologyRender(RenderingDevice& device, const GpuTopologyResources& topology, GpuKeptBuffers& work) -> bool
{
    using Slot = gpu::shaders::GpuTopologyRenderSlot;
    constexpr auto module = gpu_work::Module::TopologyRender;
    return work.get(device, module, Slot::Registers, 4, topology.pointCapacity * topology.renderRegisters).is_valid() &&
        work.get(device, module, Slot::Outputs, 4, topology.pointCapacity * topology.renderStride).is_valid();
}

auto recordTopologyRender(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyRenderFrame& frame,
    const GpuTopologyResources& topology, const RID& points, GpuKeptBuffers& work) -> bool
{
    auto input = gpu_work::TopologyRenderInput{};
    input.pointCapacity = topology.pointCapacity;
    input.outputStride = topology.renderStride;
    input.program = 2;
    input.registers = topology.renderRegisters;
    input.qualityTier = frame.qualityTier;
    input.curvePieces = topology.curvePieces;
    input.valueRows = topology.valueRows;
    input.time = frame.time;
    input.finishTime = frame.finish[0];
    input.finishProgress = frame.finish[1];
    std::copy(frame.clock.begin(), frame.clock.end(), input.clock);
    std::copy(frame.viewRows.begin(), frame.viewRows.end(), &input.view[0][0]);
    std::copy(frame.projection.begin(), frame.projection.end(), input.projection);
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    gpu_work::addTopologyRender(builder, input, 0, 1);
    const RID given[]{points, topology.counters, topology.renderProgram};
    auto unused = RID{};
    return recordGpuWork(device, pipelines.programs, builder.view(), given, 3, work, gpu_work::kLbUnbound, unused);
}

} // namespace gpu_detail

} // namespace liberafx::godot_adapter
