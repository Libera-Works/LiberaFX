// Sprite materials and the channel data texture (docs/design/sprite-materials.md).
#include "LiberaFxGodotLodFadeMaterial.h"
#include "../LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotSprites.h"
#include "LiberaFxGodotSurface.h"
#include "LiberaProceduralMaterialShader.h"
#include "LiberaParameterInclude.h"
#include "LiberaSpriteInclude.h"
#include "../../Gpu/Shaders/LiberaVertexAnimation.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::sprites {
namespace {
auto isDefault(const godot::String& path, bool& additive) -> bool
{
    additive = path == "builtin:default-sprite-additive";
    return additive || path == "builtin:default-sprite-alpha";
}

auto mode(surface::Blend blend) -> godot::String
{
    return godot::String("shader_type spatial;\nrender_mode unshaded, cull_disabled, shadows_disabled") + surface::renderModes(blend) + ";\n" +
        surface::defines(blend);
}

auto make(const godot::String& code) -> godot::Ref<godot::Shader>
{
    auto shader = godot::Ref<godot::Shader>{};
    shader.instantiate();
    shader->set_code(code);
    return shader;
}
} // namespace

auto includeText() -> godot::String
{
    return godot::String::utf8(sprite_shader::include);
}

auto idText(const draw::Id& id) -> std::string
{
    static constexpr char digits[] = "0123456789abcdef";
    auto out = std::string{};
    for (auto index = 0u; index < id.size(); ++index)
    {
        if (index == 4 || index == 6 || index == 8 || index == 10) out += '-';
        out += digits[id[index] >> 4];
        out += digits[id[index] & 0x0f];
    }
    return out;
}

auto parameterFor(const godot::Ref<godot::Material>& material, const std::string& name, std::size_t width) -> bool
{
    using godot::Variant;
    const auto wanted = godot::String::utf8(name.c_str());
    auto names = godot::PackedStringArray{};
    const auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(material.ptr());
    if (const auto shader = shaderMaterial ? shaderMaterial->get_shader() : godot::Ref<godot::Shader>{}; shader.is_valid())
    {
        const auto uniforms = shader->get_shader_uniform_list();
        for (auto index = 0; index < uniforms.size(); ++index)
        {
            const auto uniform = godot::Dictionary(uniforms[index]);
            const auto type = static_cast<Variant::Type>(static_cast<std::int64_t>(uniform.get("type", 0)));
            const auto found = godot::String(uniform.get("name", ""));
            const auto fits = width == 0 ? type == Variant::OBJECT : width == 1 ? type == Variant::FLOAT : width == 2 ? type == Variant::VECTOR2
                : width == 3 ? type == Variant::VECTOR3 || type == Variant::COLOR : type == Variant::VECTOR4 || type == Variant::COLOR;
            if (fits && found == wanted) return true;
            if (fits) names.append(found);
        }
    }
    const auto what = godot::String(width == 0 ? "texture" : width == 1 ? "float" : width == 4 ? "vec4" : width == 3 ? "vec3" : "vec2");
    godot::UtilityFunctions::push_error("LIBERA FX: the material ", material.is_valid() ? material->get_path() : godot::String(), " has no ", what,
        " shader parameter '", wanted, "' that the effect sets. It has: ", names.is_empty() ? godot::String("none") : godot::String(", ").join(names), ".");
    return false;
}

