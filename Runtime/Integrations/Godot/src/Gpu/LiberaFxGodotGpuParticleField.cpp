// Particle Field in Godot (#120). See LiberaFxGodotGpuParticleField.h.
#include "LiberaFxGodotGpuParticleField.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuManifestDetail.h"
#include "Shaders/LiberaGpuFieldGather.h"
#include "liberafx/LbParticleField.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {
constexpr auto gatherPushBytes = 112u; // GridRow0..2, Dims, Source, Layout, Scale (the reflected std430 size)

// One ring slot's download callback; owns only a weak state, so a late download after release is dropped.
class GatherCallable final : public CallableCustom {
public:
    GatherCallable(const std::shared_ptr<GpuParticleGatherState>& state, std::uint32_t slot) : state_(state), slot_(slot) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX Particle Field readback"; }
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
    std::weak_ptr<GpuParticleGatherState> state_;
    std::uint32_t slot_;
};

auto wholeNumber(double value, double minimum, double maximum) -> bool
{
    return std::isfinite(value) && value >= minimum && value <= maximum && value == std::floor(value);
}
}

void GpuParticleGatherState::received(std::uint32_t slot, const std::uint32_t* values, std::size_t count)
{
    std::lock_guard<std::mutex> guard(lock);
    if (slot < Ring) pending[slot] = false;
    if (count < words()) return;
    grid.assign(values, values + words());
    fresh = true;
}

auto GpuParticleGatherState::consume(std::vector<std::uint32_t>& out) -> bool
{
    std::lock_guard<std::mutex> guard(lock);
    if (!fresh) return false;
    out = grid;
    fresh = false;
    return true;
}

auto GpuFieldGatherPipeline::create(RenderingDevice& device, String& error) -> Result
{
    auto source = Ref<RDShaderSource>{};
    source.instantiate();
    source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, liberafx::gpu::shaders::kLbGpuFieldGatherGather);
    const auto spirv = device.shader_compile_spirv_from_source(source);
    if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
        return fail(error, "Godot could not compile the Particle Field gather" + (spirv.is_null() ? String{} :
            ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
    shader = device.shader_create_from_spirv(spirv, "LiberaFX Particle Field gather");
    pipeline = shader.is_valid() ? device.compute_pipeline_create(shader) : RID{};
    return pipeline.is_valid() ? Result::Ok : fail(error, "Godot could not create the Particle Field gather", Result::NotReady);
}

void GpuFieldGatherPipeline::release(RenderingDevice& device)
{
    if (pipeline.is_valid()) device.free_rid(pipeline);
    if (shader.is_valid()) device.free_rid(shader);
    pipeline = shader = RID{};
}

auto readParticleFields(const Dictionary& delivery, std::uint32_t customFloatStride,
    std::vector<GpuParticleFieldConfig>& out, String& error) -> Result
{
    out.clear();
    if (!delivery.has("particleFields")) return Result::Ok;
    const auto invalid = [&]() {
        out.clear();
        return fail(error, "Invalid GPU Particle Field: a row below 256, a finite box minimum, a cell of 0.001 to 1000, "
            "1 to 64 cells an axis (at most 32768), channel 0 to 2 and custom lanes inside the custom data");
    };
    auto entries = Array{};
    if (!array(delivery, "particleFields", entries) || entries.size() > 256) return invalid();
    for (auto index = 0; index < entries.size(); ++index)
    {
        auto entry = Dictionary{};
        auto boxMin = Array{};
        auto dims = Array{};
        if (!object(entries[index], entry) || !array(entry, "boxMin", boxMin) || boxMin.size() != 3 ||
            !array(entry, "dims", dims) || dims.size() != 3)
            return invalid();
        auto config = GpuParticleFieldConfig{};
        const auto field = number(entry, "field"), cell = number(entry, "cell"), channel = number(entry, "channel");
        if (!wholeNumber(field, 0, 255) || !std::isfinite(cell) || cell < 1e-3 || cell > 1e3 || !wholeNumber(channel, 0, 2))
            return invalid();
        config.field = static_cast<std::uint32_t>(field);
        config.cell = cell;
        config.channel = static_cast<std::uint32_t>(channel);
        auto total = std::uint64_t{1};
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto minimum = number(boxMin[axis]), cells = number(dims[axis]);
            if (!std::isfinite(minimum) || !wholeNumber(cells, 1, liberafx::particle_field::kLbMaxAxisCells)) return invalid();
            config.boxMin[axis] = minimum;
            config.dims[axis] = static_cast<std::uint32_t>(cells);
            total *= config.dims[axis];
        }
        if (total > liberafx::particle_field::kLbMaxCells) return invalid();
        if (config.channel == 2)
        {
            const auto offset = number(entry, "customOffset"), width = number(entry, "customWidth");
            if (!wholeNumber(offset, 0, customFloatStride) || !wholeNumber(width, 1, 3) || offset + width > customFloatStride)
                return invalid();
            config.customOffset = static_cast<std::uint32_t>(offset);
            config.customWidth = static_cast<std::uint32_t>(width);
        }
        out.push_back(config);
    }
    return Result::Ok;
}

