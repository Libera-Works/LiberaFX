// GPU Metaball Renderer (docs/design/metaball-renderer.md) in Godot. After each step's Render Graph
// pass the generated gpu-metaball kernels (Clear, ReduceBounds, FinalizeBounds, ClearGrid, Splat,
// March, FinalizeDraw) reduce the live particles' bounds, splat their Wyvill fields into a density
// grid and march it into a triangle list in the host scene (Rows = the emitter's effect-to-host
// basis); the clamped vertex count is DrawArgs[0]. A small glue kernel (GpuMetaballPublish) then
// copies the triangles, wound as Godot front faces seen from outside, and the count into an RGBA32F
// image that the surface's spatial shader fetches by vertex index (LiberaFxGodotMetaballShaders.h).
// Nothing is read back to the CPU.
#pragma once

#include "LiberaFxGodotGpuWork.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

// The shared compute pipelines: the gpu-metaball kernels, and the publish glue.
struct GpuMetaballPipelines {
    GpuWorkPrograms surface;
    godot::RID publishShader, publishPipeline;

    auto ready() const -> bool { return publishPipeline.is_valid(); }
    auto create(godot::RenderingDevice& device, std::uint32_t kernels, godot::String& error) -> Result; // kernels: a bit for each (EffectPrograms)
};

// One emitter's surface: DrawArgs (4 uint), Vertices (maxVertices x 64 bytes), TriTable (4096 int), the published image, and what the
// work list of the kernels makes (#574).
// Device objects are freed by releaseMetaball, never by the destructor.
struct GpuMetaballResources {
    godot::RID triTable, drawArgs, vertices, output, publishSet;
    GpuKeptBuffers work;
    // liberafx::metaball::GpuVertexBudget(maxGridResolution): a multiple of 3, at most 3 x 262144.
    std::uint32_t maxVertices = 0;
    // Image rows of vertices; the count texel is (0, rows).
    std::uint32_t rows = 0;
    godot::Ref<godot::Texture2DRD> texture;
    godot::Ref<godot::MultiMesh> multiMesh;
};

// #181: the surface vertices (64 bytes each, three per triangle) and their count the publish glue copies into the
// surface image, shared by metaball surfaces and GPU ribbons drawn with an Engine Material (LiberaFxGodotGpuTopologySurface.cpp).
extern const char* const kLbGpuSurfacePublishSource;
// Allocates a surface's vertices (maxVertices rounded down to whole triangles), draw arguments and cleared image.
auto setupSurfaceBuffers(godot::RenderingDevice& device, std::uint32_t maxVertices, GpuMetaballResources& out,
    godot::String& error) -> Result;
// The publish glue's uniform set for a surface (shader: a pipeline compiled from kLbGpuSurfacePublishSource).
auto bindSurfacePublish(godot::RenderingDevice& device, const godot::RID& shader, GpuMetaballResources& out) -> godot::RID;
// Records the publish glue into an open compute list.
void recordSurfacePublish(godot::RenderingDevice& device, std::int64_t list, const godot::RID& pipeline,
    const godot::RID& uniforms, const GpuMetaballResources& resources);

// Allocates the buffers and the image.
auto setupMetaball(godot::RenderingDevice& device, const GpuMetaballPipelines& pipelines, std::int32_t maxGridResolution,
    GpuMetaballResources& out, godot::String& error) -> Result;
// Records the kernels over the emitter's particles and the publish glue in one compute list (after the Render Graph pass).
auto recordMetaball(godot::RenderingDevice& device, const GpuMetaballPipelines& pipelines, Emitter& emitter,
    GpuMetaballResources& resources) -> bool;
// The surface node under root (main thread): a top-level MultiMeshInstance3D of index-only chunks
// drawn with material, which gets the published image. Returns the node's instance id.
auto attachMetaball(godot::Node3D& root, const godot::Ref<godot::ShaderMaterial>& material,
    GpuMetaballResources& resources, bool castShadows) -> std::uint64_t;
// Unbinds the image from its texture wrapper (main thread; the node goes with the emitter's visual).
void detachMetaball(GpuMetaballResources& resources);
// Frees the device objects (render thread). Uniform sets go first, while they are still valid.
void releaseMetaball(godot::RenderingDevice& device, GpuMetaballResources& resources);

} // namespace liberafx::godot_adapter::gpu_detail
