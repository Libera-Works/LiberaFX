// Metaball Renderer materials (docs/design/metaball-renderer.md) in Godot. The CPU surface is an
// ArrayMesh with vertex colours; the GPU surface is read by its vertex shader from the RGBA32F image
// the GPU metaball publish kernel writes (4 texels per vertex: position, normal, colour, uv), with
// the clamped vertex count in texel (0, metaball_count_row). Triangles face outward in Godot's
// winding (clockwise front faces) on both paths, so the surfaces cull back faces.
#pragma once
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <cstdint>

namespace liberafx::godot_adapter::metaball_shaders {
// The published image: this many vertices per row, four texels each.
constexpr std::uint32_t kLbVerticesPerRow = 1024;
constexpr std::uint32_t kLbTexelsPerVertex = 4;
// One index-only mesh chunk (whole triangles); the MultiMesh instance picks the chunk.
constexpr std::uint32_t kLbChunkVertices = 6144;

// The built-in default metaball surface on the CPU: lit, opaque, albedo = the exact vertex colour (CUSTOM0).
auto defaultCpuMaterial() -> godot::Ref<godot::Material>;
// A Procedural Material on the CPU surface: its pixel program times the vertex colour.
auto proceduralCpuShader(procedural_adapter::Blend blend, bool doubleSided, bool lodFade = false) -> godot::Ref<godot::Shader>;
// The GPU surface's built-in default: lit, opaque, albedo = the published vertex colour.
auto defaultGpuShader() -> godot::Ref<godot::Shader>;
// A Procedural Material on the GPU surface.
auto proceduralGpuShader(procedural_adapter::Blend blend, bool doubleSided, bool lodFade = false) -> godot::Ref<godot::Shader>;
// True for an Engine Material that can draw the GPU surface: a ShaderMaterial whose shader includes
// shaders/libera_metaball.gdshaderinc (it declares libera_metaball_gpu) and so fetches the vertices.
auto fetchesGpuSurface(const godot::Ref<godot::Material>& material) -> bool;
// True for a ShaderMaterial of a spatial shader with a uniform of that name.
auto declares(const godot::Ref<godot::Material>& material, const char* name) -> bool;
// Drops the cached shaders (extension unload, before the RenderingServer goes away).
void releaseShaders();
} // namespace liberafx::godot_adapter::metaball_shaders
