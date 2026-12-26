// #300 material parameter values written on the GPU (docs/design/shared-materials.md, section 4.1): after a draw's instance
// kernel, gpu-instance-parameters reads the same Render Graph outputs in the same order into a scratch buffer, and a copy
// pass puts them in the draw's range of the shared texture (Render/LiberaFxGodotMaterialParameters.h).
#pragma once

#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>

namespace liberafx {
struct CoordinateBasis;
}

namespace liberafx::godot_adapter::material_parameters {
struct Layout;
}

namespace liberafx::godot_adapter::gpu_detail {

struct GpuLiveResources;

// #375, for the world ports (liberafx::draw::MaterialParameterPass::effectToHost): how the host's x, y and z (three rows) come from
// the effect's axes, times the units in a metre.
using WorldAxes = std::array<float, 9>;
auto worldAxes(const CoordinateBasis& basis) -> WorldAxes;
auto worldAxes(const std::array<float, 12>& effectToHost) -> WorldAxes; // affine rows that hold a basis only

// One draw's bindings (render thread), made again when a buffer they name is another one.
struct GpuParameterPass final {
    godot::RID constants, valueSet, ownSet;
    godot::RID outputs, order, channels;
    std::uint32_t capacity = 0, flags = 0;
    WorldAxes axes{};
};

// What a frame of one draw writes: capacity particles times parts instances, as its instance kernel wrote them.
struct GpuParameterDraw final {
    const material_parameters::Layout* layout = nullptr;
    std::uint32_t firstTexel = 0, capacity = 0, parts = 1, outputStride = 0;
    bool partMajor = false; // a CPU sprite's instances: part by part
    bool ordered = false;   // order names the slots
    WorldAxes axes{};
    godot::RID outputs, order;
    godot::RID channels;    // a sprite's channels 4-19, four float4 an instance
    const GpuLiveResources* live = nullptr; // a GPU draw of its live instances only
};

// Render thread.
auto recordMaterialParameters(godot::RenderingDevice& device, GpuParameterPass& pass, const GpuParameterDraw& draw) -> bool;
void releaseParameterPass(godot::RenderingDevice& device, GpuParameterPass& pass);

// Main thread. A texture of rows rows holding what the present one holds, invalid when the device refuses; waits for the
// render thread. The present one lives until releaseOldParameterTexture.
auto growParameterTexture(std::uint32_t rows) -> godot::RID;
void releaseOldParameterTexture();
// The CPU path's values, whole texels from firstTexel on.
void uploadParameterValues(std::uint32_t firstTexel, const godot::PackedByteArray& values);
void releaseParameterStore(); // the texture and the scratch buffer
// Render thread: the two programs, ahead of the first draw that needs them (prewarm, #304).
auto prepareParameterPrograms(godot::RenderingDevice& device, bool worldPorts, godot::String& error) -> liberafx::Result;
auto parameterDispatches() -> std::uint64_t; // tests: draws written since the process started

} // namespace liberafx::godot_adapter::gpu_detail
