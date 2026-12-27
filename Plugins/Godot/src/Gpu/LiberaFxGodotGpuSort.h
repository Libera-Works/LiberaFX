// #168 per-particle sort of a GPU Sprite / Model renderer in Godot (docs/design/particle-sort.md). Per frame, after the
// renderer's Render Graph, Core's list (#574, LiberaFxGodotGpuWork.h) sorts one (key, slot) per entry of a power-of-two
// table; the instance kernels then draw slot Order[rank].y at rank.
#pragma once

#include "LiberaFxGodotGpuWork.h"

#include <godot_cpp/classes/texture2drd.hpp>

namespace liberafx::godot_adapter::gpu_detail {

// One emitter's draw order. order: the sorted (key, slot) table (8 bytes per entry of a power-of-two table), or one
// zeroed entry when the renderer has no Sort Mode; buffers owns it. A sprite also has drawnSlots (the slot each instance draws, written
// by gpu-sprite-instances) and slotImage, its R32F copy the procedural sprite material reads (1024 instances per row).
struct GpuParticleSortResources {
    GpuKeptBuffers buffers;
    godot::RID order, drawnSlots, slotImage;
    godot::Ref<godot::Texture2DRD> slotTexture;
    std::uint32_t size = 0; // table entries; 0 = unsorted

    // Before anything binds order: the table for count particles, or the one entry.
    auto prepare(godot::RenderingDevice& device, bool sorted, std::uint32_t count) -> bool;
    // The sort of a frame. rows: the Render View (row-major, columns Right, Up, Forward, Position); input has the rest.
    auto record(godot::RenderingDevice& device, const GpuWorkPrograms& programs, const godot::RID& particles, const godot::RID& outputs,
        gpu_work::SortInput& input, const float* rows) -> bool;
};

} // namespace liberafx::godot_adapter::gpu_detail
