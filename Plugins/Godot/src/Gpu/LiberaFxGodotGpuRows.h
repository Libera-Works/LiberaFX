// The Render Graph output rows of a GPU system on the CPU: what a renderer needs that makes one object of the scene per particle
// (#175 decals, #150 engine lights). At most three copies are on their way (LbReadbacks.h), so the rows are a few frames old.
#pragma once

#include "liberafx/engine/Gpu/LbReadbacks.h"

#include <godot_cpp/classes/rendering_device.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

struct GpuRowsReadback {
    std::shared_ptr<gpu::Readback> rows;     // made with the emitter's renderer (attachRows)
    std::atomic<std::uint64_t> ticket{0};    // main thread: what the owner asks with (draw::LightCard)
};

// Main thread, before the first record.
void attachRows(const Emitter& emitter, GpuRowsReadback& state);
// Render thread, after the Render Graph pass.
auto recordRowsReadback(godot::RenderingDevice& device, Emitter& emitter, GpuRowsReadback& state) -> bool;
// Main thread: the newest rows, once.
auto takeRows(GpuRowsReadback& state, std::vector<float>& out, std::uint64_t* ticket = nullptr) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
