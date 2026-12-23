// The light that a Godot scene puts on a lit Fluid 3D (docs/design/fluid-3d-light.md §4): its brightest directional light and
// the ambient colour of its Environment, taken once per frame and world. Main thread.
#pragma once
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include <godot_cpp/variant/vector3.hpp>

namespace godot { class Node; class Viewport; }

namespace liberafx::godot_adapter::fluid3d {

// Core's scene light with `towards` in world axes: the caller turns it into the axes of each fluid's box.
// owner: the effect's node; its "fluid_light" (NodePath) names a DirectionalLight3D to use in place of the brightest one.
auto sceneLight(godot::Node& owner, godot::Viewport& viewport) -> liberafx::gpu::Fluid3DSceneLight;
void releaseSceneLights();

} // namespace liberafx::godot_adapter::fluid3d