auto readMaterial(const MaterialSource& item, const TextureLookup& textures, const MaterialLookup& materials,
    MaterialChoice& out) -> Result
{
    out = MaterialChoice{};
    const auto material = godot::String::utf8(item.material.c_str());
    if (isDefault(material, out.additive))
    {
        out.kind = MaterialKind::Default;
        out.soft = item.soft;
        return Result::Ok;
    }
    if (material == "builtin:procedural-material")
    {
        if (item.procedural.empty()) return Result::InvalidBinary;
        out.kind = MaterialKind::Procedural;
        out.procedural = item.procedural;
        return Result::Ok;
    }
    if (material != "builtin:engine-material") return Result::UnsupportedBinary;
    out.kind = MaterialKind::Engine;
    // Slot 0 only: a quad has one surface.
    if (item.materials.size() != 1 || item.materials[0].slot != 0 || item.materials[0].path.empty())
        return Result::InvalidBinary;
    const auto path = godot::String::utf8(item.materials[0].path.c_str());
    if (!isDefault(path, out.additive))
    {
        out.engine = materials ? materials(path) : godot::Ref<godot::Material>{};
        if (out.engine.is_null()) return Result::InvalidArgument;
    }
    // Textures and parameters are shader parameters: a non-shader Godot material cannot take them.
    const auto shaded = godot::Object::cast_to<godot::ShaderMaterial>(out.engine.ptr()) != nullptr;
    for (const auto& texture : item.textures)
    {
        if (texture.name.size() > 256 || texture.slot != 0) return Result::InvalidBinary;
        if (texture.path.empty()) continue;
        auto bound = textures ? textures(godot::String::utf8(texture.path.c_str())) : godot::Ref<godot::Texture2D>{};
        if (bound.is_null()) return Result::InvalidArgument;
        if (shaded && !parameterFor(out.engine, texture.name, 0)) return Result::InvalidArgument;
        out.parameters.emplace_back(godot::StringName(godot::String::utf8(texture.name.c_str())), bound);
    }
    for (const auto& input : item.inputs)
    {
        if (!input.parameter || input.parameter->name.size() > 256 || input.parameter->slot != 0)
            return Result::InvalidBinary;
        if (shaded && !parameterFor(out.engine, input.parameter->name, input.width)) return Result::InvalidArgument;
        const auto& lanes = input.defaults;
        const auto value = input.width == 1 ? godot::Variant(lanes[0])
            : input.width == 2 ? godot::Variant(godot::Vector2(lanes[0], lanes[1]))
            : input.width == 3 ? godot::Variant(godot::Vector3(lanes[0], lanes[1], lanes[2]))
            : render_detail::uniformValue(lanes, 4);
        out.parameters.emplace_back(godot::StringName(godot::String::utf8(input.parameter->name.c_str())), value);
    }
    if (out.engine.is_valid() && !out.parameters.empty() && !shaded)
        return Result::UnsupportedBinary;
    return Result::Ok;
}

auto makeMaterial(const MaterialChoice& choice, std::uint32_t viewLayer, double metresPerUnit) -> godot::Ref<godot::Material>
{
    if (choice.kind == MaterialKind::Procedural) return {};
    auto material = godot::Ref<godot::Material>{};
    if (choice.engine.is_valid())
    {
        // #300: nothing sets a value on a material that is not a ShaderMaterial, so the draws use it as it is.
        if (!godot::Object::cast_to<godot::ShaderMaterial>(choice.engine.ptr())) return choice.engine;
        material = godot::Ref<godot::Material>(choice.engine->duplicate());
    }
    else
    {
        auto shaderMaterial = godot::Ref<godot::ShaderMaterial>{};
        shaderMaterial.instantiate();
        shaderMaterial->set_shader(defaultShader(choice.additive ? surface::inView(surface::Blend::Additive, viewLayer, false) : surface::Blend::Alpha));
        material = shaderMaterial;
    }
    if (auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(material.ptr()))
    {
        for (const auto& [name, value] : choice.parameters) shaderMaterial->set_shader_parameter(name, value);
        if (choice.kind == MaterialKind::Default && choice.soft.enabled())
        {
            // #219 (soft-particles.md): metres; zero distance or length leaves that fade off.
            shaderMaterial->set_shader_parameter("libera_soft_distance", choice.soft.distance);
            shaderMaterial->set_shader_parameter("libera_camera_fade", godot::Vector2(choice.soft.fadeStart, choice.soft.fadeLength));
            shaderMaterial->set_shader_parameter("libera_metres_per_unit", metresPerUnit);
        }
    }
    return material;
}

