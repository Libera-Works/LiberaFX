// The buffer Radial Blur of one view (#556, docs/design/post-process.md §10.7): where the picture is smeared, and which way. A quarter of
// the view in each direction; only while a camera sees a place of the blur. Render thread.
#pragma once
#include "liberafx/engine/Renderer/LbRadialBlur.h"

#include <godot_cpp/variant/rid.hpp>

#include <array>
#include <vector>

namespace godot { class RenderSceneBuffersRD; class RenderSceneData; class RenderingDevice; }

namespace liberafx::godot_adapter::radial_blur {

struct Buffer final
{
    godot::RID texture;     // invalid: no blur in this view
    godot::RID depth;       // of the scene, one sample for each pixel
    std::array<float, 4> depthRead{1, 0, 1, 0}; // LiberaRadialBlurDistance
    bool resolves = false;  // the depth has several samples, and the engine must resolve it before our passes
};

auto draw(godot::RenderingDevice& rd, godot::RenderSceneBuffersRD& buffers, const godot::RenderSceneData& scene,
    const std::vector<post_process::RadialBlurPoint>& points) -> Buffer;
// Extension shutdown.
void release();

} // namespace liberafx::godot_adapter::radial_blur
