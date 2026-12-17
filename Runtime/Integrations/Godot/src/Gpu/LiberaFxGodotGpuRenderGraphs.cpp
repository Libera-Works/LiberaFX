// GPU Render Graph passes: the particles' (sprite, model and metaball renderers; gpu-render-graph) and a GPU ribbon's
// (#128; gpu-topology-render: Evaluate runs the Ribbon renderer's packet once per built strip point, Frame keeps the
// Normal-twisted sides of each strip continuous and writes the points back before Args and Publish).
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuTopology.h"
#include "Shaders/LiberaGpuTopologyRender.h"

#include <cmath>

namespace liberafx::godot_adapter {

namespace gpu_runtime_detail {

auto recordRenderGraph(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool
{
    const auto& resourceOwner = emitter.particleResources();
    if (!resourceOwner.renderUniforms.is_valid())
    {
        return true;
    }
    auto parameters = PackedByteArray{};
    if (parameters.resize(kLbRenderParameterBytes) != OK)
    {
        return false;
    }
    parameters.fill(0);
    auto* data = parameters.ptrw();
    putWord(data, emitter.capacity);
    putWord(data + 4, emitter.renderStride);
    putFloat(data + 8, emitter.renderTime);
    putFloat(data + 12, emitter.sizeScale);
    for (auto index = 0u; index < emitter.renderRows.size(); ++index)
    {
        putFloat(data + 16 + index * 4, emitter.renderRows[index]);
    }
    // #109: Scalability / Quality Tier in the Render Graph follow the same tier as the simulation.
    putWord(data + 144, emitter.qualityTier);
    putWord(data + 148, emitter.particleResources().drawBase()); // #278 ParticleBase
    for (auto lane = 0u; lane < 4u; ++lane) putFloat(data + 160 + lane * 4, emitter.renderProjection[lane]);
    // #249: LodFade stored as 1 - fade, 1 - progress, direction, 0 (zero = fully shown).
    putFloat(data + kLbRenderLodFadeOffset, 1.0f - emitter.lodFade[0]);
    putFloat(data + kLbRenderLodFadeOffset + 4, 1.0f - emitter.lodFade[1]);
    putFloat(data + kLbRenderLodFadeOffset + 8, emitter.lodFade[2]);
    if (device.buffer_update(resourceOwner.renderParameters, 0, kLbRenderParameterBytes, parameters) != OK)
    {
        return false;
    }
    const auto list = device.compute_list_begin();
    if (list < 0)
    {
        return false;
    }
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, resourceOwner.renderUniforms, 0);
    device.compute_list_dispatch(list, (emitter.capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    return true;
}

} // namespace gpu_runtime_detail

namespace gpu_detail {

using namespace godot;

namespace {

// gpu-topology-render push constants (std430): PointCapacity, OutputStride, Time, QualityTier, ViewRows[4] at 16,
// ViewProjection at 80, LodFade at 96 (#249). Godot requires the exact reflected size.
constexpr auto renderPushBytes = 112u;
// The Ribbon output row (GpuRenderKernel.RibbonOutputs): position 0-2, size 3-4, color 5-8, normal 9-11.
constexpr auto ribbonStride = 12u;

} // namespace

auto topologyRenderFrame(const Emitter& emitter) -> GpuTopologyRenderFrame
{
    auto frame = GpuTopologyRenderFrame{};
    frame.time = emitter.renderTime;
    frame.qualityTier = emitter.qualityTier;
    std::copy_n(emitter.renderRows.begin(), frame.viewRows.size(), frame.viewRows.begin());
    frame.projection = emitter.renderProjection;
    return frame;
}

auto createTopologyRenderPipelines(RenderingDevice& device, GpuTopologyPipelines& pipelines, String& error) -> Result
{
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuTopologyRenderEvaluate, kLbGpuTopologyRenderFrame};
    const char* names[] = {"LiberaFX GPU topology Render Evaluate", "LiberaFX GPU topology Render Frame"};
    for (auto index = 0u; index < 2u; ++index)
    {
        auto source = Ref<RDShaderSource>{};
        source.instantiate();
        source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, sources[index]);
        const auto spirv = liberafx::godot_adapter::cachedSpirv(device, source);
        if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            return fail(error, String("Godot could not compile ") + names[index] + (spirv.is_null() ? String{} :
                ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
        pipelines.renderShaders[index] = device.shader_create_from_spirv(spirv, names[index]);
        pipelines.renderPipelines[index] = pipelines.renderShaders[index].is_valid()
            ? device.compute_pipeline_create(pipelines.renderShaders[index]) : RID{};
        if (!pipelines.renderPipelines[index].is_valid())
            return fail(error, String("Godot could not create ") + names[index], Result::NotReady);
    }
    return Result::Ok;
}

auto setupTopologyRender(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology, String& error) -> Result
{
    const auto registerBytes = std::uint64_t{topology.pointCapacity} * draw.renderRegisters * 4u; // #225: register words
    const auto outputBytes = std::uint64_t{topology.pointCapacity} * ribbonStride * 4u;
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
    for (auto kernel = 0u; kernel < 2u; ++kernel)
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
    putWord(bytes + 4, ribbonStride);
    putFloat(bytes + 8, frame.time);
    putWord(bytes + 12, frame.qualityTier);
    for (auto lane = 0u; lane < 16u; ++lane) putFloat(bytes + 16 + lane * 4, frame.viewRows[lane]);
    for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 80 + lane * 4, frame.projection[lane]);
    // #249: LodFade stored as 1 - fade, 1 - progress, direction, 0 (zero = fully shown).
    putFloat(bytes + 96, 1.0f - topology.lodFade[0]);
    putFloat(bytes + 100, 1.0f - topology.lodFade[1]);
    putFloat(bytes + 104, topology.lodFade[2]);
    for (auto kernel = 0u; kernel < 2u; ++kernel)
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
