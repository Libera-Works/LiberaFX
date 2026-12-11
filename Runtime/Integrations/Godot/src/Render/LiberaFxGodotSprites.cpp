// Sprite materials and the channel data texture (docs/design/sprite-materials.md).
#include "LiberaFxGodotSprites.h"
#include "LiberaProceduralMaterialShader.h"
#include "LiberaSpriteInclude.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::sprites {
namespace {
auto text(const godot::Dictionary& object, const char* key, godot::String& out) -> bool
{
    const auto value = object.get(key, godot::Variant{});
    if (value.get_type() != godot::Variant::STRING) return false;
    out = value;
    return true;
}

auto number(const godot::Variant& value, double& out) -> bool
{
    if (value.get_type() != godot::Variant::INT && value.get_type() != godot::Variant::FLOAT) return false;
    out = value;
    return std::isfinite(out);
}

auto isDefault(const godot::String& path, bool& additive) -> bool
{
    additive = path == "builtin:default-sprite-additive";
    return additive || path == "builtin:default-sprite-alpha";
}

auto mode(bool additive) -> godot::String
{
    return godot::String("shader_type spatial;\nrender_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, ") +
        (additive ? "blend_add;\n" : "blend_mix;\n");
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

auto readMaterial(const godot::Dictionary& item, const TextureLookup& textures, const MaterialLookup& materials,
    MaterialChoice& out) -> Result
{
    out = MaterialChoice{};
    auto material = godot::String{};
    if (!text(item, "material", material)) return Result::InvalidBinary;
    if (isDefault(material, out.additive))
    {
        out.kind = MaterialKind::Default;
        return Result::Ok;
    }
    if (material == "builtin:procedural-material")
    {
        auto id = godot::String{};
        if (!text(item, "proceduralMaterial", id) || id.is_empty()) return Result::InvalidBinary;
        out.kind = MaterialKind::Procedural;
        out.procedural = id.utf8().get_data();
        return Result::Ok;
    }
    if (material != "builtin:engine-material") return Result::UnsupportedBinary;
    out.kind = MaterialKind::Engine;
    // Slot 0 only: a quad has one surface.
    const auto slots = item.get("materials", godot::Variant{});
    if (slots.get_type() != godot::Variant::ARRAY || godot::Array(slots).size() != 1 ||
        godot::Array(slots)[0].get_type() != godot::Variant::DICTIONARY)
        return Result::InvalidBinary;
    const auto entry = godot::Dictionary(godot::Array(slots)[0]);
    auto slot = 0.0;
    auto path = godot::String{};
    if (!number(entry.get("slot", godot::Variant{}), slot) || slot != 0 || !text(entry, "path", path) || path.is_empty())
        return Result::InvalidBinary;
    if (!isDefault(path, out.additive))
    {
        out.engine = materials ? materials(path) : godot::Ref<godot::Material>{};
        if (out.engine.is_null()) return Result::InvalidArgument;
    }
    const auto textureValues = item.get("textures", godot::Variant{});
    if (textureValues.get_type() != godot::Variant::NIL)
    {
        if (textureValues.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
        const auto entries = godot::Array(textureValues);
        for (auto index = 0; index < entries.size(); ++index)
        {
            if (entries[index].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
            const auto texture = godot::Dictionary(entries[index]);
            auto name = godot::String{};
            auto texturePath = godot::String{};
            auto textureSlot = 0.0;
            if (!text(texture, "name", name) || name.is_empty() || name.length() > 256 ||
                !number(texture.get("slot", godot::Variant{}), textureSlot) || textureSlot != 0 ||
                !text(texture, "path", texturePath))
                return Result::InvalidBinary;
            if (texturePath.is_empty()) continue;
            auto bound = textures ? textures(texturePath) : godot::Ref<godot::Texture2D>{};
            if (bound.is_null()) return Result::InvalidArgument;
            out.parameters.emplace_back(godot::StringName(name), bound);
        }
    }
    const auto inputValues = item.get("inputs", godot::Variant{});
    if (inputValues.get_type() != godot::Variant::NIL)
    {
        if (inputValues.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
        const auto entries = godot::Array(inputValues);
        for (auto index = 0; index < entries.size(); ++index)
        {
            if (entries[index].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
            const auto input = godot::Dictionary(entries[index]);
            const auto parameterValue = input.get("materialParameter", godot::Variant{});
            const auto defaultsValue = input.get("defaults", godot::Variant{});
            if (parameterValue.get_type() != godot::Variant::DICTIONARY || defaultsValue.get_type() != godot::Variant::ARRAY)
                return Result::InvalidBinary;
            auto name = godot::String{};
            auto parameterSlot = 0.0;
            const auto parameter = godot::Dictionary(parameterValue);
            const auto defaults = godot::Array(defaultsValue);
            if (!text(parameter, "name", name) || name.is_empty() || name.length() > 256 ||
                !number(parameter.get("slot", godot::Variant{}), parameterSlot) || parameterSlot != 0 ||
                defaults.size() < 1 || defaults.size() > 4)
                return Result::InvalidBinary;
            auto lanes = std::array<double, 4>{};
            for (auto lane = 0; lane < defaults.size(); ++lane)
                if (!number(defaults[lane], lanes[static_cast<std::size_t>(lane)])) return Result::InvalidBinary;
            const auto value = defaults.size() == 1 ? godot::Variant(lanes[0])
                : defaults.size() == 2 ? godot::Variant(godot::Vector2(lanes[0], lanes[1]))
                : defaults.size() == 3 ? godot::Variant(godot::Vector3(lanes[0], lanes[1], lanes[2]))
                : godot::Variant(godot::Color(lanes[0], lanes[1], lanes[2], lanes[3]));
            out.parameters.emplace_back(godot::StringName(name), value);
        }
    }
    // Textures and parameters are shader parameters: a non-shader Godot material cannot take them.
    if (out.engine.is_valid() && !out.parameters.empty() && !godot::Object::cast_to<godot::ShaderMaterial>(out.engine.ptr()))
        return Result::UnsupportedBinary;
    return Result::Ok;
}

auto makeMaterial(const MaterialChoice& choice) -> godot::Ref<godot::Material>
{
    if (choice.kind == MaterialKind::Procedural) return {};
    auto material = godot::Ref<godot::Material>{};
    if (choice.engine.is_valid())
    {
        material = godot::Ref<godot::Material>(choice.engine->duplicate());
    }
    else
    {
        auto shaderMaterial = godot::Ref<godot::ShaderMaterial>{};
        shaderMaterial.instantiate();
        shaderMaterial->set_shader(defaultShader(choice.additive));
        material = shaderMaterial;
    }
    if (auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(material.ptr()))
        for (const auto& [name, value] : choice.parameters) shaderMaterial->set_shader_parameter(name, value);
    return material;
}

namespace
{
// Built once per process; released when the extension unloads, while the RenderingServer still exists.
std::array<godot::Ref<godot::Shader>, 2> defaultShaders;
std::array<godot::Ref<godot::Shader>, 2> proceduralCpuShaders;
std::array<godot::Ref<godot::Shader>, 4> proceduralModelShaders;
} // namespace

void releaseShaders()
{
    for (auto& shader : defaultShaders) shader.unref();
    for (auto& shader : proceduralCpuShaders) shader.unref();
    for (auto& shader : proceduralModelShaders) shader.unref();
}

auto defaultShader(bool additive) -> godot::Ref<godot::Shader>
{
    // The built-in default sprite material: its Texture (white unless the Sprite editor set one) played
    // as the flipbook, times the Render Graph color, as Unreal's M_LiberaSprite_Alpha/Additive.
    auto& shader = defaultShaders[additive ? 1 : 0];
    if (shader.is_null())
    {
        shader = make(mode(additive) + includeText() + R"(
uniform sampler2D Texture : source_color, hint_default_white, filter_linear, repeat_disable;
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    vec4 value = LiberaFlipbookSample(Texture, UV) * LiberaColor();
    ALBEDO = value.rgb;
    ALPHA = clamp(value.a, 0.0, 1.0);
}
)");
    }
    return shader;
}

auto proceduralCpuShader(bool additive) -> godot::Ref<godot::Shader>
{
    auto& shader = proceduralCpuShaders[additive ? 1 : 0];
    if (shader.is_null())
    {
        shader = make(mode(additive) + includeText() + godot::String(procedural_shader::kLbMaterial) + R"(
uniform sampler2D particle_material_values : filter_nearest, repeat_disable;
uniform int particle_source_count = 1;
vec4 particle_value(int index, int block) {
    return texelFetch(particle_material_values, ivec2((index % 256) * 6 + block, index / 256), 0);
}
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    int index = LiberaInstance();
    ParticleMaterialValues p = ParticleMaterialValues(particle_value(index, 0), particle_value(index, 1),
        particle_value(index, 2), particle_value(index, 3), particle_value(index, 4), particle_value(index, 5),
        float(index % max(particle_source_count, 1)), libera_rect_current, libera_rect_next, libera_times);
    vec4 value = EvaluatePixel(UV, p) * LiberaColor();
    ALBEDO = value.rgb * pixel_emission;
    ALPHA = clamp(value.a, 0.0, 1.0);
}
)");
    }
    return shader;
}

auto proceduralModelShader(bool additive, bool doubleSided) -> godot::Ref<godot::Shader>
{
    auto& shader = proceduralModelShaders[(additive ? 2 : 0) + (doubleSided ? 1 : 0)];
    if (shader.is_null())
    {
        const auto header = godot::String("shader_type spatial;\nrender_mode unshaded, shadows_disabled, depth_draw_never, ") +
            (additive ? "blend_add, " : "blend_mix, ") + (doubleSided ? "cull_disabled;\n" : "cull_back;\n");
        shader = make(header + godot::String(procedural_shader::kLbMaterial) + R"(
varying flat vec4 libera_color;
void vertex() { libera_color = INSTANCE_CUSTOM; }
void fragment() {
    ParticleMaterialValues particle = ParticleMaterialValues(vec4(0), libera_color, vec4(0), vec4(0), vec4(0), vec4(0), 0.0,
        vec4(0), vec4(0), vec4(0));
    vec4 value = (pixel_count > 0 ? EvaluatePixel(UV, particle) * vec4(vec3(pixel_emission), 1.0) : vec4(1.0)) * libera_color;
    ALBEDO = value.rgb;
    ALPHA = clamp(value.a, 0.0, 1.0);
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
    constexpr auto width = static_cast<std::int32_t>(kLbInstancesPerRow * 4u);
    const auto height = static_cast<std::int32_t>(channelRows(count));
    if (height > 16384) return false;
    const auto bytes = static_cast<std::int64_t>(width) * height * 16;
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

auto random01(std::uint64_t id) -> float
{
    auto x = id * 0x9E3779B97F4A7C15ull;
    x ^= x >> 31;
    return static_cast<float>((x >> 40) & 0xFFFFFFu) / 16777215.0f;
}
} // namespace liberafx::godot_adapter::sprites
