// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): SpawnState and PrepareSpawn on Godot.
#include "LiberaFxGodotGpuEventSpawn.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuParticle.h"
#include "liberafx/gpu/LbGpuEventSpawn.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
namespace event_spawn = liberafx::gpu::event_spawn;

auto GpuEventSpawnPipeline::create(RenderingDevice& device, String& error) -> Result
{
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, liberafx::gpu::shaders::kLbGpuParticlePrepareSpawn);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(device, source);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
        return fail(error, String("Godot could not compile PrepareSpawn") + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    shader = device.shader_create_from_spirv(spirv, "LiberaFX GPU PrepareSpawn");
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    if (!pipeline.is_valid()) return fail(error, "Godot could not create PrepareSpawn", Result::NotReady);
    return Result::Ok;
}

void GpuEventSpawnPipeline::release(RenderingDevice& device)
{
    if (pipeline.is_valid()) device.free_rid(pipeline);
    if (shader.is_valid()) device.free_rid(shader);
    pipeline = shader = RID{};
}

auto prepareEventSpawnPipeline(RenderingDevice& device, GpuEventSpawnPipeline& pipeline, const std::vector<Emitter>& emitters,
    const std::vector<EmitterTemplate>& templates, String& error) -> Result
{
    const auto spawns = [](const EmitterConfig& config) { return config.eventSpawnPerEvent != 0; };
    const auto any = std::any_of(emitters.begin(), emitters.end(), spawns) ||
        std::any_of(templates.begin(), templates.end(), [&](const auto& definition) {
            return std::any_of(definition.emitters.begin(), definition.emitters.end(), spawns); });
    return any && !pipeline.ready() ? pipeline.create(device, error) : Result::Ok;
}

auto createSpawnState(RenderingDevice& device, const Emitter& emitter) -> RID
{
    const auto state = emitter.eventSpawnPerEvent != 0
        ? event_spawn::initialState(emitter.eventSpawnSet, emitter.eventSpawnPerEvent) : event_spawn::State{};
    auto bytes = PackedByteArray{};
    bytes.resize(static_cast<std::int64_t>(sizeof(state)));
    std::memcpy(bytes.ptrw(), state.data(), sizeof(state));
    return device.storage_buffer_create(static_cast<std::uint32_t>(sizeof(state)), bytes);
}

auto recordPrepareSpawn(RenderingDevice& device, std::int64_t list, const GpuEventSpawnPipeline& pipeline, Emitter& emitter,
    EmitterResources& resourceOwner, PackedByteArray& parameters, std::uint32_t count, const RID& interpreterPipeline) -> bool
{
    if (emitter.eventSpawnPerEvent == 0 || !pipeline.ready() || !pipeline.standIns || !resourceOwner.spawnState.is_valid() ||
        !interpreterPipeline.is_valid() || !resourceOwner.kernelResources[0].storage.is_valid())
        return false;
    // The set follows the World Field buffer (a regrown buffer frees the old set with it).
    if (!resourceOwner.prepareSpawnUniforms.is_valid() || !device.uniform_set_is_valid(resourceOwner.prepareSpawnUniforms))
        resourceOwner.prepareSpawnUniforms = gpu_runtime_detail::createKernelUniforms(device, pipeline.shader, pipeline.fieldSampler,
            pipeline.emptyField, *pipeline.standIns, resourceOwner, resourceOwner.kernelResources[0].storage);
    if (!resourceOwner.prepareSpawnUniforms.is_valid()) return false;
    const auto take = emitter.eventSpawnTake ? event_spawn::kLbEventSpawnTakeEvents : 0u;
    emitter.eventSpawnTake = false;
    auto* words = parameters.ptrw();
    const auto spawnCount = count | take;
    std::memcpy(words + 8, &spawnCount, 4);
    device.compute_list_bind_compute_pipeline(list, pipeline.pipeline);
    device.compute_list_bind_uniform_set(list, resourceOwner.prepareSpawnUniforms, 0);
    device.compute_list_set_push_constant(list, parameters, gpu_runtime_detail::kLbPushConstantBytes);
    device.compute_list_dispatch(list, 1, 1, 1);
    device.compute_list_add_barrier(list);
    device.compute_list_bind_compute_pipeline(list, interpreterPipeline);
    const auto fromState = event_spawn::kLbEventSpawnFromState;
    std::memcpy(words + 8, &fromState, 4);
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
