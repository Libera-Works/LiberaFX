// Fluid Field in Godot (docs/design/field-kinds.md §7.1), as Unreal's FLiberaGpuFluidFieldReadback:
// while a Collect Libera Fluids Field takes a tagged Fluid 2D / 3D, the fluid's FieldGrid kernel reduces
// its velocity and density into a coarse grid (in the Divergence scratch) once per frame after its steps.
// GPU readers copy it on the GPU (#455, FluidGridShare). For readers on the CPU an asynchronous download
// (RenderingDevice::buffer_get_data_async) brings it back 2-3 frames late: at most three are in flight; a
// frame with none free is skipped, never awaited. The main thread hands the newest grid to the native host
// (SpawnableHost::setFluidFieldSource).
#pragma once

#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Fields/LbFluidGridShare.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// GpuProgramDelivery fieldGrid: the tags the fluid publishes and its coarse grid (LbFluidField.h).
struct FluidFieldConfig {
    std::vector<std::string> tags; // empty: not a source
    liberafx::gpu::FluidFieldGrid grid{}, gpuGrid{}; // for the CPU, for GPU readers
};

struct FluidFieldReadbackState {
    static constexpr std::uint32_t Ring = 3;

    FluidFieldConfig config;
    // Main thread: who read this fluid in the last advance (gpu::kLbFluidReadBy...), and the name of its grid on the GPU.
    std::atomic<std::uint32_t> readers{0}, gridId{0};
    std::atomic<std::uint64_t> frame{0}; // main thread: the frame of the step (fluidGridFrame)
    // Main thread: the fluid's current row-major domain -> effect, for a still grid.
    std::array<double, 16> placement{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    // Render thread (record) and download callbacks, under lock.
    std::mutex lock;
    std::array<bool, Ring> pending{};
    std::array<bool, Ring> forgotten{}; // in flight, and of a fluid that has begun anew since
    std::array<std::uint32_t, Ring> enqueued{};
    std::array<std::array<double, 16>, Ring> matrices{}; // row-major domain -> effect when recorded
    std::uint32_t step = 0;
    std::vector<float> cells; // 4 floats a coarse cell: domain-axis velocity, density
    std::array<double, 16> domainToEffect{};
    int latencySteps = 0;
    bool fresh = false;
    std::atomic<bool> lost{false}; // a download came back empty: a Flow Map, which stands still, is made again
    int deliveries = 0;      // test hooks: grids received
    std::atomic<int> grids{0}; // and grids made on the GPU
    float lastMaxSpeed = 0;  // and the newest grid's fastest cell

    void received(std::uint32_t slot, const float* values, std::size_t count);
    // Main thread: the newest grid and its placement, once.
    auto consume(std::vector<float>& outCells, std::array<double, 16>& outMatrix, int& latency) -> bool;
};

#ifdef LIBERAFX_GODOT_TEST_HOOKS
inline std::atomic<int> loseFluidReadbacks{0}; // the next downloads come back empty
#endif

auto makeFluidFieldReadback(const FluidFieldConfig& config) -> std::shared_ptr<FluidFieldReadbackState>;

// #455: the grids on the GPU, for the readers of every effect.
auto fluidGridFrame() -> std::uint64_t; // main thread: the number of this frame
// Render thread, before the fluid's first step of the frame.
void beginFluidGrid(godot::RenderingDevice& device, FluidFieldReadbackState& state);
// Render thread, after FieldGridGpu wrote the grid into `grid`.
void fluidGridMade(FluidFieldReadbackState& state, const godot::RID& grid, const std::array<double, 16>& domainToEffect);
// Render thread, when the fluid begins anew: nobody finds its grid until it steps again, on the GPU or on the CPU.
void forgetFluidGrid(godot::RenderingDevice& device, FluidFieldReadbackState& state);
// Render thread, before the fluid's buffers go.
void removeFluidGrid(godot::RenderingDevice& device, FluidFieldReadbackState& state);
// Render thread: uploads a reader's words (the first `upload` of `count`) and copies the grids that they read behind them.
// The buffer holds world_field_pack::blockWords. late: the reader is a fluid in a loop, which takes
// the grids of the frame before.
auto uploadWorldFieldWords(godot::RenderingDevice& device, const godot::RID& buffer, godot::PackedByteArray& words, std::uint32_t count,
    std::uint32_t upload, std::uint64_t frame, bool late) -> bool;

// Render thread, once per frame after the steps: the free ring slot to fill, or -1 (nobody on the CPU reads, or all in
// flight). domainToEffect: row-major domain metres -> effect space as the grid is reduced.
auto beginFluidFieldReadback(FluidFieldReadbackState& state, const std::array<double, 16>& domainToEffect) -> int;
// Render thread, after FieldGrid wrote the grid into `grid`: queue its download into the slot (frees it on failure).
auto queueFluidFieldReadback(godot::RenderingDevice& device, const std::shared_ptr<FluidFieldReadbackState>& state,
    const godot::RID& grid, int slot) -> bool;
void abandonFluidFieldReadback(FluidFieldReadbackState& state, int slot);

// Render thread, once per frame after the steps: the grids that somebody reads. forCpu and forGpu dispatch the fluid's
// FieldGrid and FieldGridGpu for a grid and say whether they could; both write `cells`, so the CPU's download is queued
// before the GPU's grid is written over it. Returns the readers (kLbFluidReadBy...) whose grid is on its way.
template <typename ForCpu, typename ForGpu>
auto reduceFluidField(godot::RenderingDevice& device, const std::shared_ptr<FluidFieldReadbackState>& state, const godot::RID& cells,
    const std::array<double, 16>& domainToEffect, ForCpu forCpu, ForGpu forGpu) -> std::uint32_t
{
    auto served = 0u;
    if (const auto slot = beginFluidFieldReadback(*state, domainToEffect); slot >= 0)
    {
        if (forCpu(state->config.grid))
        {
            if (queueFluidFieldReadback(device, state, cells, slot)) served |= liberafx::gpu::kLbFluidReadByCpu;
        }
        else abandonFluidFieldReadback(*state, slot);
    }
    if ((state->readers.load() & liberafx::gpu::kLbFluidReadByGpu) != 0 && forGpu(state->config.gpuGrid))
    {
        fluidGridMade(*state, cells, domainToEffect);
        served |= liberafx::gpu::kLbFluidReadByGpu;
    }
    return served;
}

// Column-major domain -> effect (as the fluids pass it to their kernels) to row-major.
template <typename T>
auto rowMajor(const std::array<T, 16>& columns) -> std::array<double, 16>
{
    auto rows = std::array<double, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) rows[row * 4 + column] = static_cast<double>(columns[column * 4 + row]);
    return rows;
}

struct FluidFieldSource {
    std::uint32_t id = 0;
    std::shared_ptr<FluidFieldReadbackState> readback;
    SpawnableScope scope{}; // #377: whose source it is
    bool stopped = false; // #391: it stands still for whoever reads it
};

// Main thread: each fluid is registered standing still first, so the next advance tells whether a Field collects its
// tags; then fresh grids while something on the CPU reads it, and a still one again once nothing does.
class FluidFieldHandOff final {
public:
    auto handOff(SpawnableHost& host, const std::vector<FluidFieldSource>& sources, godot::String& error) -> Result;

private:
    std::unordered_set<std::uint32_t> registered_, flowing_;
};

} // namespace liberafx::godot_adapter::gpu_detail