auto setupParticleFields(RenderingDevice& device, const GpuFieldGatherPipeline& pipeline, const RID& particles, const RID& custom,
    const std::vector<GpuParticleFieldConfig>& configs, std::vector<std::shared_ptr<GpuParticleGatherState>>& out, String& error) -> Result
{
    out.clear();
    if (configs.empty()) return Result::Ok;
    if (!pipeline.pipeline.is_valid() || !particles.is_valid() || !custom.is_valid())
        return fail(error, "The Particle Field gather is not ready", Result::NotReady);
    for (const auto& config : configs)
    {
        auto state = std::make_shared<GpuParticleGatherState>();
        state->config = config;
        const auto bytes = state->words() * 4u;
        auto zero = PackedByteArray{};
        zero.resize(bytes);
        zero.fill(0);
        state->cells = device.storage_buffer_create(bytes, zero);
        if (!state->cells.is_valid())
        {
            releaseParticleFields(device, out);
            return fail(error, "Could not allocate a Particle Field grid", Result::InsufficientWork);
        }
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(gpu_runtime_detail::storageUniform(0, particles));
        bindings.append(gpu_runtime_detail::storageUniform(1, custom));
        bindings.append(gpu_runtime_detail::storageUniform(2, state->cells));
        state->uniforms = device.uniform_set_create(bindings, pipeline.shader, 0);
        out.push_back(state);
        if (!state->uniforms.is_valid())
        {
            releaseParticleFields(device, out);
            return fail(error, "Could not bind the Particle Field gather", Result::NotReady);
        }
    }
    return Result::Ok;
}

