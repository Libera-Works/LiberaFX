// Fluid Field in Godot (docs/design/field-kinds.md §7.1), as Unreal's FLiberaGpuFluidFieldReadback:
// while a Collect Libera Fluids Field takes a tagged Fluid 2D / 3D, the fluid's FieldGrid kernel reduces
// its velocity and density into a coarse grid (in the Divergence scratch) once per frame after its steps,
// and an asynchronous download (RenderingDevice::buffer_get_data_async) brings it back 2-3 frames late.
// At most three downloads are in flight; a frame with none free is skipped, never awaited. The main
// thread hands the newest grid to the native host (SpawnableHost::setFluidFieldSource).
#pragma once

#include "liberafx/LbSpawnableHost.h"
#include "liberafx/gpu/LbFluidField.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/dictionary.hpp>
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
    liberafx::gpu::FluidFieldGrid grid{};
};

// Reads entry.fieldGrid ({tags, factor, dims}) against the grid the fluid's settings give, as Unreal.
auto readFluidFieldConfig(const godot::Dictionary& entry, const liberafx::gpu::FluidFieldGrid& expected,
    FluidFieldConfig& out, godot::String& error) -> Result;

struct FluidFieldReadbackState {
    static constexpr std::uint32_t Ring = 3;

    FluidFieldConfig config;
    std::atomic<bool> enabled{false}; // main thread: a Field collected these tags in the last advance
    // Main thread: the fluid's current row-major domain -> effect, for a still grid.
    std::array<double, 16> placement{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    // Render thread (record) and download callbacks, under lock.
    std::mutex lock;
    std::array<bool, Ring> pending{};
    std::array<std::uint32_t, Ring> enqueued{};
    std::array<std::array<double, 16>, Ring> matrices{}; // row-major domain -> effect when recorded
    std::uint32_t step = 0;
    std::vector<float> cells; // 4 floats a coarse cell: domain-axis velocity, density
    std::array<double, 16> domainToEffect{};
    int latencySteps = 0;
    bool fresh = false;
    int deliveries = 0;      // test hooks: grids received
    float lastMaxSpeed = 0;  // and the newest grid's fastest cell

    void received(std::uint32_t slot, const float* values, std::size_t count);
    // Main thread: the newest grid and its placement, once.
    auto consume(std::vector<float>& outCells, std::array<double, 16>& outMatrix, int& latency) -> bool;
};

auto makeFluidFieldReadback(const FluidFieldConfig& config) -> std::shared_ptr<FluidFieldReadbackState>;

// Render thread, once per frame after the steps: the free ring slot to fill, or -1 (disabled or all in
// flight). domainToEffect: row-major domain metres -> effect space as the grid is reduced.
auto beginFluidFieldReadback(FluidFieldReadbackState& state, const std::array<double, 16>& domainToEffect) -> int;
// Render thread, after FieldGrid wrote the grid into `grid`: queue its download into the slot (frees it on failure).
auto queueFluidFieldReadback(godot::RenderingDevice& device, const std::shared_ptr<FluidFieldReadbackState>& state,
    const godot::RID& grid, int slot) -> bool;
void abandonFluidFieldReadback(FluidFieldReadbackState& state, int slot);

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
};

// Main thread: each fluid is registered with a still grid first, so the next advance tells whether a
// Field collects its tags; then fresh grids while collected, and a still grid again once nobody does.
class FluidFieldHandOff final {
public:
    auto handOff(SpawnableHost& host, const std::vector<FluidFieldSource>& sources, godot::String& error) -> Result;

private:
    std::unordered_set<std::uint32_t> registered_, flowing_;
};

} // namespace liberafx::godot_adapter::gpu_detail
