// GPU constraint solver in Godot. See LiberaFxGodotGpuConstraints.h.
#include "LiberaFxGodotGpuConstraints.h"
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuConstraint.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

// The gpu-constraint push constant block (std430, 24 x 4 bytes): Capacity, SpawnTotal, CustomStride,
// IdOffset, PrevOffset, RestOffset, InvMassOffset, Pattern, Strand, Width, Bend, Pass (uint), DeltaTime,
// SubstepTime, Compliance, BendCompliance, Damping, BreakStretch, Relaxation (float), Iterations, Substeps,
// Reserved0, Reserved1, Reserved2 (uint). Godot requires the size to equal the reflected block exactly.
constexpr auto constraintPushBytes = 96u;

auto compile(RenderingDevice& device, const char* source, const char* name, RID& shader, RID& pipeline, String& error) -> Result
{
    auto object = Ref<RDShaderSource>{};
    object.instantiate();
    object->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, source);
    const auto spirv = device.shader_compile_spirv_from_source(object);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
    {
        return fail(error, String("Godot could not compile ") + name + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    }
    shader = device.shader_create_from_spirv(spirv, name);
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    return pipeline.is_valid() ? Result::Ok : fail(error, String("Godot could not create ") + name, Result::NotReady);
}

auto constants(const GpuConstraintConfig& c, const GpuConstraintStep& step, float deltaTime, std::uint32_t pass) -> PackedByteArray
{
    auto bytes = PackedByteArray{};
    if (bytes.resize(constraintPushBytes) != OK) return bytes;
    bytes.fill(0);
    auto* data = bytes.ptrw();
    const std::uint32_t words[] = {step.capacity, step.spawnTotal, step.customStride, c.idOffset, c.prevOffset, c.restOffset,
        c.invMassOffset, c.pattern, c.strand, c.width, c.bend ? 1u : 0u, pass};
    for (auto index = 0u; index < 12u; ++index) putWord(data + index * 4, words[index]);
    const float reals[] = {deltaTime, c.substeps ? deltaTime / static_cast<float>(c.substeps) : deltaTime, c.compliance,
        c.bendCompliance, c.damping, c.breakStretch, 1.5f}; // Relaxation = GpuConstraints.Relaxation
    for (auto index = 0u; index < 7u; ++index) putFloat(data + 48 + index * 4, reals[index]);
    putWord(data + 76, c.iterations);
    putWord(data + 80, c.substeps); // then Reserved0-2 (zero)
    return bytes;
}

void dispatch(RenderingDevice& device, std::int64_t list, const GpuConstraintPipelines& pipelines,
    const GpuConstraintResources& resources, GpuConstraintPipelines::Kernel kernel, const PackedByteArray& push,
    std::uint32_t capacity)
{
    device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[kernel]);
    device.compute_list_bind_uniform_set(list, resources.uniforms[kernel], 0);
    device.compute_list_set_push_constant(list, push, constraintPushBytes);
    device.compute_list_dispatch(list, (capacity + 63u) / 64u, 1, 1);
    device.compute_list_add_barrier(list);
}

} // namespace

auto gpuConstraintSpawnTotal(std::uint32_t previousTotal, std::uint32_t spawnStart, std::uint32_t spawnCount,
    std::uint32_t capacity) -> std::uint32_t
{
    if (capacity == 0) return previousTotal;
    auto total = previousTotal + spawnCount;
    const auto cursor = (spawnStart % capacity + spawnCount) % capacity;
    if (total % capacity != cursor) total += (cursor + capacity - total % capacity) % capacity;
    return total;
}

auto GpuConstraintPipelines::create(RenderingDevice& device, String& error) -> Result
{
    if (ready()) return Result::Ok;
    using namespace liberafx::gpu::shaders;
    const char* sources[] = {kLbGpuConstraintBegin, kLbGpuConstraintSolve, kLbGpuConstraintFinish};
    const char* names[] = {"GPU constraint Begin", "GPU constraint Solve", "GPU constraint Finish"};
    for (auto index = 0u; index < Count; ++index)
    {
        const auto result = compile(device, sources[index], names[index], shaders[index], pipelines[index], error);
        if (result != Result::Ok) return result;
    }
    return Result::Ok;
}

