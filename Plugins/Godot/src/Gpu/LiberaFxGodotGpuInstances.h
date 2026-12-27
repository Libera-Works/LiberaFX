// The instances of a sprite or model draw (#574): Core's list, gpu-sprite-instances or gpu-model-instances, for GPU particles and for the
// CPU sprites and models that are drawn on the GPU. The kernels write the MultiMesh's own buffer. Render thread.
#pragma once

#include "LiberaFxGodotGpuWork.h"

#include <array>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuInstanceBuffers {
    godot::RID particles, outputs, order, instances;
    // Sprites: the timeline records, four float4 and the drawn slot of each instance, and how many instances those two have room for.
    godot::RID timeline, channels, drawnSlots;
    std::uint32_t room = 0;
    godot::RID groups; // group counts written on the GPU, at groupsOffset; not valid: every instance
    std::uint32_t groupsOffset = 0;
};

// The rows of a sprite: effect to the space of the instances, then the quad's own axes, its Z toward the viewer.
void spriteInstanceRows(gpu_work::InstancesInput& input, const float* effectToHost);
// kept: of this renderer and this group of cameras. open: as in recordGpuWork.
auto recordInstances(godot::RenderingDevice& device, const GpuWorkPrograms& programs, gpu_work::Module module, const gpu_work::InstancesInput& input,
    const GpuInstanceBuffers& buffers, GpuKeptBuffers& kept, std::int64_t* open = nullptr) -> bool;

} // namespace liberafx::godot_adapter::gpu_detail
