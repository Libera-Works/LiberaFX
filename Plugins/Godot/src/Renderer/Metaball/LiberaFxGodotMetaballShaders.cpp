// Metaball Renderer materials in Godot. See LiberaFxGodotMetaballShaders.h.
#include "LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "LiberaFxGodotSurface.h"
#include "LiberaMetaballInclude.h"
#include "LiberaProceduralMaterialShader.h"
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <array>

namespace liberafx::godot_adapter::metaball_shaders {
namespace {
// Built once per process; released when the extension unloads, while the RenderingServer still exists.
std::array<godot::Ref<godot::Shader>, 4 * surface::kLbBlends> proceduralCpuShaders; // per blend; the second two read LOD Fade (#285)
std::array<godot::Ref<godot::Shader>, 4 * surface::kLbBlends> proceduralGpuShaders;

auto make(const godot::String& code) -> godot::Ref<godot::Shader>
{
    auto shader = godot::Ref<godot::Shader>{};
    shader.instantiate();
    shader->set_code(code);
    return shader;
}

// A Procedural Material's surface: unshaded with its blend and sidedness, as procedural models.
auto proceduralHeader(surface::Blend blend, bool doubleSided) -> godot::String
{
    return godot::String("shader_type spatial;\nrender_mode unshaded, shadows_disabled") + surface::renderModes(blend) +
        (doubleSided ? ", cull_disabled;\n" : ", cull_back;\n") + surface::defines(blend);
}

// The GPU surface's vertex fetch (shaders/libera_metaball.gdshaderinc, which user Engine Materials
// include too): the mesh is a chunk of vertices whose VERTEX.x is the index inside the chunk; the
// MultiMesh instance (identity transform) picks the chunk. Vertices at or past the published count
// collapse to the origin (degenerate triangles draw nothing). Positions and normals are already in
// the host scene (the kernels map effect world through the coordinate basis).
auto gpuVertexSource() -> godot::String
{
    return godot::String::utf8(metaball_include::include) + "\nvoid vertex() { LIBERA_METABALL_VERTEX }\n";
}

// The CPU surface's exact colour: COLOR of a mesh has 8 bits from 0 to 1 (#567).
constexpr auto cpuVertexSource = "\nvoid vertex() { COLOR = CUSTOM0; }\n";

// The Procedural Material's pixel program times the surface colour (the Render Graph's Color blended
// across the fused particles); a metaball has no single particle, so the other values are zero.
constexpr auto proceduralFragmentSource = R"(
void fragment() {
    ParticleMaterialValues particle = ParticleMaterialValues(vec4(0), COLOR, vec4(0), vec4(0), vec4(0), vec4(0), 0.0,
        vec4(0), vec4(0), vec4(0), LiberaSceneView(SCREEN_UV, VERTEX, INV_PROJECTION_MATRIX), libera_lod_fade, LIBERA_SURFACE_ANGLE);
    vec4 value = (pixel_count > 0 ? EvaluatePixel(UV, particle) * vec4(vec3(pixel_emission), 1.0) : vec4(1.0)) * COLOR;
    LIBERA_SURFACE(value.rgb, value.a)
}
)";
} // namespace

void releaseShaders()
{
    for (auto& shader : proceduralCpuShaders) shader.unref();
    for (auto& shader : proceduralGpuShaders) shader.unref();
}

auto proceduralCpuShader(surface::Blend blend, bool doubleSided, bool lodFade) -> godot::Ref<godot::Shader>
{
    auto& shader = proceduralCpuShaders[static_cast<std::size_t>(blend) * 4 + (lodFade ? 2 : 0) + (doubleSided ? 1 : 0)];
    if (shader.is_null())
    {
        shader = make(proceduralHeader(blend, doubleSided) + cpuVertexSource + lod_fade_material::declaration(lodFade) + godot::String(procedural_shader::kLbMaterial) +
            proceduralFragmentSource);
    }
    return shader;
}

auto proceduralGpuShader(surface::Blend blend, bool doubleSided, bool lodFade) -> godot::Ref<godot::Shader>
{
    auto& shader = proceduralGpuShaders[static_cast<std::size_t>(blend) * 4 + (lodFade ? 2 : 0) + (doubleSided ? 1 : 0)];
    if (shader.is_null())
    {
        shader = make(proceduralHeader(blend, doubleSided) + gpuVertexSource() + lod_fade_material::declaration(lodFade) + godot::String(procedural_shader::kLbMaterial) +
            proceduralFragmentSource);
    }
    return shader;
}

auto fetchesGpuSurface(const godot::Ref<godot::Material>& material) -> bool
{
    return declares(material, "libera_metaball_gpu");
}

auto declares(const godot::Ref<godot::Material>& material, const char* name) -> bool
{
    const auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(material.ptr());
    const auto shader = shaderMaterial ? shaderMaterial->get_shader() : godot::Ref<godot::Shader>{};
    if (shader.is_null() || shader->get_mode() != godot::Shader::MODE_SPATIAL) return false;
    const auto uniforms = shader->get_shader_uniform_list(true);
    for (auto index = 0; index < uniforms.size(); ++index)
    {
        const auto uniform = godot::Dictionary(uniforms[index]);
        if (godot::String(uniform.get("name", "")) == name) return true;
    }
    return false;
}
} // namespace liberafx::godot_adapter::metaball_shaders
