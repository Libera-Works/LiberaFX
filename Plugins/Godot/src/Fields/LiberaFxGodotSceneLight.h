// The main light of a Godot scene, for a lit Fluid 3D (docs/design/fluid-3d-light.md §4) and the Scene Light card (#529): its brightest directional light and
// the ambient colour of its Environment, taken once per frame and world. Main thread.
#pragma once
#include "liberafx/engine/Host/LbSceneLight.h"
#include <godot_cpp/variant/vector3.hpp>

namespace godot { class Node; class Viewport; }

namespace liberafx::godot_adapter::fluid3d {

// Core's scene light, `towards` in world axes.
// owner: the effect's node; its "scene_light" (NodePath) names a DirectionalLight3D to use in place of the brightest one.
auto sceneLight(godot::Node& owner, godot::Viewport& viewport) -> liberafx::SceneLight;
void releaseSceneLights();

} // namespace liberafx::godot_adapter::fluid3d
