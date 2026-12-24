// The picture of where the water of the Fluid 3Ds begins and ends on the ray of each pixel (#470, docs/design/fluid-3d.md): the global
// shader uniform libera_water_extent, which every translucent LIBERA material reads (LiberaWaterFade.h). One picture serves all cameras,
// which Godot draws one after the other: the water's effect fills its corner before the camera's transparent things, and the volume
// effect after them clears it.
#pragma once
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/vector2i.hpp>

namespace liberafx::godot_adapter::water_extent {
inline constexpr float kLbNoWater = 65504.0f;

// Main thread, as material_parameters::initialize: the shaders that name the uniform need it before they compile.
void initialize();
void release();
// Main thread: no effect has water any more. The materials read nothing until the next one.
void none();
// Render thread: the picture, when it holds `size`; else an empty one until the main thread has made it larger.
auto texture(godot::Vector2i size) -> godot::RID;
// Render thread: the picture as it is, or an empty one.
auto current() -> godot::RID;
// Render thread: a camera has written into it, or has cleared it.
void written(bool value);
auto isWritten() -> bool;
} // namespace liberafx::godot_adapter::water_extent
