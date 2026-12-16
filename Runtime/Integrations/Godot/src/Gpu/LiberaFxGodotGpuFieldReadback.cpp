// GPU World Field readback in Godot (#82 W8-5). See LiberaFxGodotGpuFieldReadback.h.
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuFieldReduce.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {
constexpr auto reducePushBytes = 12u; // Capacity, SlotCount, Cell (the reflected std430 size)
}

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
    if (slot < Ring) pending[slot] = false;
    if (count < Words) return;
    points = std::move(decoded);
    ids = std::move(keys);
    latencySteps = slot < Ring ? static_cast<int>(step - enqueued[slot]) : 0;
    dropped = words[1];
    fresh = true;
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

auto GpuFieldReducePipeline::create(RenderingDevice& device, String& error) -> Result
{
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, liberafx::gpu::shaders::kLbGpuFieldReduce);
    const auto spirv = liberafx::godot_adapter::cachedSpirv(device, source);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
        return fail(error, "Godot could not compile the GPU Field reduction" + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    shader = device.shader_create_from_spirv(spirv, "LiberaFX GPU Field reduction");
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    return pipeline.is_valid() ? Result::Ok : fail(error, "Godot could not create the GPU Field reduction", Result::NotReady);
}

void GpuFieldReducePipeline::release(RenderingDevice& device)
{
    if (pipeline.is_valid()) device.free_rid(pipeline);
    if (shader.is_valid()) device.free_rid(shader);
    pipeline = shader = RID{};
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

auto setupFieldReadback(RenderingDevice& device, const GpuFieldReducePipeline& pipeline, const RID& particles,
    const GpuFieldSourceConfig& config, std::shared_ptr<GpuFieldReadbackState>& out, String& error) -> Result
{
    if (config.tags.empty()) return Result::Ok;
    if (!pipeline.pipeline.is_valid() || !particles.is_valid())
        return fail(error, "The GPU Field reduction is not ready", Result::NotReady);
    auto state = std::shared_ptr<GpuFieldReadbackState>{};
    const auto created = createFieldReadback(device, config, state, error);
    if (created != Result::Ok) return created;
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(gpu_runtime_detail::storageUniform(0, particles));
    bindings.append(gpu_runtime_detail::storageUniform(1, state->cells));
    state->uniforms = device.uniform_set_create(bindings, pipeline.shader, 0);
    if (!state->uniforms.is_valid())
    {
        device.free_rid(state->cells);
        return fail(error, "Could not bind the GPU Field reduction", Result::NotReady);
    }
    out = std::move(state);
    return Result::Ok;
}

auto recordFieldReadback(RenderingDevice& device, const GpuFieldReducePipeline& pipeline, std::uint32_t capacity,
    const std::shared_ptr<GpuFieldReadbackState>& shared) -> bool
{
    auto& state = *shared;
    const auto free = beginFieldReadback(state);
    if (free < 0) return true;
    auto push = PackedByteArray{};
    push.resize(reducePushBytes);
    push.fill(0);
    putWord(push.ptrw(), capacity);
    putWord(push.ptrw() + 4, GpuFieldReadbackState::Slots);
    putFloat(push.ptrw() + 8, state.cell);
    const auto abandon = [&]() {
        std::lock_guard<std::mutex> guard(state.lock);
        state.pending[free] = false;
        return false;
    };
    if (device.buffer_clear(state.cells, 0, GpuFieldReadbackState::Words * 4) != OK) return abandon();
    const auto list = device.compute_list_begin();
    if (list < 0) return abandon();
    device.compute_list_bind_compute_pipeline(list, pipeline.pipeline);
    device.compute_list_bind_uniform_set(list, state.uniforms, 0);
    device.compute_list_set_push_constant(list, push, reducePushBytes);
    device.compute_list_dispatch(list, (capacity + 63u) / 64u, 1, 1);
    device.compute_list_end();
    return queueFieldReadback(device, shared, free);
}

void releaseFieldReadback(RenderingDevice& device, std::shared_ptr<GpuFieldReadbackState>& state)
{
    if (!state) return;
    // Godot frees a uniform set with any resource it references: free only a live set.
    if (state->uniforms.is_valid() && device.uniform_set_is_valid(state->uniforms)) device.free_rid(state->uniforms);
    if (state->cells.is_valid()) device.free_rid(state->cells);
    state->uniforms = state->cells = RID{};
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

} // namespace liberafx::godot_adapter::gpu_detail
