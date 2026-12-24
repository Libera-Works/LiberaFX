// #341 (docs/design/ribbon-materials.md): a Procedural Material on a ribbon runs in the strip's pixels, on CPU, Direct and GPU
// ribbons. Its particle values are rows of texels, one row a strip point; a vertex has the row its segment starts at and the
// place along the segment, and LiberaRibbonProgram reads that row and the next.
#pragma once
#include "LiberaFxGodotSurface.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <cstdint>

namespace liberafx::godot_adapter::ribbon_material {
// The pixel program of a ribbon shader, to stand before its vertex() and fragment(): LIBERA_RIBBON_PROGRAM and
//   vec4 LiberaRibbonProgram(vec2 uv, ParticleMaterialValues ribbon), with ribbon = LIBERA_RIBBON_PARTICLE(color, row, place, view),
// for which the shader defines LIBERA_RIBBON_SURFACE
// the material's colour times the strip's. values: the ribbon has rows; without them every particle value is 0.
auto programSource(bool lodFade, bool values) -> godot::String;
// The shader of a CPU or Direct ribbon (RibbonRenderer's mesh: colour in CUSTOM0, row and place in UV2). normals: the
// material reads the normal of the surface (procedural_adapter::readsNormal), and the mesh has it in CUSTOM1 (#501).
auto cpuShader(surface::Blend blend, bool doubleSided, bool lodFade, bool values, bool normals) -> godot::Ref<godot::Shader>;
// The format flags of that mesh's CUSTOM arrays.
auto customFormat(bool normals) -> std::int64_t;
// Tile and Tile (World): the material sees U from 0 to 1 in every repeat.
void bindRepeat(godot::ShaderMaterial& material, std::uint32_t uvMode);
// Where the rows are: texel first + row * stride of a texture `width` texels wide; the standard values are a row's first
// texel, its `customs` Custom texels start at `custom`.
void bindValues(godot::ShaderMaterial& material, const godot::Ref<godot::Texture2D>& texture, std::uint32_t width,
    std::uint32_t first, std::uint32_t stride, std::uint32_t custom, std::uint32_t customs);
void releaseShaders(); // extension unload

// The rows of a CPU ribbon: those of every view's strip, one after the other, in one texture.
class ValueTable final {
public:
    void begin() { rows_ = 0; }
    // Adds a strip's rows; the row its vertices' rows count from.
    auto add(const ribbon_adapter::MaterialRows& rows) -> std::uint32_t;
    auto upload(godot::ShaderMaterial& material) -> bool;

private:
    godot::PackedByteArray texels_; // RGBA32F, whole lines of the texture
    godot::Ref<godot::ImageTexture> texture_;
    std::uint32_t rows_ = 0, stride_ = 6, lines_ = 0;
};
} // namespace liberafx::godot_adapter::ribbon_material
