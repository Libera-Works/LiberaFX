// Custom Topology on GPU particles in Godot (custom-topology-plan), as Unreal's and Unity's
// LiberaGpuTopology: Rank orders the live particles by birth, Evaluate runs the rule graph (a
// Render-stage register packet of the shared interpreter) once per particle, and Build writes one
// two-point strip per link into the GpuTopology buffers. Args, Publish and the draw are GpuTopology's.
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuTopology.h"
#include "Shaders/LiberaGpuTopologyCustom.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>

#include <cmath>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

constexpr auto maxInputs = 32u;
// The std140 Parameters block of GpuTopologyCustom: ten words, Layout at 16, Tint at 64, Inputs at 80.
// ... then PointRows[3] (#92: simulation space -> effect world) after the inputs.
// Layout (std140): words 0..9, WidthScale / FilterLength / Time at 40, Uv at 64, Tint at 80, Inputs at 96,
// then PointRows.
constexpr auto parameterBytes = 96u + maxInputs * 16u + 48u;

} // namespace

auto createCustomPipelines(RenderingDevice& device, GpuTopologyPipelines& pipelines, String& error) -> Result
{
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuTopologyCustomRank, kLbGpuTopologyCustomEvaluate, kLbGpuTopologyCustomBuild};
    const char* names[] = {"LiberaFX GPU topology Custom Rank", "LiberaFX GPU topology Custom Evaluate", "LiberaFX GPU topology Custom Build"};
    for (auto index = 0u; index < 3u; ++index)
    {
        auto source = Ref<RDShaderSource>{};
        source.instantiate();
        source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, sources[index]);
        const auto spirv = liberafx::godot_adapter::cachedSpirv(device, source);
        if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            return fail(error, String("Godot could not compile ") + names[index] + (spirv.is_null() ? String{} :
                ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
        pipelines.customShaders[index] = device.shader_create_from_spirv(spirv, names[index]);
        pipelines.customPipelines[index] = pipelines.customShaders[index].is_valid()
            ? device.compute_pipeline_create(pipelines.customShaders[index]) : RID{};
        if (!pipelines.customPipelines[index].is_valid())
            return fail(error, String("Godot could not create ") + names[index], Result::NotReady);
    }
    return Result::Ok;
}

auto setupCustom(RenderingDevice& device, const GpuTopologyPipelines& pipelines, const RID& particles, std::uint32_t capacity,
    const GpuTopologyDraw& draw, GpuTopologyResources& topology, String& error) -> Result
{
    const auto registerBytes = std::uint64_t{capacity} * draw.customRegisters * 4u; // #225: register words
    if (draw.customRegisters == 0 || registerBytes > 512ull * 1024 * 1024)
        return fail(error, "GPU Custom Topology register budget exceeded", Result::InsufficientWork);
    topology.customProgram = device.storage_buffer_create(static_cast<std::uint32_t>(draw.customPacket.size()), draw.customPacket);
    topology.customRegisters = device.storage_buffer_create(static_cast<std::uint32_t>(registerBytes));
    topology.customRanks = device.storage_buffer_create((2u * capacity + 1u) * 4u);
    topology.customOutputs = device.storage_buffer_create(capacity * draw.customStride * 4u);
    topology.customParameters = device.uniform_buffer_create(parameterBytes);
    if (!topology.customProgram.is_valid() || !topology.customRegisters.is_valid() || !topology.customRanks.is_valid() ||
        !topology.customOutputs.is_valid() || !topology.customParameters.is_valid())
        return fail(error, "Could not allocate GPU Custom Topology buffers", Result::InsufficientWork);
    for (auto kernel = 0u; kernel < 3u; ++kernel)
    {
        auto bindings = TypedArray<RDUniform>{};
        for (const auto& [binding, resource] : std::initializer_list<std::pair<std::int32_t, RID>>{{0, particles},
                 {1, topology.customProgram}, {2, topology.customRegisters}, {3, topology.customRanks}, {4, topology.customOutputs},
                 {5, topology.points}, {6, topology.segments}, {7, topology.counters}})
            bindings.append(gpu_runtime_detail::storageUniform(binding, resource));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(8);
        parameters->add_id(topology.customParameters);
        bindings.append(parameters);
        topology.customUniforms[kernel] = device.uniform_set_create(bindings, pipelines.customShaders[kernel], 0);
        if (!topology.customUniforms[kernel].is_valid()) return fail(error, "Could not bind GPU Custom Topology buffers", Result::NotReady);
    }
    return Result::Ok;
}

auto updateCustom(RenderingDevice& device, std::uint32_t capacity, float time, const GpuTopologyDraw& draw,
    GpuTopologyResources& topology) -> bool
{
    auto parameters = PackedByteArray{};
    if (parameters.resize(parameterBytes) != OK) return false;
    parameters.fill(0);
    auto* bytes = parameters.ptrw();
    const std::uint32_t words[] = {capacity, topology.pointCapacity, topology.pointCapacity, draw.customStride,
        draw.customLinkTo, draw.customWidth, draw.customColor, (draw.customWrap ? 1u : 0u) | (draw.links != 0 ? 2u : 0u),
        draw.uvMode, static_cast<std::uint32_t>(draw.customInputs.size())};
    for (auto index = 0u; index < 10u; ++index) putWord(bytes + index * 4u, words[index]);
    const float floats[] = {draw.width, draw.filterLength, time};
    for (auto index = 0u; index < 3u; ++index) putFloat(bytes + 40u + index * 4u, floats[index]);
    for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 64u + lane * 4u, draw.uv[lane]);
    for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 80u + lane * 4u, draw.tint[lane]);
    for (auto input = std::size_t{}; input < draw.customInputs.size() && input < maxInputs; ++input)
        for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 96u + input * 16u + lane * 4u, draw.customInputs[input][lane]);
    for (auto lane = 0u; lane < 12u; ++lane) putFloat(bytes + 96u + maxInputs * 16u + lane * 4u, topology.pointsToEffect[lane]);
    return device.buffer_clear(topology.customRanks, 0, (2u * capacity + 1u) * 4u) == OK &&
        device.buffer_update(topology.customParameters, 0, parameterBytes, parameters) == OK;
}

void recordCustom(RenderingDevice& device, std::int64_t list, const GpuTopologyPipelines& pipelines, std::uint32_t capacity,
    const GpuTopologyResources& topology)
{
    for (auto kernel = 0u; kernel < 3u; ++kernel)
    {
        device.compute_list_bind_compute_pipeline(list, pipelines.customPipelines[kernel]);
        device.compute_list_bind_uniform_set(list, topology.customUniforms[kernel], 0);
        device.compute_list_dispatch(list, (capacity + 63u) / 64u, 1, 1);
        device.compute_list_add_barrier(list);
    }
}

void releaseCustom(RenderingDevice& device, GpuTopologyResources& topology)
{
    for (auto& uniforms : topology.customUniforms)
    {
        if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
        uniforms = RID{};
    }
    for (auto* resource : {&topology.customProgram, &topology.customRegisters, &topology.customRanks, &topology.customOutputs,
             &topology.customParameters})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
}

} // namespace liberafx::godot_adapter::gpu_detail
