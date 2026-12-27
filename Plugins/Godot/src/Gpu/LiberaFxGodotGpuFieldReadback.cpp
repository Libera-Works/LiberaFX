// GPU World Field readback in Godot (#82 W8-5). See LiberaFxGodotGpuFieldReadback.h.
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotGpuDetail.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <cstring>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

void GpuFieldReadbackState::received(std::uint32_t slot, const std::uint32_t* words, std::size_t count)
{
    auto decoded = std::vector<double>{};
    auto keys = std::vector<std::uint64_t>{};
    if (count >= Words)
    {
        const auto size = static_cast<double>(cell);
        for (auto index = 0u; index < Slots; ++index)
        {
            const auto* entry = words + HeaderWords + index * SlotWords;
            if (entry[0] == 0 || entry[1] == 0) continue;
            const auto key = entry[0] - 1u;
            const auto particles = static_cast<double>(entry[1]);
            const double grid[3] = {double(key & 1023u) - 512, double((key >> 10) & 1023u) - 512, double((key >> 20) & 1023u) - 512};
            for (auto axis = 0; axis < 3; ++axis)
                decoded.push_back((grid[axis] + (double(entry[2 + axis]) + 0.5 * particles) / (particles * 1024.0)) * size);
            keys.push_back(key);
        }
    }
    std::lock_guard<std::mutex> guard(lock);
    if (slot < Ring)
    {
        pending[slot] = false;
        if (std::exchange(forgotten[slot], false)) return;
    }
    if (count < Words) return;
    points = std::move(decoded);
    ids = std::move(keys);
    latencySteps = slot < Ring ? static_cast<int>(step - enqueued[slot]) : 0;
    dropped = words[1];
    fresh = true;
    ++deliveries;
}

auto GpuFieldReadbackState::consume(std::vector<double>& outPoints, std::vector<std::uint64_t>& outIds, int& latency) -> bool
{
    std::lock_guard<std::mutex> guard(lock);
    if (!fresh) return false;
    outPoints = points;
    outIds = ids;
    latency = latencySteps;
    fresh = false;
    return true;
}

namespace {
// One ring slot's download callback. Godot owns it with the Callable, so it outlives a released
// state: a download that finishes after its emitter stopped (or during shutdown) finds no state
// and is dropped. No Godot object is involved, so nothing can be called after it is freed.
class ReadbackCallable final : public CallableCustom {
public:
    ReadbackCallable(const std::shared_ptr<GpuFieldReadbackState>& state, std::uint32_t slot)
        : state_(state), slot_(slot) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX GPU Field readback"; }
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
        if (count < 1 || arguments[0]->get_type() != Variant::PACKED_BYTE_ARRAY) return;
        if (const auto state = state_.lock())
        {
            const auto bytes = PackedByteArray(*arguments[0]);
            state->received(slot_, reinterpret_cast<const std::uint32_t*>(bytes.ptr()), static_cast<std::size_t>(bytes.size()) / 4u);
        }
    }

private:
    std::weak_ptr<GpuFieldReadbackState> state_;
    std::uint32_t slot_;
};
}

auto createFieldReadback(RenderingDevice& device, const GpuFieldSourceConfig& config,
    std::shared_ptr<GpuFieldReadbackState>& out, String& error) -> Result
{
    auto state = std::make_shared<GpuFieldReadbackState>();
    state->cell = config.cell;
    auto zero = PackedByteArray{};
    zero.resize(GpuFieldReadbackState::Words * 4);
    zero.fill(0);
    state->cells = device.storage_buffer_create(GpuFieldReadbackState::Words * 4, zero);
    if (!state->cells.is_valid()) return fail(error, "Could not allocate the GPU Field cell table", Result::InsufficientWork);
    out = std::move(state);
    return Result::Ok;
}

auto beginFieldReadback(GpuFieldReadbackState& state) -> int
{
    std::lock_guard<std::mutex> guard(state.lock);
    ++state.step;
    if (!state.enabled.load()) return -1;
    for (auto slot = 0u; slot < GpuFieldReadbackState::Ring; ++slot)
        if (!state.pending[slot])
        {
            state.pending[slot] = true;
            state.enqueued[slot] = state.step;
            return static_cast<int>(slot);
        }
    return -1; // every download in flight: skip, never wait
}

