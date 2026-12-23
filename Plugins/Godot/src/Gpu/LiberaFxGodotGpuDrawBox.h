// What an editor's preview measures of GPU draws (#413, docs/design/bounds.md, "What the preview measures"): the box of the sprites,
// models and strips that were drawn, in the space of their Bounds. Only a player whose preview asked for it
// (LiberaFxEffect::_set_measure_draw_boxes) has a GpuDrawBoxes: in a game nothing is compiled, dispatched or downloaded.
#pragma once

#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbDrawnBox.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

// One renderer: the GPU program's node, the renderer in it (its flow id, or a Ribbon Renderer's node id), and whether its
// Bounds are a Camera box (then the box is given around the camera).
using GpuDrawBoxKey = std::tuple<std::array<std::uint8_t, 16>, std::string, bool>;

// Everything the effect drew since its preview began, over all its plays and Spawnable instances. The player keeps it, so what a short
// effect drew last still counts when it is over.
struct GpuDrawBoxLog {
    std::mutex lock;
    std::map<GpuDrawBoxKey, host::DrawnBoxSeen> seen;
};

// Where the main thread placed one draw this frame, for the render thread.
struct GpuDrawBoxPlace {
    bool valid = false;
    GpuDrawBoxKey key;
    std::array<double, 12> toBox{};   // the draw's places to its Bounds' space
    std::array<double, 3> camera{};   // the camera there
    std::array<double, 3> meshCentre{}, meshExtent{};
};

// One draw's six words and its download: one at a time, so a frame that finds it busy is left out, never waited for.
struct GpuDrawBoxPass {
    godot::RID words, uniforms, measured; // measured: the first buffer that uniforms reads
    struct Download {
        std::mutex lock;
        bool pending = false;
        GpuDrawBoxKey key;
        std::array<double, 3> camera{};
        std::weak_ptr<GpuDrawBoxLog> log;
    };
    std::shared_ptr<Download> download;
};

struct GpuDrawBoxes {
    std::shared_ptr<GpuDrawBoxLog> log;
    godot::RID instanceShader, instancePipeline, stripShader, stripPipeline;
};

// Main thread, each frame after the particles were placed: where each draw is, seen from its Bounds.
void placeDrawBoxes(std::vector<Emitter>& emitters, const godot::Node3D* root, const SpawnableHost& host);
// Render thread, after the draw's instances or strips were written: measures them when no download of this draw is on its way.
// False when the device refused.
auto recordDrawBox(godot::RenderingDevice& device, GpuDrawBoxes& boxes, Emitter& emitter, godot::String& error) -> bool;
auto recordStripBoxes(godot::RenderingDevice& device, GpuDrawBoxes& boxes, Emitter& emitter, godot::String& error) -> bool;
// One Dictionary per renderer (LiberaFxEffect::_get_draw_boxes).
auto drawBoxes(GpuDrawBoxLog& log) -> godot::Array;
void releaseDrawBoxes(godot::RenderingDevice& device, std::vector<GpuDrawBoxPass>& passes);

} // namespace liberafx::godot_adapter::gpu_detail
