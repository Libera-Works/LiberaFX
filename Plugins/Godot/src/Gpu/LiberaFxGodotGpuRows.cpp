#include "LiberaFxGodotGpuRows.h"
#include "LiberaFxGodotGpuDetail.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace gpu_rows_detail {

// One ring slot's download callback; owns only a weak state, so a late download after release is dropped.
class RowsCallable final : public CallableCustom {
public:
    RowsCallable(const std::shared_ptr<GpuRowsReadback>& state, std::uint32_t slot) : state_(state), slot_(slot) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX GPU rows readback"; }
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
        std::lock_guard<std::mutex> guard(state->lock);
        state->pending[slot_] = false;
        if (count < 1 || arguments[0]->get_type() != Variant::PACKED_BYTE_ARRAY) return;
        const auto bytes = PackedByteArray(*arguments[0]);
        state->latest.resize(static_cast<std::size_t>(bytes.size()) / 4u);
        if (!state->latest.empty()) std::memcpy(state->latest.data(), bytes.ptr(), state->latest.size() * 4u);
        state->latestTicket = state->tickets[slot_];
        state->fresh = true;
        ++state->received;
    }

private:
    std::weak_ptr<GpuRowsReadback> state_;
    std::uint32_t slot_;
};

} // namespace gpu_rows_detail

auto recordRowsReadback(RenderingDevice& device, Emitter& emitter, const std::shared_ptr<GpuRowsReadback>& shared) -> bool
{
    auto& resources = emitter.particleResources();
    if (!shared || !resources.renderOutputs.is_valid()) return true;
    auto slot = -1;
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        for (auto index = 0u; index < GpuRowsReadback::Ring && slot < 0; ++index)
            if (!shared->pending[index])
            {
                shared->pending[index] = true;
                shared->tickets[index] = shared->ticket;
                slot = static_cast<int>(index);
            }
    }
    if (slot < 0) return true; // every download in flight: skip, never wait
    const auto bytes = static_cast<std::uint32_t>(emitter.capacity) * emitter.renderStride * 4u;
    if (device.buffer_get_data_async(resources.renderOutputs,
            Callable(memnew(gpu_rows_detail::RowsCallable(shared, static_cast<std::uint32_t>(slot)))), 0, bytes) != OK)
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        shared->pending[slot] = false;
        return false;
    }
    std::lock_guard<std::mutex> guard(shared->lock);
    ++shared->queued;
    return true;
}

auto takeRows(GpuRowsReadback& state, std::vector<float>& out, std::uint64_t* ticket) -> bool
{
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.fresh) return false;
    state.fresh = false;
    out.swap(state.latest);
    if (ticket) *ticket = state.latestTicket;
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