namespace
{
// Built once per process; released when the extension unloads, while the RenderingServer still exists.
std::array<godot::Ref<godot::Shader>, surface::kLbBlends> defaultShaders; // only alpha, additive and light
// The second half: the Procedural Material reads LOD Fade (#285).
std::array<godot::Ref<godot::Shader>, 2 * surface::kLbBlends> proceduralCpuShaders;
std::array<godot::Ref<godot::Shader>, 16 * surface::kLbBlends> proceduralModelShaders;
} // namespace

void releaseShaders()
{
    for (auto& shader : defaultShaders) shader.unref();
    for (auto& shader : proceduralCpuShaders) shader.unref();
    for (auto& shader : proceduralModelShaders) shader.unref();
}

auto defaultShader(surface::Blend blend) -> godot::Ref<godot::Shader>
{
    // The built-in default sprite material: its Texture (white unless the Sprite editor set one) played
    // as the flipbook, times the Render Graph color, as Unreal's M_LiberaSprite_Alpha/Additive.
    auto& shader = defaultShaders[static_cast<std::size_t>(blend)];
    if (shader.is_null())
    {
        shader = make(mode(blend) + includeText() + R"(
uniform sampler2D Texture : source_color, hint_default_white, filter_linear_mipmap, repeat_disable;
// #219 soft particles and camera fade (soft-particles.md), metres; 0 distance / length = off (the default).
uniform float libera_soft_distance = 0.0;
uniform vec2 libera_camera_fade = vec2(0.0); // start, length
uniform float libera_metres_per_unit = 1.0;
uniform sampler2D libera_scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
float LiberaSoftFade(vec2 screen_uv, vec3 view_vertex, mat4 inv_projection) {
    float fade = 1.0;
    if (libera_soft_distance > 0.0) {
        float raw = texture(libera_scene_depth, screen_uv).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
        vec3 ndc = vec3(screen_uv, raw) * 2.0 - 1.0;
#else
        vec3 ndc = vec3(screen_uv * 2.0 - 1.0, raw);
#endif
        vec4 view = inv_projection * vec4(ndc, 1.0);
        float behind = max(-view.z / view.w + view_vertex.z, 0.0) * libera_metres_per_unit;
        fade *= clamp(behind / libera_soft_distance, 0.0, 1.0);
    }
    if (libera_camera_fade.y > 0.0)
        fade *= clamp((length(view_vertex) * libera_metres_per_unit - libera_camera_fade.x) / libera_camera_fade.y, 0.0, 1.0);
    return fade;
}
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    vec4 value = LiberaFlipbookSample(Texture, UV);
    value = vec4(LiberaLinear(value.rgb), value.a) * LiberaColor();
    float opacity = value.a * LiberaSoftFade(SCREEN_UV, VERTEX, INV_PROJECTION_MATRIX) * LIBERA_WATER;
#ifdef LIBERA_LIGHT_SHADER
    LIBERA_LIGHT(value.rgb, opacity)
#else
    ALBEDO = LiberaOutput(value.rgb);
    ALPHA = opacity;
#endif
}
)");
    }
    return shader;
}

