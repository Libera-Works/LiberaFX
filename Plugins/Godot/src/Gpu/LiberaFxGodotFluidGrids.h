// The coarse grids of tagged fluids in Godot (docs/design/field-kinds.md §7.1): the fluid's FieldGrid kernels reduce its velocity and density
// once per frame after its steps, into the Divergence scratch. GPU readers copy it on the GPU (#455, FluidGridShare); the CPU gets it as a source
// of Core's (LiberaFxGodotGpuSources.h).
#pragma once

#include "LiberaFxGodotGpuSources.h"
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
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// A fluid with tags, as a source of Fluid Fields: Core reads its coarse grid for the CPU, and readers on the GPU copy the one that is made there.
struct FluidField : HostSource {
    gpu::FluidFieldGrid gpuGrid{};
    std::atomic<std::uint64_t> frame{0}; // main thread: the frame of the step (fluidGridFrame)
    std::atomic<int> grids{0}; // test hooks: grids made on the GPU
};
// Null: it has no tags.
auto makeFluidField(const gpu_payload::FluidField& described) -> std::shared_ptr<FluidField>;

// #455: the grids on the GPU, for the readers of every effect.
auto fluidGridFrame() -> std::uint64_t; // main thread: the number of this frame
auto fluidPicture() -> std::uint64_t;   // main thread: the same for the limit of the fluids (LbFluidBudget.h); 0 in a step apart
// Main thread. While it lives, one step of a sequence of pictures that is not shown in real time: the limit does not act. At its end the render
// thread waits until the graphics card has done the step.
struct FluidStepApart final {
    FluidStepApart();
    ~FluidStepApart();
    FluidStepApart(const FluidStepApart&) = delete;
    auto operator=(const FluidStepApart&) -> FluidStepApart& = delete;
};
// Render thread, before the fluid's first step of the frame.
void beginFluidGrid(godot::RenderingDevice& device, FluidField& field);
// Render thread, after FieldGridGpu wrote the grid into `grid`.
void fluidGridMade(FluidField& field, const godot::RID& grid, const std::array<double, 16>& domainToEffect);
// Render thread, before the fluid's buffers go.
void removeFluidGrid(godot::RenderingDevice& device, FluidField& field);
// Render thread: uploads a reader's words (the first `upload` of `count`) and copies the grids that they read behind them.
// The buffer holds world_field_pack::blockWords. late: the reader is a fluid in a loop, which takes
// the grids of the frame before.
// sent: of this reader; the words that never change go only once to a buffer (world_field_pack::stillWords, #513).
struct SentStillWords {
    godot::RID buffer;
    liberafx::world_field_pack::StillWords words;
};
auto uploadWorldFieldWords(godot::RenderingDevice& device, const godot::RID& buffer, godot::PackedByteArray& words, std::uint32_t count,
    std::uint32_t upload, std::uint64_t frame, bool late, SentStillWords& sent) -> bool;

// The packed World Fields that push a fluid (world-layers.md §4.6, #191). Render thread. No buffer until the first frame that has words;
// it has that size then, and grows geometrically. No frame is dropped.
struct FluidWorldFields {
    godot::RID buffer;
    std::uint32_t capacity = 0; // words
    SentStillWords sent;

    // The words of this frame, with the grids that they read behind them; blockWords: of both.
    auto upload(godot::RenderingDevice& device, godot::PackedByteArray& words, std::uint64_t frame, bool late, std::uint32_t& blockWords) -> bool;
    void release(godot::RenderingDevice& device);
};

// #515: the seconds that a fluid of this scope simulates in a step of its effect. A Paused pin holds the scope: none of them while it
// stands still, and startTime moves on with it. fixedStep: of the last advance, or -1 without steps.
auto fluidStepSeconds(const SpawnableHost& host, const std::array<std::uint8_t, 16>& containerId, GeneratorInstanceId instanceId, int fixedStep,
    double elapsed, double delta, double& startTime) -> double;

// Column-major domain -> effect (as the fluids pass it to their kernels) to row-major.
template <typename T>
auto rowMajor(const std::array<T, 16>& columns) -> std::array<double, 16>
{
    auto rows = std::array<double, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) rows[row * 4 + column] = static_cast<double>(columns[column * 4 + row]);
    return rows;
}

} // namespace liberafx::godot_adapter::gpu_detail
