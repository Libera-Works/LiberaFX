// The modules that change the screen, each as one full-screen triangle (#526, docs/design/post-process.md §5.3): the same way for the
// renderers whose scene colour a compute shader can write and those where it cannot. One set of shaders for all cameras. Render thread.
#pragma once
#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <godot_cpp/variant/rid.hpp>

namespace godot { class RenderingDevice; }

namespace liberafx::godot_adapter::screen_draw {

// Draws `from`, changed by the module, over the whole of `to`. buffer: what Distortion reads, else unused. light: what a 1 in `from` stands for.
// False when it cannot be drawn (the log has one error).
auto module(godot::RenderingDevice& rd, const post_process::ModuleEntry& entry, const godot::RID& from, const godot::RID& to,
    const godot::RID& buffer, float light) -> bool;
auto copy(godot::RenderingDevice& rd, const godot::RID& from, const godot::RID& to) -> bool;
// Extension shutdown.
void release();

} // namespace liberafx::godot_adapter::screen_draw
