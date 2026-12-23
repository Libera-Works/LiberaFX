// The light grid of a lit Fluid 3D on Godot's RenderingDevice (docs/design/fluid-3d-light.md): the shader SDK module
// fluid-3d-light, with the sizes and constants of liberafx/engine/Fields/LbFluid3DLight.h. Render thread only.
#pragma once
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

namespace liberafx::godot_adapter::fluid3d {

struct LightGrid final {
    // grid: what the lit draw reads. embers: only when a fire lights its smoke.
    godot::RID grid, embers, sampler, standIn, output, emberSet, lightSet;
};

// Makes the textures and sets for `settings` (lit); fields and heat are the volume textures. False: error says why.
auto createLightGrid(godot::RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings, const godot::RID& fields,
    const godot::RID& heat, LightGrid& out, godot::String& error) -> bool;
// Fills the grid, after the volume textures. False: the device refused the compute list.
auto dispatchLightGrid(godot::RenderingDevice& device, const LightGrid& light, const liberafx::gpu::Fluid3DLightPlan& plan) -> bool;
void releaseLightGrid(godot::RenderingDevice& device, LightGrid& light);

} // namespace liberafx::godot_adapter::fluid3d