auto queueFieldReadback(RenderingDevice& device, const std::shared_ptr<GpuFieldReadbackState>& state, int slot) -> bool
{
    const auto valid = state && slot >= 0 && slot < static_cast<int>(GpuFieldReadbackState::Ring);
    const auto queued = valid && device.buffer_get_data_async(state->cells,
        Callable(memnew(ReadbackCallable(state, static_cast<std::uint32_t>(slot)))), 0, GpuFieldReadbackState::Words * 4) == OK;
    if (!queued && valid)
    {
        std::lock_guard<std::mutex> guard(state->lock);
        state->pending[slot] = false;
    }
    return queued;
}

auto setupFieldReadback(RenderingDevice& device, const GpuWorkPrograms& programs, const RID& particles,
    const GpuFieldSourceConfig& config, std::shared_ptr<GpuFieldReadbackState>& out, String& error) -> Result
{
    if (config.tags.empty()) return Result::Ok;
    if (!programs.ready() || !particles.is_valid())
        return fail(error, "The GPU Field reduction is not ready", Result::NotReady);
    auto state = std::shared_ptr<GpuFieldReadbackState>{};
    const auto created = createFieldReadback(device, config, state, error);
    if (created != Result::Ok) return created;
    state->particles = particles;
    out = std::move(state);
    return Result::Ok;
}

auto recordFieldReadback(RenderingDevice& device, const GpuWorkPrograms& programs, std::uint32_t capacity,
    const std::shared_ptr<GpuFieldReadbackState>& shared) -> bool
{
    auto& state = *shared;
    const auto free = beginFieldReadback(state);
    if (free < 0) return true;
    const auto abandon = [&]() {
        std::lock_guard<std::mutex> guard(state.lock);
        state.pending[free] = false;
        return false;
    };
    if (device.buffer_clear(state.cells, 0, GpuFieldReadbackState::Words * 4) != OK) return abandon();
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    auto input = gpu_work::FieldReduceInput{};
    input.capacity = capacity;
    input.slots = GpuFieldReadbackState::Slots;
    input.cell = state.cell;
    gpu_work::addFieldReduce(builder, input, 0, 1);
    const RID given[]{state.particles, state.cells};
    auto unused = RID{};
    if (!recordGpuWork(device, programs, builder.view(), given, 2, state.kept, gpu_work::kLbUnbound, unused)) return abandon();
    return queueFieldReadback(device, shared, free);
}

void forgetFieldReadback(GpuFieldReadbackState& state)
{
    std::lock_guard<std::mutex> guard(state.lock);
    state.forgotten = state.pending;
    state.fresh = false;
}

void releaseFieldReadback(RenderingDevice& device, std::shared_ptr<GpuFieldReadbackState>& state)
{
    if (!state) return;
    state->kept.release(device);
    if (state->cells.is_valid()) device.free_rid(state->cells);
    state->cells = RID{};
    state.reset(); // pending downloads find no state and are dropped
}

auto fieldSourceId(const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
    const std::array<std::uint8_t, 16>& node) -> std::uint32_t
{
    // FNV-1a over the instance's container, instance id and the program's node id.
    auto hash = 2166136261u;
    const auto mix = [&](const std::uint8_t* bytes, std::size_t count) {
        for (auto index = std::size_t{}; index < count; ++index) hash = (hash ^ bytes[index]) * 16777619u;
    };
    mix(container.data(), container.size());
    std::uint8_t id[8];
    std::memcpy(id, &instance, sizeof(id));
    mix(id, sizeof(id));
    mix(node.data(), node.size());
    return hash;
}

auto fieldSourceScope(const std::array<std::uint8_t, 16>& container, std::uint64_t instance) -> SpawnableScope
{
    auto scope = SpawnableScope{};
    if (instance == 0) return scope;
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, container.data(), container.size());
    scope.instanceId = instance;
    return scope;
}

} // namespace liberafx::godot_adapter::gpu_detail
