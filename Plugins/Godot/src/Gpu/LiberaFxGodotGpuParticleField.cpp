// Particle Field in Godot (#120). See LiberaFxGodotGpuParticleField.h.
#include "LiberaFxGodotGpuParticleField.h"
#include "LiberaFxGodotGpuDetail.h"
#include "liberafx/engine/Fields/LbParticleField.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <cmath>
#include <cstring>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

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
    if (slot < Ring)
    {
        pending[slot] = false;
        if (std::exchange(forgotten[slot], false)) return;
    }
    if (count < words()) return;
    grid.assign(values, values + words());
    fresh = true;
    ++deliveries;
}

void GpuParticleGatherState::forget()
{
    std::lock_guard<std::mutex> guard(lock);
    forgotten = pending;
    fresh = false;
}

auto GpuParticleGatherState::consume(std::vector<std::uint32_t>& out) -> bool
{
    std::lock_guard<std::mutex> guard(lock);
    if (!fresh) return false;
    out = grid;
    fresh = false;
    return true;
}

auto setupParticleFields(RenderingDevice& device, const GpuWorkPrograms& programs, const RID& particles, const RID& custom,
    const std::vector<GpuParticleFieldConfig>& configs, std::vector<std::shared_ptr<GpuParticleGatherState>>& out, String& error) -> Result
{
    out.clear();
    if (configs.empty()) return Result::Ok;
    if (!programs.ready() || !particles.is_valid() || !custom.is_valid())
        return fail(error, "The Particle Field gather is not ready", Result::NotReady);
    for (const auto& config : configs)
    {
        auto state = std::make_shared<GpuParticleGatherState>();
        state->config = config;
        state->particles = particles;
        state->customData = custom;
        out.push_back(std::move(state));
    }
    return Result::Ok;
}

auto recordParticleFields(RenderingDevice& device, const GpuWorkPrograms& programs, std::uint32_t capacity,
    std::uint32_t particleLayout, std::uint32_t customFloatStride, const float* drawRows, const std::vector<std::shared_ptr<GpuParticleGatherState>>& states) -> bool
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
        // #377: the box counts from where the Fields of the system's effect stand.
        double fromOrigin[16];
        std::copy_n(draw, 16, fromOrigin);
        for (auto axis = 0; axis < 3; ++axis) fromOrigin[axis * 4 + 3] -= state.origin[axis];
        if (!liberafx::particle_field::gridFromSimulation(fromOrigin, config.boxMin.data(), config.cell, rows)) continue;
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
        static thread_local auto builder = gpu_work::Builder{};
        builder.reset();
        auto input = gpu_work::FieldGatherInput{};
        input.particles = particles;
        input.words = state.words();
        input.channel = config.channel;
        input.particleLayout = particleLayout;
        input.customStride = customFloatStride;
        input.customOffset = config.customOffset;
        input.customWidth = config.customWidth;
        std::copy(config.dims.begin(), config.dims.end(), input.dims);
        input.cell = static_cast<float>(config.cell);
        std::memcpy(input.gridRows, rows, sizeof input.gridRows);
        const auto grid = gpu_work::addFieldGather(builder, input, 0, 1);
        const RID given[]{state.particles, state.customData};
        auto cells = RID{};
        if (!recordGpuWork(device, programs, builder.view(), given, 2, state.kept, grid, cells) ||
            device.buffer_get_data_async(cells, Callable(memnew(GatherCallable(shared, static_cast<std::uint32_t>(slot)))), 0, state.words() * 4u) != OK)
            return abandon();
    }
    return true;
}

void releaseParticleFields(RenderingDevice& device, std::vector<std::shared_ptr<GpuParticleGatherState>>& states)
{
    for (auto& state : states)
    {
        if (!state) continue;
        state->kept.release(device);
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
        const auto collected = known && !item.stopped && host.particleFieldSourceCollected(source);
        if (!state.originKnown && host.fieldOrigin(item.scope, state.origin.data()) != Result::Ok)
            return fail(error, "Cannot read where the Fields of GPU particles stand", Result::NotReady);
        state.originKnown = true;
        state.enabled.store(collected);
        const auto fresh = state.consume(grid);
        // Registered first with an empty grid so the host can report whether a Particle Field takes it;
        // a grid nobody collects any more is emptied.
        const auto empty = !known || (!collected && withData.count(source) != 0);
        if (!empty && !(fresh && collected)) continue;
        if (empty) grid.assign(static_cast<std::size_t>(state.words()), 0u);
        if (host.setParticleFieldSource(source, config.field, config.dims.data(), grid.data()) != Result::Ok)
            return fail(error, "Cannot hand GPU particles to a Particle Field", Result::NotReady);
        if (!known && host.setFieldSourceScope(FieldSourceKind::ParticleGrid, source, item.scope) != Result::Ok)
            return fail(error, "Cannot tell which effect a Particle Field's particles belong to", Result::NotReady);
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
