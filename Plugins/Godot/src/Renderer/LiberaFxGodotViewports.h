#pragma once

#include <cstdint>
#include <vector>

namespace liberafx::godot_adapter::viewports {

// #386 the one list of viewports that draw this process frame (ObjectIDs; the root first), for whatever asks "does any
// camera see this": the visibility skip (LiberaFxGodotDrawVisibility) and the cameras of LOD and per-camera draws
// (LiberaFxGodotLodViews). The root window always counts; a SubViewport while its update mode is not Disabled (a hidden
// SubViewportContainer sets that); another Window while it is visible; none with disable_3d. Update Once keeps
// counting and When Visible counts always, because Godot does not tell whether they draw: at worst a draw is built that
// nobody sees, never the reverse. Main thread; collected at most once per process frame.
auto drawing() -> const std::vector<std::uint64_t>&;
// A viewport began to draw in this frame (#125: a View Place woke): the next drawing() looks again.
void changed();

} // namespace liberafx::godot_adapter::viewports
