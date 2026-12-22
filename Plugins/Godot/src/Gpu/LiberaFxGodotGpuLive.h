// #295 Godot draws only the live instances of a GPU Sprite / Model renderer (docs/design/gpu-children.md §9). Its
// MultiMesh is allocated with Godot's indirect commands; each present the generated gpu-live-instances kernels write a
// draw order with the live slots first and their count, the instance kernels run over the live rows (indirect
// dispatch), and the count is copied into the MultiMesh's command buffer. All on the GPU: no readback, never a frame
// late. A draw that cannot use it (decideLive) keeps one instance per slot, dead ones as all-zero rows.
#pragma once

#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

struct GpuLivePipelines {
    enum Kernel : std::uint32_t { Mark, Blocks, Finish, Compact, Count };
    std::array<godot::RID, Count> shaders{}, pipelines{};

    auto ready() const -> bool { return pipelines[Compact].is_valid(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
};

// One emitter's live draw. The buffers come with the first present (render thread); every camera group's copy
// (GpuFadeVariant) draws the same particles, so they share these and each gets the count in its own command buffer.
struct GpuLiveResources {
    bool enabled = false;          // main thread, at attachment
    bool lodsDrawCapacity = false; // #386: not enabled only because the model's mesh has LODs (statistics)
    std::uint32_t surfaces = 0;    // the mesh's surfaces (one indirect command each), main thread per publish
    std::uint64_t meshId = 0;      // the mesh the commands were made for, and its in-place changes then
    std::uint32_t meshRevision = 0;
    // #295 the sprite material reads the particle_state texture (a Procedural Material, or an Engine Material that declares
    // it); without a reader the copy of every slot into it is skipped.
    bool readsState = false;
    godot::RID live, order, counts;
    std::array<godot::RID, GpuLivePipelines::Count> uniforms{};
};

// Fewer instances than this draw one per slot: the counting passes cost more than the dead vertices they save.
inline constexpr std::uint32_t kLbLiveMinimumInstances = 1024;
// #386: a mesh with LODs keeps the live draw off; from this many vertices per draw (every slot of the renderer x the
// mesh's vertices) that is worth a warning. A million vertices is a fraction of a millisecond on a desktop GPU; below it
// the dead slots cannot be what makes a scene slow, and the statistics still count the draw.
inline constexpr std::uint64_t kLbLodWarningVertices = 1'000'000;
inline constexpr std::uint32_t kLbLiveInstanceGroups = 0, kLbLiveChannelGroups = 12, kLbLiveInstances = 28; // Counts, bytes

// Main thread: gives a MultiMesh its zeroed instance buffer, with indirect commands when the emitter draws live.
void allocateInstances(const GpuLiveResources& live, godot::MultiMesh& multiMesh);
// Main thread, at attachment: whether this renderer draws only its live instances (live.enabled), or could but for its
// mesh's LODs (live.lodsDrawCapacity, warned once per mesh from kLbLodWarningVertices).
void decideLive(const Emitter& emitter, const godot::Ref<godot::Mesh>& mesh, GpuLiveResources& live);
// Main thread, every publish: the instance count Godot sees and, when the mesh changed in place, new commands for it.
void publishInstanceCount(Emitter& emitter);
// Main thread, at attachment: whether a sprite's material reads the published particle state.
auto readsParticleState(const Emitter& emitter, const godot::Ref<godot::ShaderMaterial>& material) -> bool;

// Render thread, once per present before the instance kernels: the order and the counts.
auto recordLiveOrder(godot::RenderingDevice& device, const GpuLivePipelines& pipelines, Emitter& emitter) -> bool;
// The instance kernels' dispatch inside a compute list: the live rows, or groups without the live draw.
void dispatchInstances(godot::RenderingDevice& device, std::int64_t list, const GpuLiveResources& live, std::uint32_t offset,
    std::uint32_t groups);
// After the instance kernels: the live count into the current MultiMesh's indirect commands.
auto recordLiveCommands(godot::RenderingDevice& device, Emitter& emitter) -> bool;
void releaseLive(godot::RenderingDevice& device, GpuLiveResources& live);
void releaseLiveMeshes(); // extension unload
void setGpuLiveDraw(bool enabled) noexcept; // tests: draws attached while off keep one instance per slot

} // namespace liberafx::godot_adapter::gpu_detail
