// The spray of a Fluid 3D's water on Godot's RenderingDevice (docs/design/fluid-spray.md, #399): the list of the fluid
// (LbGpuWorkFluids.h) writes particle records, and the Point Set publisher of GPU particles (LiberaFxGodotGpuPointSets.h)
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

struct SurfaceEvents final {
    std::shared_ptr<const gpu_payload::SurfaceEvents> config; // in the package
    godot::RID records;
    // Its publish; the snapshot is made with the first frame that publishes.
    gpu_detail::GpuFluidPointSet source;
};
using SurfaceEventsList = std::vector<std::shared_ptr<SurfaceEvents>>;

// Makes the records for each Point Set that the water fills. False: error says why.
auto createSurfaceEvents(godot::RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings,
    const std::shared_ptr<const gpu_payload::Fluid3D>& described, SurfaceEventsList& out, godot::String& error) -> bool;
void releaseSurfaceEvents(godot::RenderingDevice& device, SurfaceEventsList& items);

} // namespace liberafx::godot_adapter::fluid3d
