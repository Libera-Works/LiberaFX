// Particle Field in Godot (#120, docs/design/field-kinds.md §10.6), as the GPU World Field readback
// (LiberaFxGodotGpuFieldReadback.h): while a Particle Field takes a GPU system as its source, each
// simulation step clears the Field's grid and gathers the live particles into it (the generated
// GpuFieldGather kernel, fixed-point cloud-in-cell sums with integer atomics), then queues an
// asynchronous download (RenderingDevice::buffer_get_data_async, never a synchronous readback). At
// most three downloads are in flight; a step with none free is skipped, never awaited. The main thread
// hands the newest grid to the native host (SpawnableHost::setParticleFieldSource), 2-3 frames late.
#pragma once

#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// GpuProgramDelivery.particleFields: one Particle Field row this system feeds.
struct GpuParticleFieldConfig {
    std::uint32_t field = 0; // the effect's World Field table row
    std::array<double, 3> boxMin{}; // effect world
    double cell = 0.5;
    std::array<std::uint32_t, 3> dims{1, 1, 1};
    std::uint32_t channel = 0; // 0 density, 1 velocity, 2 custom attribute
    std::uint32_t customOffset = 0, customWidth = 0; // channel 2: float lanes in the custom data
    auto cellCount() const -> std::uint32_t { return dims[0] * dims[1] * dims[2]; }
};

struct GpuParticleGatherState {
    static constexpr std::uint32_t Ring = 3;

    GpuParticleFieldConfig config;
    std::atomic<bool> enabled{false}; // main thread: the Particle Field took this source in the last advance
    // #377: where the Fields of the system's effect stand; it does not change while the instance lives. The main thread writes
    // it once, before the first `enabled`, and the render thread reads it only when enabled.
    std::array<double, 3> origin{};
    bool originKnown = false; // main thread
    // Render thread (record) and download callbacks, under lock.
    godot::RID cells, uniforms;
    std::array<bool, Ring> pending{}, forgotten{}; // forgotten: in flight, and of particles that were switched off since
    std::mutex lock;
    std::vector<std::uint32_t> grid;
    bool fresh = false;
    int deliveries = 0; // grids received (tests)

    auto words() const -> std::uint32_t { return config.cellCount() * 4u; }
    // A finished grid; called from download callbacks.
    void received(std::uint32_t slot, const std::uint32_t* values, std::size_t count);
    // Main thread: the newest grid, once.
    auto consume(std::vector<std::uint32_t>& out) -> bool;
    // The particles are switched off and begin anew later: no grid that they had before comes back.
    void forget();
};

// The shared gather pipeline (GpuFieldGather's Gather kernel; the grid is cleared with buffer_clear).
struct GpuFieldGatherPipeline {
    godot::RID shader, pipeline;
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
};

// Render thread: one grid and its uniform set per Particle Field against the emitter's buffers.
auto setupParticleFields(godot::RenderingDevice& device, const GpuFieldGatherPipeline& pipeline, const godot::RID& particles,
    const godot::RID& custom, const std::vector<GpuParticleFieldConfig>& configs,
    std::vector<std::shared_ptr<GpuParticleGatherState>>& out, godot::String& error) -> Result;

// Render thread, once per simulation step after the interpreter wrote the particles: gathers and queues
// a download for every enabled Field with a free ring slot. drawRows = the system's Draw Matrix (row-major).
auto recordParticleFields(godot::RenderingDevice& device, const GpuFieldGatherPipeline& pipeline, std::uint32_t capacity,
    std::uint32_t customFloatStride, const float* drawRows, const std::vector<std::shared_ptr<GpuParticleGatherState>>& states) -> bool;

void releaseParticleFields(godot::RenderingDevice& device, std::vector<std::shared_ptr<GpuParticleGatherState>>& states);

// Stable engine id of one GPU system instance feeding one Particle Field row.
auto particleFieldSourceId(const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
    const std::array<std::uint8_t, 16>& node, std::uint32_t field) -> std::uint32_t;

struct ParticleFieldHandOffItem {
    std::uint32_t id = 0;
    std::shared_ptr<GpuParticleGatherState> state;
    SpawnableScope scope{}; // #377: whose source it is
    bool stopped = false; // #549: its particles are switched off, so its grid is empty
};

// Main thread: registers, enables, refreshes and removes the GPU Particle Field sources of a package.
struct ParticleFieldHandOff {
    std::unordered_set<std::uint32_t> registered, withData;
    auto handOff(SpawnableHost& host, const std::vector<ParticleFieldHandOffItem>& items, godot::String& error) -> Result;
};

} // namespace liberafx::godot_adapter::gpu_detail