auto proceduralCpuShader(surface::Blend blend, bool lodFade) -> godot::Ref<godot::Shader>
{
    auto& shader = proceduralCpuShaders[static_cast<std::size_t>(blend) * 2 + (lodFade ? 1 : 0)];
    if (shader.is_null())
    {
        // #300: a negative pixel_time says that each particle carries its effect's local time (the colour of its values, which
        // the Render Graph's colour replaces), handed to the program in view.z.
        shader = make(mode(blend) + includeText() + lod_fade_material::declaration(lodFade) +
            "\n#define LIBERA_PIXEL_TIME (pixel_time < 0.0 ? particle.view.z : pixel_time)\n" + godot::String(procedural_shader::kLbMaterial) + R"(
uniform sampler2D particle_material_values : filter_nearest, repeat_disable;
uniform int particle_source_count = 1;
// #151 fix 2b, drawn through the GPU sprite chain with a Sort Mode: the particle each instance draws (its slot,
// 1024 instances per row); its values are not permuted then.
uniform bool libera_sorted = false;
uniform sampler2D libera_slots : filter_nearest, repeat_disable;
vec4 particle_value(int index, int block) {
    return texelFetch(particle_material_values, ivec2((index % 256) * 6 + block, index / 256), 0);
}
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    int drawn = LiberaInstance();
    int index = libera_sorted ? int(texelFetch(libera_slots, ivec2(drawn % 1024, drawn / 1024), 0).r + 0.5) : drawn;
    ParticleMaterialValues p = ParticleMaterialValues(particle_value(index, 0), LiberaColor(),
        particle_value(index, 2), particle_value(index, 3), particle_value(index, 4), particle_value(index, 5),
        float(index % max(particle_source_count, 1)), libera_rect_current, libera_rect_next, libera_times,
        LiberaSceneView(SCREEN_UV, VERTEX, INV_PROJECTION_MATRIX), libera_lod_fade, LIBERA_SURFACE_ANGLE);
    if (pixel_time < 0.0) p.view.z = particle_value(index, 1).x;
    vec4 value = EvaluatePixel(UV, p) * LiberaColor();
    LIBERA_SURFACE(value.rgb * pixel_emission, value.a)
}
)");
    }
    return shader;
}

// #351: the vertices of a model that moves from a texture (Core/Shared/Shaders/VertexAnimation).
static auto animationText() -> godot::String
{
    // The shared text reads its texels from animation_texture (VertexAnimation.shader.json), so the uniforms come first.
    return godot::String("\n#define LIBERA_ANIMATED\n#define LIBERA_ANIMATION_CHANNEL ") + godot::String::num_int64(draw::kLbVertexAnimationChannel) + R"(
uniform sampler2D animation_texture : filter_nearest, repeat_disable;
uniform vec3 animation_box_min;
uniform vec3 animation_box_size;
uniform float animation_frames = 1.0;
uniform float animation_rows = 1.0;
uniform bool animation_loops = false;
uniform bool animation_pieces = false;
)" + godot::String::utf8(gpu::shaders::kLbVertexAnimation) + R"(
void AnimateModel(float place, vec2 column, inout vec3 position, inout vec3 normal) {
    vec4 shape = vec4(animation_frames, animation_rows, animation_loops ? 1.0 : 0.0, animation_pieces ? 1.0 : 0.0);
    LiberaVertexAnimationMove(place, column, shape, animation_box_min, animation_box_size, position, normal);
}
)";
}

