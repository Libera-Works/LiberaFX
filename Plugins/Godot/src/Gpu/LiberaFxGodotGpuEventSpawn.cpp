// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): SpawnState on Godot. The step's work list runs PrepareSpawn (#574).
#include "LiberaFxGodotGpuEventSpawn.h"
#include "LiberaFxGodotGpuDetail.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
namespace event_spawn = liberafx::gpu::event_spawn;

auto createSpawnState(RenderingDevice& device, const Emitter& emitter) -> RID
{
    const auto state = emitter.eventSpawnPerEvent != 0
        ? event_spawn::initialState(emitter.eventSpawnSet, emitter.eventSpawnPerEvent) : event_spawn::State{};
    auto bytes = PackedByteArray{};
    bytes.resize(static_cast<std::int64_t>(sizeof(state)));
    std::memcpy(bytes.ptrw(), state.data(), sizeof(state));
    return device.storage_buffer_create(static_cast<std::uint32_t>(sizeof(state)), bytes);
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
