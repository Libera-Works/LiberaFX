// Fluid Field readback in Godot (docs/design/field-kinds.md §7.1). See LiberaFxGodotFluidFieldReadback.h.
#include "LiberaFxGodotFluidFieldReadback.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto makeFluidFieldReadback(const FluidFieldConfig& config) -> std::shared_ptr<FluidFieldReadbackState>
{
    if (config.tags.empty()) return {};
    return std::make_shared<FluidFieldReadbackState>(config);
}

namespace {
auto fluidGrids() -> liberafx::gpu::FluidGridShare<RID>&
{
    static auto grids = liberafx::gpu::FluidGridShare<RID>{};
    return grids;
}
} // namespace

auto fluidGridFrame() -> std::uint64_t
{
    return Engine::get_singleton()->get_process_frames();
}

void beginFluidGrid(RenderingDevice& device, FluidFieldReadbackState& state)
{
    const auto bytes = state.config.gpuGrid.cellCount() * 16u;
    fluidGrids().beginStep(state.gridId.load(), [&](const RID& now, RID& before) {
        if (!before.is_valid()) before = device.storage_buffer_create(bytes);
        return before.is_valid() && device.buffer_copy(now, before, 0, 0, bytes) == OK;
    });
}

void fluidGridMade(FluidFieldReadbackState& state, const RID& grid, const std::array<double, 16>& domainToEffect)
{
    fluidGrids().made(state.gridId.load(), grid, state.config.gpuGrid, domainToEffect, state.frame.load());
    ++state.grids;
}

void removeFluidGrid(RenderingDevice& device, FluidFieldReadbackState& state)
{
    const auto before = fluidGrids().remove(state.gridId.load());
    if (before.is_valid()) device.free_rid(before);
}

void forgetFluidGrid(RenderingDevice& device, FluidFieldReadbackState& state)
{
    removeFluidGrid(device, state);
    state.copies.forget();
}

auto uploadWorldFieldWords(RenderingDevice& device, const RID& buffer, PackedByteArray& words, std::uint32_t count, std::uint32_t upload,
    std::uint64_t frame, bool late) -> bool
{
    struct Copy { RID source; std::uint32_t target, bytes; };
    auto copies = std::vector<Copy>{};
    if (liberafx::world_field_pack::fluidGridCount(reinterpret_cast<const std::uint32_t*>(words.ptr()), count) != 0)
        fluidGrids().place(reinterpret_cast<std::uint32_t*>(words.ptrw()), count, frame, late,
            [&](const RID& cells, std::uint32_t word, std::uint32_t cellCount) { copies.push_back({cells, word * 4u, cellCount * 16u}); });
    if (device.buffer_update(buffer, 0, upload * 4u, words) != OK) return false;
    for (const auto& copy : copies)
        if (device.buffer_copy(copy.source, buffer, 0, copy.target, copy.bytes) != OK) return false;
    return true;
}

auto FluidWorldFields::upload(RenderingDevice& device, PackedByteArray& words, std::uint64_t frame, bool late, std::uint32_t& blockWords) -> bool
{
    const auto count = static_cast<std::uint32_t>(words.size() / 4);
    const auto wanted = liberafx::world_field_pack::blockWords(reinterpret_cast<const std::uint32_t*>(words.ptr()), count);
    constexpr auto most = std::numeric_limits<std::uint32_t>::max() / 4u; // a buffer is at most 4 GiB - 4 bytes
    if (wanted > most) return false;
    blockWords = static_cast<std::uint32_t>(wanted);
    if (blockWords > capacity)
    {
        const auto larger = std::max(blockWords, capacity > most / 2u ? most : capacity * 2u);
        const auto made = device.storage_buffer_create(larger * 4u);
        if (!made.is_valid()) return false;
        release(device); // the sets that name it go too
        buffer = made;
        capacity = larger;
    }
    return uploadWorldFieldWords(device, buffer, words, count, count, frame, late);
}

void FluidWorldFields::release(RenderingDevice& device)
{
    if (buffer.is_valid()) device.free_rid(buffer);
    buffer = RID{};
    capacity = 0;
}

namespace {
// One ring slot's download callback; Godot owns it with the Callable, so a download that lands after
// its fluid was released finds no state and is dropped.
class FluidFieldCallable final : public CallableCustom {
public:
    FluidFieldCallable(const std::shared_ptr<FluidFieldReadbackState>& state, int slot) : state_(state), slot_(slot) {}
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
            state->copies.arrived(slot_, nullptr, 0);
            return;
        }
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        if (loseFluidReadbacks.load() > 0)
        {
            --loseFluidReadbacks;
            state->copies.arrived(slot_, nullptr, 0);
            return;
        }
#endif
        const auto bytes = PackedByteArray(*arguments[0]);
        state->copies.arrived(slot_, reinterpret_cast<const float*>(bytes.ptr()), static_cast<std::size_t>(bytes.size()) / 4u);
    }

private:
    std::weak_ptr<FluidFieldReadbackState> state_;
    int slot_;
};
} // namespace

auto queueFluidFieldReadback(RenderingDevice& device, const std::shared_ptr<FluidFieldReadbackState>& state, const RID& grid, int slot) -> bool
{
    const auto valid = state && slot >= 0 && slot < static_cast<int>(liberafx::gpu::kLbFluidReadbackSlots);
    const auto queued = valid && grid.is_valid() && device.buffer_get_data_async(grid,
        Callable(memnew(FluidFieldCallable(state, slot))), 0, state->config.grid.cellCount() * 16u) == OK;
    if (!queued && valid) state->copies.arrived(slot, nullptr, 0); // lost: a Flow Map is made again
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
        const auto readers = registered && !item.stopped ? host.fluidFieldSourceReaders(item.id) : 0u;
        const auto collected = (readers & liberafx::gpu::kLbFluidReadByCpu) != 0;
        item.readback->readers.store(readers);
        auto matrix = std::array<double, 16>{};
        auto latency = 0;
        const auto fresh = item.readback->copies.consume(
            [&](const float* values, std::size_t size) { cells_.assign(values, values + size); }, matrix, latency);
        const auto flowing = fresh && collected && cells_.size() == static_cast<std::size_t>(config.grid.cellCount()) * 4;
        // Grids arrive a few frames late; once nobody collects, the source goes still again.
        if (registered && !flowing && (collected || flowing_.count(item.id) == 0)) continue;
        if (!flowing) matrix = item.readback->placement;
        auto tags = std::vector<const char*>{};
        for (const auto& tag : config.tags) tags.push_back(tag.c_str());
        if (host.setFluidFieldSource(item.id, tags.data(), tags.size(), matrix.data(), config.grid.boxMin, config.grid.boxSize,
                config.grid.dims, flowing ? cells_.data() : nullptr) != Result::Ok)
        {
            error = "Cannot hand a fluid to the World Field";
            return Result::NotReady;
        }
        if (!registered && host.setFieldSourceScope(FieldSourceKind::Fluid, item.id, item.scope) != Result::Ok)
        {
            error = "Cannot tell which effect a fluid of the World Field belongs to";
            return Result::NotReady;
        }
        if (!registered)
        {
            auto grid = std::uint32_t{};
            if (host.setFluidGrid(item.id, config.gpuGrid.dims, grid) != Result::Ok)
            {
                error = "Cannot name the grid of a fluid of the World Field";
                return Result::NotReady;
            }
            item.readback->gridId.store(grid);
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