auto recordParticleFields(RenderingDevice& device, const GpuFieldGatherPipeline& pipeline, std::uint32_t capacity,
    std::uint32_t customFloatStride, const float* drawRows, const std::vector<std::shared_ptr<GpuParticleGatherState>>& states) -> bool
{
    double draw[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (drawRows)
        for (auto index = 0; index < 16; ++index) draw[index] = drawRows[index];
    const auto particles = std::min(capacity, static_cast<std::uint32_t>(liberafx::particle_field::kLbMaxParticles));
    for (const auto& shared : states)
    {
        auto& state = *shared;
        if (!state.enabled.load()) continue;
        const auto& config = state.config;
        float rows[12]{};
        if (!liberafx::particle_field::gridFromSimulation(draw, config.boxMin.data(), config.cell, rows)) continue;
        auto slot = -1;
        {
            std::lock_guard<std::mutex> guard(state.lock);
            for (auto index = 0u; index < GpuParticleGatherState::Ring && slot < 0; ++index)
                if (!state.pending[index])
                {
                    state.pending[index] = true;
                    slot = static_cast<int>(index);
                }
        }
        if (slot < 0) continue; // every download in flight: skip, never wait
        const auto abandon = [&]() {
            std::lock_guard<std::mutex> guard(state.lock);
            state.pending[slot] = false;
            return false;
        };
        auto push = PackedByteArray{};
        push.resize(gatherPushBytes);
        push.fill(0);
        auto* bytes = push.ptrw();
        for (auto index = 0; index < 12; ++index) putFloat(bytes + index * 4, rows[index]);
        const std::uint32_t words[12] = {config.dims[0], config.dims[1], config.dims[2], config.cellCount(),
            particles, config.channel, 0, 0, customFloatStride, config.customOffset, config.customWidth, 0};
        for (auto index = 0; index < 12; ++index) putWord(bytes + 48 + index * 4, words[index]);
        putFloat(bytes + 96, static_cast<float>(config.cell));
        const auto size = state.words() * 4u;
        if (device.buffer_clear(state.cells, 0, size) != OK) return abandon();
        if (particles > 0)
        {
            const auto list = device.compute_list_begin();
            if (list < 0) return abandon();
            device.compute_list_bind_compute_pipeline(list, pipeline.pipeline);
            device.compute_list_bind_uniform_set(list, state.uniforms, 0);
            device.compute_list_set_push_constant(list, push, gatherPushBytes);
            device.compute_list_dispatch(list, (particles + 63u) / 64u, 1, 1);
            device.compute_list_end();
        }
        if (device.buffer_get_data_async(state.cells, Callable(memnew(GatherCallable(shared, static_cast<std::uint32_t>(slot)))), 0, size) != OK)
            return abandon();
    }
    return true;
}

void releaseParticleFields(RenderingDevice& device, std::vector<std::shared_ptr<GpuParticleGatherState>>& states)
{
    for (auto& state : states)
    {
        if (!state) continue;
        // Godot frees a uniform set with any resource it references: free only a live set.
        if (state->uniforms.is_valid() && device.uniform_set_is_valid(state->uniforms)) device.free_rid(state->uniforms);
        if (state->cells.is_valid()) device.free_rid(state->cells);
        state->uniforms = state->cells = RID{};
    }
    states.clear(); // pending downloads find no state and are dropped
}

auto particleFieldSourceId(const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
    const std::array<std::uint8_t, 16>& node, std::uint32_t field) -> std::uint32_t
{
    // The GPU World Field source id of the system, then its Particle Field row (FNV-1a).
    auto hash = fieldSourceId(container, instance, node);
    std::uint8_t row[4];
    std::memcpy(row, &field, sizeof(row));
    for (const auto byte : row) hash = (hash ^ byte) * 16777619u;
    return (hash ^ 0x50464c44u) * 16777619u; // "PFLD": apart from the system's World Field source id
}

auto ParticleFieldHandOff::handOff(SpawnableHost& host, const std::vector<ParticleFieldHandOffItem>& items, String& error) -> Result
{
    auto seen = std::unordered_set<std::uint32_t>{};
    auto grid = std::vector<std::uint32_t>{};
    for (const auto& item : items)
    {
        const auto source = item.id;
        auto& state = *item.state;
        const auto& config = state.config;
        seen.insert(source);
        const auto known = registered.count(source) != 0;
        const auto collected = known && host.particleFieldSourceCollected(source);
        state.enabled.store(collected);
        const auto fresh = state.consume(grid);
        // Registered first with an empty grid so the host can report whether a Particle Field takes it;
        // a grid nobody collects any more is emptied.
        const auto empty = !known || (!collected && withData.count(source) != 0);
        if (!empty && !(fresh && collected)) continue;
        if (empty) grid.assign(static_cast<std::size_t>(state.words()), 0u);
        if (host.setParticleFieldSource(source, config.field, config.dims.data(), grid.data()) != Result::Ok)
            return fail(error, "Cannot hand GPU particles to a Particle Field", Result::NotReady);
        registered.insert(source);
        if (empty) withData.erase(source);
        else withData.insert(source);
    }
    for (auto item = registered.begin(); item != registered.end();)
    {
        if (seen.count(*item) != 0)
        {
            ++item;
            continue;
        }
        host.setParticleFieldSource(*item, 0, nullptr, nullptr); // the system's instance is gone
        withData.erase(*item);
        item = registered.erase(item);
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
