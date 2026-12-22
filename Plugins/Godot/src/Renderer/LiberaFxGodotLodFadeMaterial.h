// #285 (docs/design/quality-lod.md §8.2.9): LOD Fade as a per-view constant a material reads. A shader declares
// `instance uniform vec4 libera_lod_fade`; each group of cameras that sees one value has its own RenderingServer instance,
// and the value is that instance's: no material or multimesh changes. Stored as (1 - fade, 1 - progress, direction, 0), so
// the default (zero) is fully shown.
#pragma once
#include "LiberaFxGodotLodViews.h"
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

namespace liberafx::godot_adapter::lod_fade_material {
// The declaration a built-in Procedural Material shader starts with: the instance uniform when its program has the LOD
// Fade operation, else a constant (an instance uniform costs every instance a slot in the global uniform buffer).
inline constexpr auto kLbInstanceUniform = "instance uniform vec4 libera_lod_fade = vec4(0.0);\n";
inline constexpr auto kLbShown = "const vec4 libera_lod_fade = vec4(0.0);\n";
inline auto declaration(bool reads) -> godot::String { return reads ? kLbInstanceUniform : kLbShown; }

// Whether the material's shader (or a next pass') reads the value; remembered per shader, looked at again every
// kLbRescanFrames frames so an edited shader counts. Main thread.
auto reads(const godot::Ref<godot::Material>& material) -> bool;
auto reads(const godot::Ref<godot::Mesh>& mesh) -> bool; // any surface's material
// Writes the current group's value (lod_views::ScopedVariant) of the draw key to one instance.
void apply(const godot::RID& instance, std::uint64_t key);
void apply(const godot::RID& instance, const double fade[4]);
void releaseShaders(); // forgets the remembered shaders (extension unload)
} // namespace liberafx::godot_adapter::lod_fade_material
