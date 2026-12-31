#include "LiberaFxGodotGpuRows.h"
#include "LiberaFxGodotGpuDetail.h"

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

void attachRows(const Emitter& emitter, GpuRowsReadback& state)
{
    state.rows = gpu::Readback::create(gpu::loneReadbacks(), std::size_t{emitter.capacity} * emitter.renderStride * 4u);
}

auto recordRowsReadback(RenderingDevice& device, Emitter& emitter, GpuRowsReadback& state) -> bool
{
    const auto& outputs = emitter.particleResources().renderOutputs;
    if (!state.rows || !outputs.is_valid()) return true;
    auto stamp = gpu::ReadbackStamp{};
    const auto ticket = state.ticket.load();
    std::memcpy(stamp.data(), &ticket, sizeof ticket);
    const auto tag = state.rows->ask(true, stamp);
    return tag == 0 || copyForCpu(device, outputs, static_cast<std::uint32_t>(state.rows->bytes()), tag);
}

auto takeRows(GpuRowsReadback& state, std::vector<float>& out, std::uint64_t* ticket) -> bool
{
    if (!state.rows) return false;
    const auto count = state.rows->bytes() / sizeof(float);
    return state.rows->consume([&](const std::uint8_t* bytes, const gpu::ReadbackStamp& stamp, std::uint32_t) {
        out.resize(count);
        if (count != 0) std::memcpy(out.data(), bytes, count * sizeof(float));
        if (ticket) std::memcpy(ticket, stamp.data(), sizeof *ticket);
    });
}

} // namespace liberafx::godot_adapter::gpu_detail
