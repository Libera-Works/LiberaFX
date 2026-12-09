// Fluid Field readback in Godot (docs/design/field-kinds.md §7.1). See LiberaFxGodotFluidFieldReadback.h.
#include "LiberaFxGodotFluidFieldReadback.h"
#include "LiberaFxGodotGpuManifestDetail.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto readFluidFieldConfig(const Dictionary& entry, const liberafx::gpu::FluidFieldGrid& expected,
    FluidFieldConfig& out, String& error) -> Result
{
    out = FluidFieldConfig{};
    if (!entry.has("fieldGrid")) return Result::Ok;
    auto grid = Dictionary{};
    auto tags = Array{};
    auto dims = Array{};
    if (!object(entry.get("fieldGrid", Variant{}), grid) || grid.size() != 3 || !array(grid, "tags", tags) || tags.is_empty() ||
        tags.size() > 64 || number(grid, "factor") != expected.factor || !array(grid, "dims", dims) || dims.size() != 3 ||
        number(dims[0]) != expected.dims[0] || number(dims[1]) != expected.dims[1] || number(dims[2]) != expected.dims[2])
    {
        error = "Invalid Fluid Field grid: 1 to 64 tags and the fluid's coarse factor and cells";
        return Result::UnsupportedBinary;
    }
    for (auto index = 0; index < tags.size(); ++index)
    {
        const auto tag = tags[index].get_type() == Variant::STRING ? static_cast<String>(tags[index]) : String{};
        if (tag.is_empty() || tag.length() > 256 || !noNul(tag))
        {
            error = "Invalid Fluid Field tag";
            return Result::UnsupportedBinary;
        }
        out.tags.emplace_back(tag.utf8().get_data());
    }
    out.grid = expected;
    return Result::Ok;
}

void FluidFieldReadbackState::received(std::uint32_t slot, const float* values, std::size_t count)
{
    const auto expected = static_cast<std::size_t>(config.grid.cellCount()) * 4;
    std::lock_guard<std::mutex> guard(lock);
    if (slot < Ring) pending[slot] = false;
    if (slot >= Ring || count < expected) return;
    cells.assign(values, values + expected);
    domainToEffect = matrices[slot];
    latencySteps = static_cast<int>(step - enqueued[slot]);
    fresh = true;
    ++deliveries;
    lastMaxSpeed = 0;
    for (auto index = std::size_t{}; index + 3 < expected; index += 4)
        lastMaxSpeed = std::max(lastMaxSpeed, std::sqrt(values[index] * values[index] + values[index + 1] * values[index + 1] +
            values[index + 2] * values[index + 2]));
}

auto FluidFieldReadbackState::consume(std::vector<float>& outCells, std::array<double, 16>& outMatrix, int& latency) -> bool
{
    std::lock_guard<std::mutex> guard(lock);
    if (!fresh) return false;
    outCells = cells;
    outMatrix = domainToEffect;
    latency = latencySteps;
    fresh = false;
    return true;
}

auto makeFluidFieldReadback(const FluidFieldConfig& config) -> std::shared_ptr<FluidFieldReadbackState>
{
    if (config.tags.empty()) return {};
    auto state = std::make_shared<FluidFieldReadbackState>();
    state->config = config;
    return state;
}

auto beginFluidFieldReadback(FluidFieldReadbackState& state, const std::array<double, 16>& domainToEffect) -> int
{
    std::lock_guard<std::mutex> guard(state.lock);
    ++state.step;
    if (!state.enabled.load()) return -1;
    for (auto slot = 0u; slot < FluidFieldReadbackState::Ring; ++slot)
        if (!state.pending[slot])
        {
            state.pending[slot] = true;
            state.enqueued[slot] = state.step;
            state.matrices[slot] = domainToEffect;
            return static_cast<int>(slot);
        }
    return -1; // every download in flight: skip, never wait
}

