// #631: the models that mirror their mesh. Godot draws all instances of a MultiMesh with one front side, which it takes from the transform of the
// node, so these get a second MultiMesh whose node is mirrored. Only the GPU knows which models are mirrored: Core's list looks for the first one
// now and then and the answer comes some frames later (GPU particles; the draws of CPU particles have their second MultiMesh from the start).
#pragma once

#include "LiberaFxGodotGpuWork.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace liberafx::godot_adapter::material_parameters {
class Values;
}
namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;
struct GpuLiveResources;

// What the last read-back said. Its answer may come after the draw is gone.
struct GpuMirrorWatch {
    std::atomic<bool> pending{false}, answered{false}, seen{false};
};

// The mirrored models of one MultiMesh. There is a node from the first one seen on.
struct GpuMirror {
    std::shared_ptr<GpuMirrorWatch> watch = std::make_shared<GpuMirrorWatch>();
    godot::Ref<godot::MultiMesh> multiMesh;
    std::uint64_t visualId = 0;
    GpuKeptBuffers work; // render thread, as turn
    std::uint32_t turn = 0;
};

// Render thread: the pass of Core's list; mirrored not valid: only look. seen: the word to read back, not valid when this list does not look.
auto recordMirroredModels(godot::RenderingDevice& device, const GpuWorkPrograms& programs, std::uint32_t instances, std::uint32_t turn,
    const godot::RID& buffer, const godot::RID& mirrored, const godot::RID& groups, GpuKeptBuffers& kept, godot::RID& seen) -> bool;
// Never waits; without an answer on its way already.
void askMirrored(godot::RenderingDevice& device, const godot::RID& seen, const std::shared_ptr<GpuMirrorWatch>& watch);

// Render thread, after everything that reads all instances in one buffer: the current MultiMesh of a model emitter.
auto recordMirror(godot::RenderingDevice& device, const GpuWorkPrograms& programs, Emitter& emitter) -> bool;
// Main thread, after the node of the draw was placed for this frame: its second node follows it in everything.
void updateMirror(const GpuLiveResources& live, GpuMirror& mirror, const godot::Ref<godot::MultiMesh>& multiMesh, godot::GeometryInstance3D& node,
    material_parameters::Values* parameters, const std::array<float, 4>* lodFade);

} // namespace liberafx::godot_adapter::gpu_detail
