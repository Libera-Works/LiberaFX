// GPU Metaball Renderer (docs/design/metaball-renderer.md) in Godot. After each step's Render Graph
// pass the generated gpu-metaball kernels (Clear, ReduceBounds, FinalizeBounds, ClearGrid, Splat,
// March, FinalizeDraw) reduce the live particles' bounds, splat their Wyvill fields into a density
// grid and march it into a triangle list in the host scene (Rows = the emitter's effect-to-host
// basis); the clamped vertex count is DrawArgs[0]. A small glue kernel (GpuMetaballPublish) then
// copies the triangles, wound as Godot front faces seen from outside, and the count into an RGBA32F
// image that the surface's spatial shader fetches by vertex index (LiberaFxGodotMetaballShaders.h).
// Nothing is read back to the CPU.
#pragma once

#include "liberafx/LbSpawnableHost.h"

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

// The shared compute pipelines: the seven gpu-metaball kernels, then the publish glue.
struct GpuMetaballPipelines {
    static constexpr auto kernels = 7u, publish = 7u;
    std::array<godot::RID, kernels + 1u> shaders{}, pipelines{};

    auto ready() const -> bool { return pipelines[publish].is_valid(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
    void release(godot::RenderingDevice& device);
};

// One emitter's surface: persistent buffers (Bounds 16 uint, Grid maxRes^3 x 5 uint, DrawArgs 4 uint,
// Vertices maxVertices x 64 bytes, TriTable 4096 int), the published image and its uniform sets.
// Device objects are freed by releaseMetaball, never by the destructor.
struct GpuMetaballResources {
    godot::RID triTable, bounds, grid, drawArgs, vertices, output;
    std::array<godot::RID, GpuMetaballPipelines::kernels + 1u> uniforms{};
    // liberafx::metaball::GpuVertexBudget(maxGridResolution): a multiple of 3, at most 3 x 262144.
    std::uint32_t maxVertices = 0;
    std::uint32_t gridResolution = 0, gridWords = 0;
    // Image rows of vertices; the count texel is (0, rows).
    std::uint32_t rows = 0;
    godot::Ref<godot::Texture2DRD> texture;
    godot::Ref<godot::MultiMesh> multiMesh;
};

// This frame's kernel constants (the gpu-metaball push constant block).
struct GpuMetaballFrame {
    std::uint32_t capacity = 0, outputStride = 0;
    std::uint32_t particleBase = 0; // #278: the drawn particles' first slot (a pooled system's)
    std::array<std::uint32_t, 4> slots{}; // position, radius, weight, color
    float isoLevel = 0.5f, voxelSize = 0.1f;
    std::uint32_t maxGridResolution = 48;
    std::array<float, 12> rows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}; // effect world to host scene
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

// Allocates the buffers, image and uniform sets against the particle and Render Graph output buffers.
auto setupMetaball(godot::RenderingDevice& device, const GpuMetaballPipelines& pipelines, const godot::RID& particles,
    const godot::RID& renderOutputs, std::int32_t maxGridResolution, GpuMetaballResources& out, godot::String& error) -> Result;
// Records the seven kernels and the publish glue in one compute list (after the Render Graph pass).
auto recordMetaball(godot::RenderingDevice& device, const GpuMetaballPipelines& pipelines, const GpuMetaballFrame& frame,
    const GpuMetaballResources& resources) -> bool;
// The surface node under root (main thread): a top-level MultiMeshInstance3D of index-only chunks
// drawn with material, which gets the published image. Returns the node's instance id.
auto attachMetaball(godot::Node3D& root, const godot::Ref<godot::ShaderMaterial>& material,
    GpuMetaballResources& resources) -> std::uint64_t;
// Unbinds the image from its texture wrapper (main thread; the node goes with the emitter's visual).
void detachMetaball(GpuMetaballResources& resources);
// Frees the device objects (render thread). Uniform sets go first, while they are still valid.
void releaseMetaball(godot::RenderingDevice& device, GpuMetaballResources& resources);

} // namespace liberafx::godot_adapter::gpu_detail
