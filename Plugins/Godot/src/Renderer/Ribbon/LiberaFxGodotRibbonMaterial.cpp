// See LiberaFxGodotRibbonMaterial.h.
#include "LiberaFxGodotRibbonMaterial.h"
#include "LiberaFxGodotLodFadeMaterial.h"
#include "LiberaProceduralMaterialShader.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/variant/vector4i.hpp>
#include <algorithm>
#include <array>
#include <cstring>

namespace liberafx::godot_adapter::ribbon_material {
namespace {
// Built once per process; released when the extension unloads, while the RenderingServer still exists.
std::array<godot::Ref<godot::Shader>, 16 * surface::kLbBlends> cpuShaders;

constexpr auto tableWidth = 1024u;
constexpr auto texelBytes = 16u;
constexpr auto fixedTexels = static_cast<std::uint32_t>(sizeof(LiberaParticleMaterialValues) / texelBytes); // standard, colour, custom0-3

// Before the pixel program: the rows, and the Custom floats past 16 (a CPU ribbon's) it reads through
// LIBERA_PARTICLE_CUSTOM_READ. particle.index is the segment's first row, particle.view.w the place along the segment.
constexpr auto valuesSource = R"(
#define LIBERA_RIBBON_VALUES
uniform sampler2D libera_ribbon_values : filter_nearest, repeat_disable;
uniform int libera_ribbon_width = 1;
// First texel, texels of a row, a row's first Custom texel, its Custom texels.
uniform ivec4 libera_ribbon_layout = ivec4(0, 6, 2, 4);
vec4 LiberaRibbonValue(int row, int value) {
    int texel = libera_ribbon_layout.x + row * libera_ribbon_layout.y + value;
    return texelFetch(libera_ribbon_values, ivec2(texel % libera_ribbon_width, texel / libera_ribbon_width), 0);
}
float LiberaRibbonExtraRaw(int row, uint lane) {
    int value = libera_ribbon_layout.z + 4 + int(lane / 4u);
    return value < libera_ribbon_layout.y ? LiberaRibbonValue(row, value)[lane % 4u] : 0.0;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<16u?ParticleMaterialBuiltinCustom(particle,channel):mix(ParticleCustomDecode(LiberaRibbonExtraRaw(int(particle.index),(channel)-16u),kind),ParticleCustomDecode(LiberaRibbonExtraRaw(int(particle.index)+1,(channel)-16u),kind),particle.view.w))
)";

constexpr auto ribbonSource = R"(
uniform float libera_ribbon_repeat = 0.0;
// Only in fragment(). LIBERA_RIBBON_SURFACE: the last members of ParticleMaterialValues, from the normal on, all in one space.
#define LIBERA_RIBBON_PARTICLE(color, row, place, view_place) ParticleMaterialValues(vec4(0.0), color, vec4(0.0), vec4(0.0), vec4(0.0), vec4(0.0), row, vec4(0.0), vec4(0.0), vec4(0.0), vec4((view_place).xyz, place), libera_lod_fade, LIBERA_RIBBON_SURFACE)
vec4 LiberaRibbonProgram(vec2 uv, ParticleMaterialValues ribbon) {
    ParticleMaterialValues particle = ribbon;
    float place = ribbon.view.w;
#if defined(LIBERA_RIBBON_VALUES)
    int first = int(ribbon.index);
    int custom = libera_ribbon_layout.z;
    int customs = libera_ribbon_layout.w;
    particle.standard = LiberaRibbonStandard(LiberaRibbonValue(first, 0), LiberaRibbonValue(first + 1, 0), place);
    if (customs > 0) particle.custom0 = LiberaRibbonCustom(LiberaRibbonValue(first, custom), LiberaRibbonValue(first + 1, custom), place);
    if (customs > 1) particle.custom1 = LiberaRibbonCustom(LiberaRibbonValue(first, custom + 1), LiberaRibbonValue(first + 1, custom + 1), place);
    if (customs > 2) particle.custom2 = LiberaRibbonCustom(LiberaRibbonValue(first, custom + 2), LiberaRibbonValue(first + 1, custom + 2), place);
    if (customs > 3) particle.custom3 = LiberaRibbonCustom(LiberaRibbonValue(first, custom + 3), LiberaRibbonValue(first + 1, custom + 3), place);
#endif
    vec4 value = vec4(1.0);
    if (pixel_count > 0) value = EvaluatePixel(vec2(LiberaRibbonRepeatU(uv.x, libera_ribbon_repeat), uv.y), particle) * vec4(vec3(pixel_emission), 1.0);
    return value * ribbon.color;
}
)";

constexpr auto cpuSource = R"(
#define LIBERA_RIBBON_SURFACE LIBERA_SURFACE_ANGLE
varying vec4 ribbon_color;
varying flat float ribbon_row;
varying float ribbon_place;
#if defined(LIBERA_RIBBON_NORMALS)
varying vec3 ribbon_normal;
#endif
void vertex() {
    ribbon_color = CUSTOM0;
#if defined(LIBERA_RIBBON_NORMALS)
    ribbon_normal = mat3(VIEW_MATRIX) * (MODEL_NORMAL_MATRIX * CUSTOM1.xyz);
#endif
    ribbon_row = UV2.x;
    ribbon_place = UV2.y;
}
void fragment() {
#if defined(LIBERA_RIBBON_NORMALS)
    NORMAL = ribbon_normal / max(length(ribbon_normal), 1e-20);
#endif
    vec4 value = LiberaRibbonProgram(UV, LIBERA_RIBBON_PARTICLE(ribbon_color, ribbon_row, ribbon_place, LiberaSceneView(SCREEN_UV, VERTEX, INV_PROJECTION_MATRIX)));
    LIBERA_SURFACE(value.rgb, clamp(value.a, 0.0, 1.0))
}
)";
} // namespace

