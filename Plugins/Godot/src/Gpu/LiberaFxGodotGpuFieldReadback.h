// GPU particles as World Field sources in Godot (#82 W8-5), as Unreal's LiberaGpuFieldReadback
// (W6-3, docs/design/world-layers.md §11): while a Collect Libera Particles Field takes the
// program's tags, each simulation step reduces the particle buffer to a hash table of coarse cells
// (the generated GpuFieldReduce kernel) and queues an asynchronous download of the table
// (RenderingDevice::buffer_get_data_async, never a synchronous readback). At most three downloads
// are in flight; a step with none free is skipped, never awaited. A finished table becomes the
// representative points (one per occupied cell at its particles' mean) that the main thread hands
// to the native host a few frames late.
#pragma once

#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// GpuProgramDelivery.fieldSource: the tags the system publishes and the reduction cell (simulation units).
struct GpuFieldSourceConfig {
    std::vector<std::string> tags; // empty: not a source
    float cell = 0.5f;
};

struct GpuFieldReadbackState {
    static constexpr std::uint32_t HeaderWords = 4, SlotWords = 5, Slots = 1024, Ring = 3;
    static constexpr std::uint32_t Words = HeaderWords + Slots * SlotWords;

    float cell = 0.5f;
    std::atomic<bool> enabled{false}; // main thread: a Field collected these tags in the last advance
    // Render thread (record) and download callbacks, under lock.
    godot::RID cells, uniforms;
    std::array<bool, Ring> pending{};
    std::array<bool, Ring> forgotten{}; // in flight, and of a source that has begun anew since
    std::array<std::uint32_t, Ring> enqueued{};
    std::uint32_t step = 0;
    std::mutex lock;
    std::vector<double> points;
    std::vector<std::uint64_t> ids;
    int latencySteps = 0;
    std::uint32_t dropped = 0;
    bool fresh = false;
    int deliveries = 0; // test hooks: tables received

    // A finished table (Words words) into points in simulation space; called from download callbacks.
    void received(std::uint32_t slot, const std::uint32_t* words, std::size_t count);
    // Main thread: the newest decoded points, once.
    auto consume(std::vector<double>& outPoints, std::vector<std::uint64_t>& outIds, int& latency) -> bool;
};

// The shared reduce pipeline (GpuFieldReduce).
struct GpuFieldReducePipeline {
    godot::RID shader, pipeline;
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
};

// Render thread: the cell table, without a reduction (Fluid 3D's Collect fills it).
auto createFieldReadback(godot::RenderingDevice& device, const GpuFieldSourceConfig& config,
    std::shared_ptr<GpuFieldReadbackState>& out, godot::String& error) -> Result;

// Render thread, once per simulation step: the free ring slot to fill, or -1 (disabled or all in flight).
auto beginFieldReadback(GpuFieldReadbackState& state) -> int;
// Render thread, after the table was cleared and filled: queue its download into the slot.
auto queueFieldReadback(godot::RenderingDevice& device, const std::shared_ptr<GpuFieldReadbackState>& state, int slot) -> bool;

// Render thread: the cell table and its uniform set against the emitter's particle buffer.
auto setupFieldReadback(godot::RenderingDevice& device, const GpuFieldReducePipeline& pipeline, const godot::RID& particles,
    const GpuFieldSourceConfig& config, std::shared_ptr<GpuFieldReadbackState>& out, godot::String& error) -> Result;

// Render thread, once per simulation step after the interpreter wrote the particles: reduces and
// queues a download when enabled and a ring slot is free.
auto recordFieldReadback(godot::RenderingDevice& device, const GpuFieldReducePipeline& pipeline, std::uint32_t capacity,
    const std::shared_ptr<GpuFieldReadbackState>& state) -> bool;

// Render thread, when the source begins anew: nothing that it had before comes back.
void forgetFieldReadback(GpuFieldReadbackState& state);

void releaseFieldReadback(godot::RenderingDevice& device, std::shared_ptr<GpuFieldReadbackState>& state);

// Stable engine id of one GPU system instance as a World Field source.
auto fieldSourceId(const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
    const std::array<std::uint8_t, 16>& node) -> std::uint32_t;

// The host's scope of one instance (instance 0: the root effect).
auto fieldSourceScope(const std::array<std::uint8_t, 16>& container, std::uint64_t instance) -> SpawnableScope;

} // namespace liberafx::godot_adapter::gpu_detail
