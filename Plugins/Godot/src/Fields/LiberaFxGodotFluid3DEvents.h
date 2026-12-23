// The spray of a Fluid 3D's water on Godot's RenderingDevice (docs/design/fluid-spray.md, #399): the shader SDK module
// fluid-3d-surface-events writes particle records, and the Point Set publisher of GPU particles (LiberaFxGodotGpuPointSets.h)
// makes the Point Set from them, before the particles of the same frame step. Render thread only.
#pragma once
#include "LiberaFxGodotGpuPointSets.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::fluid3d {

// What a package says about one Point Set that the water fills.
struct SurfaceEventsConfig final {
    liberafx::gpu::Fluid3DEvents events{};
    gpu_detail::GpuPointSetPublishConfig publish{};
};

struct SurfaceEvents final {
    SurfaceEventsConfig config;
    godot::RID records, uniforms;
    // Its publish; the snapshot is made with the first frame that publishes.
    gpu_detail::GpuFluidPointSet source;
};
using SurfaceEventsList = std::vector<std::shared_ptr<SurfaceEvents>>;

// Makes the records and the set for each config; `published` is the fluid's Published buffer. False: error says why.
auto createSurfaceEvents(godot::RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings, const godot::RID& published,
    const std::vector<SurfaceEventsConfig>& configs, SurfaceEventsList& out, godot::String& error) -> bool;
// Writes the records of one frame. False: the device refused the compute list.
auto dispatchSurfaceEvents(godot::RenderingDevice& device, const SurfaceEvents& item, const liberafx::gpu::Fluid3DSettings& settings,
    const liberafx::gpu::Fluid3DEventConstants& constants) -> bool;
void releaseSurfaceEvents(godot::RenderingDevice& device, SurfaceEventsList& items);

} // namespace liberafx::godot_adapter::fluid3d
