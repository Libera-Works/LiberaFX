// The bloom of the Post Process Screens (#387, docs/design/post-process.md): Godot's glow runs after the composite, with
// the numbers of the Environment that the camera draws with. So a camera with a bloom change draws with a copy of that
// Environment, whose glow is stronger or weaker. The game's own resource is never changed: it may be saved, and other
// cameras draw with it. Main thread.
#pragma once
#include <cstdint>

namespace godot { class Camera3D; }

namespace liberafx::godot_adapter::bloom {

// This frame `camera` draws with `delta` on its glow intensity (0: with the Environment it has).
void apply(godot::Camera3D& camera, float delta);
// Right before the picture is drawn, after every apply: cameras that got none draw with their own Environment again.
void endFrame();
// Is a camera left that draws with a copy?
auto active() -> bool;
// Extension shutdown.
void shutdown();

}