auto proceduralModelShader(surface::Blend blend, bool doubleSided, bool lodFade, bool values, bool animated) -> godot::Ref<godot::Shader>
{
    auto& shader = proceduralModelShaders[static_cast<std::size_t>(blend) * 16 + (animated ? 8 : 0) + (values ? 4 : 0) + (lodFade ? 2 : 0) + (doubleSided ? 1 : 0)];
    if (shader.is_null())
    {
        const auto header = godot::String("shader_type spatial;\nrender_mode unshaded, shadows_disabled") +
            surface::renderModes(blend) + (doubleSided ? ", cull_disabled;\n" : ", cull_back;\n") + surface::defines(blend);
        shader = make(header + lod_fade_material::declaration(lodFade) + godot::String(procedural_shader::kLbMaterial) +
            (values ? "\n#define LIBERA_MODEL_VALUES\n" + godot::String::utf8(parameter_include::include) : godot::String{}) +
            (values && animated ? animationText() : godot::String{}) + R"(
uniform bool libera_own_model = false; // #647: LIBERA FX's own models are multiplied by the colours of their vertices, a mesh of the engine is not
varying flat vec4 libera_color;
#ifdef LIBERA_MODEL_VALUES
varying flat vec4 libera_time;
varying flat vec4 libera_custom0;
varying flat vec4 libera_custom1;
varying flat vec4 libera_custom2;
#else
const vec4 libera_time = vec4(0.0);
const vec4 libera_custom0 = vec4(0.0);
const vec4 libera_custom1 = vec4(0.0);
const vec4 libera_custom2 = vec4(0.0);
#endif
void vertex() {
    libera_color = INSTANCE_CUSTOM;
#ifdef LIBERA_MODEL_VALUES
    libera_time = LIBERA_PARAMETER(libera_ParticleTime);
    // The custom lanes are in the parameters a model has no other use for; zero where none is passed.
    libera_custom0 = LiberaParameterAt(INSTANCE_ID, INSTANCE_CUSTOM, LIBERA_CHANNEL_libera_FlipbookCurrent, vec4(0.0));
    libera_custom1 = LiberaParameterAt(INSTANCE_ID, INSTANCE_CUSTOM, LIBERA_CHANNEL_libera_FlipbookNext, vec4(0.0));
    libera_custom2 = LiberaParameterAt(INSTANCE_ID, INSTANCE_CUSTOM, LIBERA_CHANNEL_libera_FlipbookTime, vec4(0.0));
#endif
#ifdef LIBERA_ANIMATED
    AnimateModel(LiberaParameterAt(INSTANCE_ID, INSTANCE_CUSTOM, LIBERA_ANIMATION_CHANNEL, vec4(0.0)).z, UV2, VERTEX, NORMAL);
#endif
}
void fragment() {
    ParticleMaterialValues particle = ParticleMaterialValues(libera_time.yxzw, libera_color, libera_custom0, libera_custom1, libera_custom2, vec4(0), 0.0,
        vec4(0), vec4(0), vec4(0), LiberaSceneView(SCREEN_UV, VERTEX, INV_PROJECTION_MATRIX), libera_lod_fade, LIBERA_SURFACE_ANGLE);
    vec4 value = (pixel_count > 0 ? EvaluatePixel(UV, particle) * vec4(vec3(pixel_emission), 1.0) : vec4(1.0)) * libera_color * (libera_own_model ? COLOR : vec4(1.0));
    LIBERA_SURFACE(value.rgb, value.a)
}
)");
    }
    return shader;
}

auto channelRows(std::uint32_t count) -> std::uint32_t
{
    return std::max(1u, (count + kLbInstancesPerRow - 1u) / kLbInstancesPerRow);
}

auto uploadChannels(const float* values, std::uint32_t count, godot::PackedByteArray& scratch,
    godot::Ref<godot::ImageTexture>& texture) -> bool
{
    constexpr auto width = static_cast<std::int32_t>(kLbInstancesPerRow * gpu::kLbSpriteChannelsRowCount);
    const auto height = static_cast<std::int32_t>(channelRows(count));
    if (height > 16384) return false;
    const auto bytes = static_cast<std::int64_t>(width) * height * gpu::kLbDrawnRowBytes;
    if (scratch.size() != bytes && scratch.resize(bytes) != godot::OK) return false;
    const auto used = static_cast<std::size_t>(count) * kLbChannelFloats * sizeof(float);
    if (used) std::memcpy(scratch.ptrw(), values, used);
    std::memset(scratch.ptrw() + used, 0, static_cast<std::size_t>(bytes) - used);
    const auto image = godot::Image::create_from_data(width, height, false, godot::Image::FORMAT_RGBAF, scratch);
    if (image.is_null()) return false;
    if (texture.is_null()) texture = godot::ImageTexture::create_from_image(image);
    else if (texture->get_height() != height) texture->set_image(image);
    else texture->update(image);
    return texture.is_valid();
}
} // namespace liberafx::godot_adapter::sprites