auto programSource(bool lodFade, bool values) -> godot::String
{
    return godot::String("#define LIBERA_RIBBON_PROGRAM\n") + lod_fade_material::declaration(lodFade) + (values ? valuesSource : "") +
        procedural_shader::kLbMaterial + ribbonSource;
}

auto cpuShader(surface::Blend blend, bool doubleSided, bool lodFade, bool values, bool normals) -> godot::Ref<godot::Shader>
{
    auto& shader = cpuShaders[static_cast<std::size_t>(blend) * 16 + (normals ? 8 : 0) + (values ? 4 : 0) + (lodFade ? 2 : 0) + (doubleSided ? 1 : 0)];
    if (shader.is_valid()) return shader;
    shader.instantiate();
    shader->set_code(godot::String("shader_type spatial;\nrender_mode unshaded, shadows_disabled") + surface::renderModes(blend) +
        (doubleSided ? ", cull_disabled;\n" : ", cull_back;\n") + surface::defines(blend) + (normals ? "#define LIBERA_RIBBON_NORMALS\n" : "") +
        programSource(lodFade, values) + cpuSource);
    return shader;
}

auto customFormat(bool normals) -> std::int64_t
{
    return (static_cast<std::int64_t>(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT) << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT) |
        (normals ? static_cast<std::int64_t>(godot::Mesh::ARRAY_CUSTOM_RGB_FLOAT) << godot::Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT : 0);
}

void bindRepeat(godot::ShaderMaterial& material, std::uint32_t uvMode)
{
    material.set_shader_parameter("libera_ribbon_repeat",
        uvMode == LIBERA_RIBBON_UV_TILE || uvMode == LIBERA_RIBBON_UV_TILE_WORLD ? 1.0 : 0.0);
}

void bindValues(godot::ShaderMaterial& material, const godot::Ref<godot::Texture2D>& texture, std::uint32_t width,
    std::uint32_t first, std::uint32_t stride, std::uint32_t custom, std::uint32_t customs)
{
    material.set_shader_parameter("libera_ribbon_values", texture);
    material.set_shader_parameter("libera_ribbon_width", static_cast<int>(width));
    material.set_shader_parameter("libera_ribbon_layout", godot::Vector4i(static_cast<std::int32_t>(first),
        static_cast<std::int32_t>(stride), static_cast<std::int32_t>(custom), static_cast<std::int32_t>(customs)));
}

void releaseShaders()
{
    for (auto& shader : cpuShaders) shader.unref();
}

auto ValueTable::add(const ribbon_adapter::MaterialRows& rows) -> std::uint32_t
{
    stride_ = fixedTexels + (rows.extraCount + 3u) / 4u; // the same for every view
    const auto first = rows_;
    const auto count = static_cast<std::uint32_t>(rows.values.size());
    rows_ += count;
    const auto lines = static_cast<std::int64_t>((std::uint64_t{rows_} * stride_ + tableWidth - 1u) / tableWidth);
    const auto lineBytes = static_cast<std::int64_t>(tableWidth * texelBytes);
    if (texels_.size() < lines * lineBytes) texels_.resize(std::max(lines * lineBytes, texels_.size() * 2));
    auto* out = texels_.ptrw() + static_cast<std::size_t>(first) * stride_ * texelBytes;
    const auto extraBytes = (stride_ - fixedTexels) * texelBytes;
    for (auto row = 0u; row < count; ++row, out += stride_ * texelBytes)
    {
        std::memcpy(out, &rows.values[row], sizeof(LiberaParticleMaterialValues));
        if (extraBytes == 0) continue;
        std::memset(out + sizeof(LiberaParticleMaterialValues), 0, extraBytes);
        std::memcpy(out + sizeof(LiberaParticleMaterialValues), rows.extra.data() + static_cast<std::size_t>(row) * rows.extraCount,
            rows.extraCount * sizeof(float));
    }
    return first;
}

auto ValueTable::upload(godot::ShaderMaterial& material) -> bool
{
    if (rows_ == 0) return true;
    const auto lines = static_cast<std::uint32_t>(texels_.size() / static_cast<std::int64_t>(tableWidth * texelBytes));
    const auto image = godot::Image::create_from_data(static_cast<std::int32_t>(tableWidth), static_cast<std::int32_t>(lines), false,
        godot::Image::FORMAT_RGBAF, texels_);
    if (image.is_null() || image->is_empty()) return false;
    if (texture_.is_null()) texture_.instantiate();
    if (lines_ == lines) texture_->update(image);
    else texture_->set_image(image);
    lines_ = lines;
    bindValues(material, texture_, tableWidth, 0, stride_, 2, 4);
    return true;
}
} // namespace liberafx::godot_adapter::ribbon_material
