// The modules that change the screen, each as one full-screen triangle (#526, docs/design/post-process.md §5.3): the same way for the
// renderers whose scene colour a compute shader can write and those where it cannot. One set of shaders for all cameras. Render thread.
#pragma once
#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <godot_cpp/variant/rid.hpp>

#include <array>

namespace godot { class RenderingDevice; }

namespace liberafx::godot_adapter::screen_draw {

// What a pass reads beside the picture; invalid = nothing. depthRead: LiberaRadialBlurDistance.
struct Reads final
{
    godot::RID buffer, depth;
    std::array<float, 4> depthRead{1, 0, 1, 0};
};

// Draws `from`, changed by the module, over the whole of `to`. light: what a 1 in `from` stands for.
// False when it cannot be drawn (the log has one error).
auto module(godot::RenderingDevice& rd, const post_process::ModuleEntry& entry, const godot::RID& from, const godot::RID& to,
    const Reads& reads, float light) -> bool;
// The vector of the radial blur and the scene's depth for a material that has none (#556).
auto gather(godot::RenderingDevice& rd, const godot::RID& to, const Reads& reads) -> bool;
auto copy(godot::RenderingDevice& rd, const godot::RID& from, const godot::RID& to) -> bool;
// Extension shutdown.
void release();

} // namespace liberafx::godot_adapter::screen_draw
