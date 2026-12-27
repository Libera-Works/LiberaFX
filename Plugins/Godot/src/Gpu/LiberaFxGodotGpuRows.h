// The Render Graph output rows of a GPU system on the CPU: what a renderer needs that makes one object of the scene per particle
// (#175 decals, #150 engine lights). Downloaded asynchronously, at most three at once; a busy ring skips a frame and never waits,
// so the rows are a few frames old.
#pragma once

#include <godot_cpp/classes/rendering_device.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

// Render thread and download callbacks, under lock.
struct GpuRowsReadback {
    static constexpr std::uint32_t Ring = 3;

    std::mutex lock;
    std::array<bool, Ring> pending{};
    std::vector<float> latest;
    std::array<std::uint64_t, Ring> tickets{};
    std::uint64_t ticket = 0, latestTicket = 0; // what the owner asks with (draw::LightCard), and what came back
    bool fresh = false;
    std::uint64_t queued = 0, received = 0;
};

// Render thread, after the Render Graph pass: queues one download of the output rows unless the ring is full.
auto recordRowsReadback(godot::RenderingDevice& device, Emitter& emitter, const std::shared_ptr<GpuRowsReadback>& state) -> bool;
// Main thread: the newest rows, once.
auto takeRows(GpuRowsReadback& state, std::vector<float>& out, std::uint64_t* ticket = nullptr) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