void GpuConstraintPipelines::release(RenderingDevice& device)
{
    for (auto index = 0u; index < Count; ++index)
    {
        if (pipelines[index].is_valid()) device.free_rid(pipelines[index]);
        if (shaders[index].is_valid()) device.free_rid(shaders[index]);
        pipelines[index] = shaders[index] = RID{};
    }
}

auto setupConstraints(RenderingDevice& device, const GpuConstraintPipelines& pipelines, const RID& particles,
    const RID& customData, std::uint32_t capacity, GpuConstraintResources& out, String& error) -> Result
{
    if (!pipelines.ready() || !particles.is_valid() || !customData.is_valid())
        return fail(error, "GPU constraint pipelines or particle storage are not ready", Result::NotReady);
    const auto bytes = std::uint64_t{std::max(capacity, 1u)} * 5u * 16u;
    if (bytes > std::numeric_limits<std::uint32_t>::max())
        return fail(error, "GPU constraint scratch exceeds the storage limit", Result::InsufficientWork);
    out.positions = device.storage_buffer_create(static_cast<std::uint32_t>(bytes));
    if (!out.positions.is_valid()) return fail(error, "Could not allocate GPU constraint scratch", Result::InsufficientWork);
    for (auto kernel = 0u; kernel < GpuConstraintPipelines::Count; ++kernel)
    {
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(gpu_runtime_detail::storageUniform(0, particles));
        bindings.append(gpu_runtime_detail::storageUniform(1, customData));
        bindings.append(gpu_runtime_detail::storageUniform(2, out.positions));
        out.uniforms[kernel] = device.uniform_set_create(bindings, pipelines.shaders[kernel], 0);
        if (!out.uniforms[kernel].is_valid()) return fail(error, "Could not bind GPU constraint buffers", Result::NotReady);
    }
    return Result::Ok;
}

void recordConstraintBegin(RenderingDevice& device, std::int64_t list, const GpuConstraintPipelines& pipelines,
    const GpuConstraintConfig& config, const GpuConstraintResources& resources, const GpuConstraintStep& step)
{
    if (!config.enabled || step.capacity == 0 || step.customStride == 0) return;
    const auto push = constants(config, step, 0.0f, 0u);
    if (push.size() != constraintPushBytes) return;
    dispatch(device, list, pipelines, resources, GpuConstraintPipelines::Begin, push, step.capacity);
}

void recordConstraintSolve(RenderingDevice& device, std::int64_t list, const GpuConstraintPipelines& pipelines,
    const GpuConstraintConfig& config, const GpuConstraintResources& resources, const GpuConstraintStep& step)
{
    const auto passes = config.passes();
    if (passes == 0 || step.capacity == 0 || step.customStride == 0) return;
    for (auto pass = 0u; pass <= passes; ++pass)
    {
        const auto push = constants(config, step, step.deltaTime, pass);
        if (push.size() != constraintPushBytes) return;
        dispatch(device, list, pipelines, resources, pass < passes ? GpuConstraintPipelines::Solve : GpuConstraintPipelines::Finish,
            push, step.capacity);
    }
}

void releaseConstraints(RenderingDevice& device, GpuConstraintResources& resources)
{
    // Godot frees a uniform set with any resource it references: free only live sets.
    for (auto& uniforms : resources.uniforms)
    {
        if (uniforms.is_valid() && device.uniform_set_is_valid(uniforms)) device.free_rid(uniforms);
        uniforms = RID{};
    }
    if (resources.positions.is_valid()) device.free_rid(resources.positions);
    resources.positions = RID{};
}

} // namespace liberafx::godot_adapter::gpu_detail