void abandonFluidFieldReadback(FluidFieldReadbackState& state, int slot)
{
    std::lock_guard<std::mutex> guard(state.lock);
    if (slot >= 0 && slot < static_cast<int>(FluidFieldReadbackState::Ring)) state.pending[slot] = false;
}

namespace {
// One ring slot's download callback; Godot owns it with the Callable, so a download that lands after
// its fluid was released finds no state and is dropped.
class FluidFieldCallable final : public CallableCustom {
public:
    FluidFieldCallable(const std::shared_ptr<FluidFieldReadbackState>& state, std::uint32_t slot) : state_(state), slot_(slot) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX Fluid Field readback"; }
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
        const auto state = state_.lock();
        if (!state) return;
        if (count < 1 || arguments[0]->get_type() != Variant::PACKED_BYTE_ARRAY)
        {
            state->received(slot_, nullptr, 0);
            return;
        }
        const auto bytes = PackedByteArray(*arguments[0]);
        state->received(slot_, reinterpret_cast<const float*>(bytes.ptr()), static_cast<std::size_t>(bytes.size()) / 4u);
    }

private:
    std::weak_ptr<FluidFieldReadbackState> state_;
    std::uint32_t slot_;
};
} // namespace

auto queueFluidFieldReadback(RenderingDevice& device, const std::shared_ptr<FluidFieldReadbackState>& state, const RID& grid, int slot) -> bool
{
    const auto valid = state && slot >= 0 && slot < static_cast<int>(FluidFieldReadbackState::Ring);
    const auto queued = valid && grid.is_valid() && device.buffer_get_data_async(grid,
        Callable(memnew(FluidFieldCallable(state, static_cast<std::uint32_t>(slot)))), 0, state->config.grid.cellCount() * 16u) == OK;
    if (!queued && valid) abandonFluidFieldReadback(*state, slot);
    return queued;
}

auto FluidFieldHandOff::handOff(SpawnableHost& host, const std::vector<FluidFieldSource>& sources, String& error) -> Result
{
    auto seen = std::unordered_set<std::uint32_t>{};
    for (const auto& item : sources)
    {
        if (!item.readback) continue;
        const auto& config = item.readback->config;
        seen.insert(item.id);
        const auto registered = registered_.count(item.id) != 0;
        const auto collected = registered && host.fluidFieldSourceCollected(item.id);
        item.readback->enabled.store(collected);
        auto cells = std::vector<float>{};
        auto matrix = std::array<double, 16>{};
        auto latency = 0;
        const auto fresh = item.readback->consume(cells, matrix, latency);
        const auto flowing = fresh && collected && cells.size() == static_cast<std::size_t>(config.grid.cellCount()) * 4;
        // Grids arrive a few frames late; once nobody collects, the source goes still again.
        if (registered && !flowing && (collected || flowing_.count(item.id) == 0)) continue;
        if (!flowing)
        {
            cells.assign(static_cast<std::size_t>(config.grid.cellCount()) * 4, 0.0f);
            matrix = item.readback->placement;
        }
        auto tags = std::vector<const char*>{};
        for (const auto& tag : config.tags) tags.push_back(tag.c_str());
        if (host.setFluidFieldSource(item.id, tags.data(), tags.size(), matrix.data(), config.grid.boxMin, config.grid.boxSize,
                config.grid.dims, cells.data()) != Result::Ok)
        {
            error = "Cannot hand a fluid to the World Field";
            return Result::NotReady;
        }
        registered_.insert(item.id);
        if (flowing) flowing_.insert(item.id);
        else flowing_.erase(item.id);
    }
    for (auto item = registered_.begin(); item != registered_.end();)
    {
        if (seen.count(*item) != 0)
        {
            ++item;
            continue;
        }
        host.setFluidFieldSource(*item, nullptr, 0, nullptr, nullptr, nullptr, nullptr, nullptr); // the fluid's instance is gone
        flowing_.erase(*item);
        item = registered_.erase(item);
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
