// GPU Render Graph passes: the particles' (sprite, model and metaball renderers; gpu-render-graph) and a GPU ribbon's
// (#128; gpu-topology-render: Evaluate runs the Ribbon renderer's packet once per built strip point, Frame keeps the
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
    input.outputStride = emitter.renderStride;
    input.qualityTier = emitter.qualityTier; // #109: the same tier as the simulation
    input.packetSize = static_cast<std::uint64_t>(emitter.renderPacket.size());
    input.packet = emitter.renderPacket.ptr();
    input.time = emitter.renderTime;
    input.sizeScale = emitter.sizeScale;
    input.finishTime = emitter.finish[0]; // #290
    input.finishProgress = emitter.finish[1];
    std::copy_n(emitter.renderRows.begin(), 16, input.view);
    std::copy_n(emitter.renderRows.begin() + 16, 16, input.draw);
    std::copy_n(emitter.renderProjection.begin(), 4, input.projection);
    auto buffers = gpu_detail::GpuGraphBuffers{};
    buffers.particles = resourceOwner.drawParticles(); // #250
    buffers.program = resourceOwner.renderStorage;
    buffers.custom = resourceOwner.drawCustom(); // #127 Render Particle Orientation
    buffers.outputs = resourceOwner.renderOutputs;
    buffers.outputBytes = std::uint64_t{emitter.capacity} * std::max(1u, emitter.renderStride) * 4;
    return gpu_detail::recordGraph(device, programs, input, buffers, resourceOwner.graphWork);
}

} // namespace gpu_runtime_detail

namespace gpu_detail {

using namespace godot;

namespace {

// gpu-topology-render push constants (std430): PointCapacity, OutputStride, Time, QualityTier, ViewRows[4] at 16,
// ViewProjection at 80, FinishTime and FinishProgress at 96 (#290), CurvePieces at 104 (#409). Godot requires the exact reflected size.
constexpr auto renderPushBytes = 108u;

} // namespace

auto topologyRenderFrame(const Emitter& emitter) -> GpuTopologyRenderFrame
{
    auto frame = GpuTopologyRenderFrame{};
    frame.time = emitter.renderTime;
    frame.qualityTier = emitter.qualityTier;
    frame.finish = emitter.finish;
    std::copy_n(emitter.renderRows.begin(), frame.viewRows.size(), frame.viewRows.begin());
    frame.projection = emitter.renderProjection;
    return frame;
}

auto createTopologyRenderPipelines(RenderingDevice& device, GpuTopologyPipelines& pipelines, String& error) -> Result
{
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuTopologyRenderMeasure, kLbGpuTopologyRenderEvaluate, kLbGpuTopologyRenderFrame};
    const char* names[] = {"LiberaFX GPU topology Render Measure", "LiberaFX GPU topology Render Evaluate", "LiberaFX GPU topology Render Frame"};
    for (auto index = 0u; index < pipelines.renderShaders.size(); ++index)
    {
        if (!liberafx::godot_adapter::sharedCompute(device, sources[index], names[index], pipelines.renderShaders[index], pipelines.renderPipelines[index], error))
            return Result::NotReady;
    }
    return Result::Ok;
}

auto setupTopologyRender(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, String& error) -> Result
{
    const auto registerBytes = std::uint64_t{topology.pointCapacity} * draw.renderRegisters * 4u; // #225: register words
    topology.renderStride = draw.renderStride;
    const auto outputBytes = std::uint64_t{topology.pointCapacity} * draw.renderStride * 4u;
    if (draw.renderRegisters == 0 || registerBytes > 512ull * 1024 * 1024 || outputBytes > 512ull * 1024 * 1024)
        return fail(error, "GPU ribbon Render Graph register budget exceeded", Result::InsufficientWork);
    topology.renderProgram = device.storage_buffer_create(static_cast<std::uint32_t>(draw.renderPacket.size()), draw.renderPacket);
    topology.renderRegisters = device.storage_buffer_create(static_cast<std::uint32_t>(registerBytes));
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(outputBytes)) != OK) return fail(error, "Could not stage GPU ribbon outputs", Result::InsufficientWork);
    zero.fill(0);
    topology.renderOutputs = device.storage_buffer_create(static_cast<std::uint32_t>(outputBytes), zero);
    if (!topology.renderProgram.is_valid() || !topology.renderRegisters.is_valid() || !topology.renderOutputs.is_valid())
        return fail(error, "Could not allocate GPU ribbon Render Graph buffers", Result::InsufficientWork);
    for (auto kernel = 0u; kernel < pipelines.renderShaders.size(); ++kernel)
    {
        auto bindings = TypedArray<RDUniform>{};
        for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, topology.points},
                 {1, topology.counters}, {2, topology.renderProgram}, {3, topology.renderRegisters}, {4, topology.renderOutputs}})
            bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
        topology.renderUniforms[kernel] = device.uniform_set_create(bindings, pipelines.renderShaders[kernel], 0);
        if (!topology.renderUniforms[kernel].is_valid())
            return fail(error, "Could not bind GPU ribbon Render Graph buffers", Result::NotReady);
    }
    return Result::Ok;
}

void recordTopologyRender(RenderingDevice& device, std::int64_t list, const GpuTopologyPipelines& pipelines,
    const GpuTopologyRenderFrame& frame, const GpuTopologyResources& topology)
{
    auto push = PackedByteArray{};
    if (push.resize(renderPushBytes) != OK) return;
    push.fill(0);
    auto* bytes = push.ptrw();
    putWord(bytes, topology.pointCapacity);
    putWord(bytes + 4, topology.renderStride);
    putFloat(bytes + 8, frame.time);
    putWord(bytes + 12, frame.qualityTier);
    for (auto lane = 0u; lane < 16u; ++lane) putFloat(bytes + 16 + lane * 4, frame.viewRows[lane]);
    for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 80 + lane * 4, frame.projection[lane]);
    for (auto lane = 0u; lane < 2u; ++lane) putFloat(bytes + 96 + lane * 4, frame.finish[lane]);
    putWord(bytes + 104, topology.curvePieces);
    for (auto kernel = 0u; kernel < pipelines.renderShaders.size(); ++kernel)
    {
        device.compute_list_bind_compute_pipeline(list, pipelines.renderPipelines[kernel]);
        device.compute_list_bind_uniform_set(list, topology.renderUniforms[kernel], 0);
        device.compute_list_set_push_constant(list, push, renderPushBytes);
        device.compute_list_dispatch(list, (topology.pointCapacity + 63u) / 64u, 1, 1);
        device.compute_list_add_barrier(list);
    }
}

void releaseTopologyRender(RenderingDevice& device, GpuTopologyResources& topology)
{
    // Godot frees a uniform set with any resource it references: free only live sets.
    for (auto& uniforms : topology.renderUniforms)
    {
        if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
        uniforms = RID{};
    }
    for (auto* resource : {&topology.renderProgram, &topology.renderRegisters, &topology.renderOutputs})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
}

} // namespace gpu_detail

} // namespace liberafx::godot_adapter
