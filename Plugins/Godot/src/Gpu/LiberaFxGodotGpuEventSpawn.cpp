// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): SpawnState and PrepareSpawn on Godot.
#include "LiberaFxGodotGpuEventSpawn.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuParticle.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
namespace event_spawn = liberafx::gpu::event_spawn;

auto GpuEventSpawnPipeline::create(RenderingDevice& device, String& error) -> Result
{
    return liberafx::godot_adapter::sharedCompute(device, liberafx::gpu::shaders::kLbGpuParticlePrepareSpawn, "LiberaFX GPU PrepareSpawn", shader, pipeline, error)
        ? Result::Ok : Result::NotReady;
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
    if (emitter.eventSpawnPerEvent == 0 || !pipeline.ready() || !pipeline.emptyWorldFields || !resourceOwner.spawnState.is_valid() ||
        !interpreterPipeline.is_valid() || !resourceOwner.kernelResources[0].storage.is_valid())
        return false;
    // The set follows the World Field buffer (a regrown buffer frees the old set with it).
    if (!resourceOwner.prepareSpawnUniforms.is_valid() || !device.uniform_set_is_valid(resourceOwner.prepareSpawnUniforms))
        resourceOwner.prepareSpawnUniforms = gpu_runtime_detail::createKernelUniforms(device, pipeline.shader, pipeline.fieldSampler,
            pipeline.emptyField, *pipeline.emptyWorldFields, resourceOwner, resourceOwner.kernelResources[0].storage);
    if (!resourceOwner.prepareSpawnUniforms.is_valid()) return false;
    const auto take = emitter.eventSpawnTake ? event_spawn::kLbEventSpawnTakeEvents : 0u;
    emitter.eventSpawnTake = false;
    if (take != 0) resourceOwner.eventsTaken = true;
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

namespace event_spawn_detail {

constexpr auto kLbDroppedOffset = event_spawn::kLbEventSpawnDropped * 4u;

class DropsCallable final : public CallableCustom {
public:
    explicit DropsCallable(const std::shared_ptr<GpuEventSpawnDrops>& drops) : drops_(drops) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX GPU event spawn readback"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    int get_argument_count(bool& valid) const override
    {
        valid = true;
        return 1;
    }
    void call(const Variant** arguments, int count, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        if (count >= 1 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY)
        {
            const auto bytes = PackedByteArray(*arguments[0]);
            auto read = std::uint32_t{};
            if (bytes.size() >= static_cast<std::int64_t>(sizeof(read)))
            {
                std::memcpy(&read, bytes.ptr(), sizeof(read));
                drops_->total->fetch_add(event_spawn::droppedSince(drops_->seen, read));
            }
        }
        drops_->pending.store(false, std::memory_order_release);
    }

private:
    std::shared_ptr<GpuEventSpawnDrops> drops_;
};

} // namespace event_spawn_detail

auto recordEventSpawnReadback(RenderingDevice& device, const Emitter& emitter, EmitterResources& resourceOwner,
    const std::shared_ptr<std::atomic<std::uint64_t>>& total) -> bool
{
    if (emitter.eventSpawnPerEvent == 0 || !resourceOwner.eventsTaken || !resourceOwner.spawnState.is_valid()) return true;
    auto& drops = resourceOwner.eventSpawnDrops;
    if (!drops) drops = std::make_shared<GpuEventSpawnDrops>(total);
    if (drops->pending.load(std::memory_order_acquire)) return true; // the next frame asks again
    drops->pending.store(true, std::memory_order_release);
    if (device.buffer_get_data_async(resourceOwner.spawnState, Callable(memnew(event_spawn_detail::DropsCallable(drops))),
            event_spawn_detail::kLbDroppedOffset, 4) != OK)
    {
        drops->pending.store(false, std::memory_order_release);
        return false;
    }
    resourceOwner.eventsTaken = false;
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
