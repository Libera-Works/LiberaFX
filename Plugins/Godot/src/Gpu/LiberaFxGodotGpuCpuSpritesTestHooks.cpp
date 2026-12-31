// Verification only: what the GPU wrote for the CPU sprites. Compiled with LIBERAFX_GODOT_TEST_HOOKS alone.
#include "LiberaFxGodotGpuCpuSpritesState.h"
#include <cstring>

namespace liberafx::godot_adapter {
namespace gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;
using namespace cpu_sprite_gpu_detail;

auto CpuSpriteGpu::readInstances(const RID& multiMesh, std::uint32_t count, std::vector<float>& instances,
    std::vector<float>& channels) -> bool
{
    instances.clear();
    channels.clear();
    auto& state = *state_;
    auto error = String{};
    const auto total = count * state.parts();
    const auto result = runAndWait([&]() -> Result {
        auto* server = RenderingServer::get_singleton();
        if (!state.device || !server || total == 0) return Result::NotReady;
        const auto buffer = server->multimesh_get_buffer_rd_rid(multiMesh);
        const auto bytes = state.device->buffer_get_data(buffer, 0, total * gpu::kLbInstanceBytes);
        const auto image = state.device->texture_get_data(state.channels, 0);
        if (bytes.size() != static_cast<std::int64_t>(total) * gpu::kLbInstanceBytes) return Result::NotReady;
        instances.resize(std::size_t{total} * gpu::kLbInstanceBytes / sizeof(float));
        std::memcpy(instances.data(), bytes.ptr(), instances.size() * 4);
        const auto* texels = reinterpret_cast<const float*>(image.ptr());
        channels.resize(std::size_t{total} * sprites::kLbChannelFloats);
        for (auto instance = 0u; instance < total; ++instance)
        {
            const auto row = instance / sprites::kLbInstancesPerRow, column = instance % sprites::kLbInstancesPerRow;
            const auto offset = (std::size_t{row} * sprites::kLbInstancesPerRow + column) * sprites::kLbChannelFloats;
            if ((offset + sprites::kLbChannelFloats) * sizeof(float) > static_cast<std::size_t>(image.size())) return Result::NotReady;
            std::memcpy(channels.data() + std::size_t{instance} * sprites::kLbChannelFloats, texels + offset, gpu::kLbSpriteChannelsBytes);
        }
        return Result::Ok;
    }, error);
    return result == Result::Ok;
}

auto CpuSpriteGpu::readReach(const std::vector<float>& instances, double& measured, double& reference) -> bool
{
    auto& state = *state_;
    auto error = String{};
    return runAndWait([&]() -> Result {
        if (!state.device || !state.reachWord.is_valid()) return Result::NotReady;
        // A read that waits for the GPU also runs the callbacks of the downloads in flight.
        measured = decodeReach(state.device->buffer_get_data(state.reachWord, 0, 4));
        if (!state.reachPositions.valid) return Result::NotReady;
        reference = liberafx::cpuSpriteGpuReach(instances.data(), instances.size() / 16, state.config.meshCentre.data(),
            state.config.meshExtent.data(), state.reachPositions);
        return Result::Ok;
    }, error) == Result::Ok;
}

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
