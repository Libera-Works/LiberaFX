// What each camera's materials of the screen read (#526, docs/design/post-process.md §3): the values of all effects, merged by the runtime with
// the weights of the world's LiberaPostProcessController. Made once a frame on the main thread, right before the frame is drawn; the
// compositor reads it on the render thread.
#pragma once
#include "liberafx/engine/Renderer/LbRadialBlur.h"

#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace godot { class Camera3D; class Node; }

namespace liberafx::godot_adapter {
class LiberaPostProcessController;
class LiberaScreenRect;
}

namespace liberafx::godot_adapter::screen_values {

struct View final
{
    std::uint64_t camera = 0; // ObjectID
    godot::Transform3D transform;
    bool controlled = false; // the world has a Controller; without one every module is off
    // By number - 1; entry.module is 0 while the module is off. Distortion has its strength as its first value.
    std::array<post_process::ModuleEntry, post_process::kLbModules> modules{};
    std::uint32_t rects = 0;        // modules that a LiberaScreenRect of the view draws: one bit each, by number - 1
    std::vector<godot::RID> copies; // of the rects: what the buffer Distortion is copied into
    // #556: the places of the radial blur, merged, and how the pass reads them. The module holds the largest strength and the average centre.
    std::vector<post_process::RadialBlurPoint> blur;
    float blurOpacity = 1, blurTaps = 24;
    std::vector<godot::RID> blurCopies; // of the rects: what the pass Gather draws into
    auto on(post_process::Module module) const -> const post_process::ModuleEntry*;
};

// Any thread. By the camera's ObjectID, or for 0 the drawing camera that is nearest to `transform`. False: that camera is not known.
auto find(std::uint64_t camera, const godot::Transform3D& transform, View& view) -> bool;

// Main thread. The first Controller of the node's world that is on.
auto controllerOf(const godot::Node& node) -> const LiberaPostProcessController*;
// Whether another Controller of the same world came first.
auto isSecond(const LiberaPostProcessController& controller) -> bool;
void add(LiberaPostProcessController& controller);
void remove(LiberaPostProcessController& controller);
void add(LiberaScreenRect& rect);
void remove(LiberaScreenRect& rect);
// An effect asks for something, and its world has no Controller: said once.
void reportMissing(const godot::Node& effect);
// The name of the shader parameter, such as libera_radial_blur_strength.
auto parameterName(const post_process::ModuleProperty& property) -> godot::StringName;
void shutdown();

} // namespace liberafx::godot_adapter::screen_values
