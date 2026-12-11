// Sprites through materials (docs/design/sprite-materials.md): a sprite is a unit quad instance
// drawn with its material: the built-in default sprite material, an Engine Material (a Godot
// ShaderMaterial using shaders/libera_sprite.gdshaderinc) or a Procedural Material. Channels 0-3
// (color) are INSTANCE_CUSTOM; channels 4-19 go to a per-instance RGBA32F data texture.
#pragma once
#include "liberafx/LbSpawnableHost.h"
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace liberafx::godot_adapter::sprites {
// The data texture: four RGBA32F texels (channels 4-19) per instance, this many instances per row.
constexpr std::uint32_t kLbInstancesPerRow = 1024;
constexpr std::uint32_t kLbChannelFloats = 16;

enum class MaterialKind { Default, Procedural, Engine };

struct MaterialChoice final {
    MaterialKind kind = MaterialKind::Default;
    // The built-in default sprite material's blend (also an Engine Material slot naming it).
    bool additive = false;
    std::string procedural;
    // An Engine Material slot bound to a Godot material; null when the slot names a built-in default.
    godot::Ref<godot::Material> engine;
    // The Engine Material's textures and parameter defaults, by shader parameter name.
    std::vector<std::pair<godot::StringName, godot::Variant>> parameters;
};

using TextureLookup = std::function<godot::Ref<godot::Texture2D>(const godot::String&)>;
using MaterialLookup = std::function<godot::Ref<godot::Material>(const godot::String&)>;

// Reads a sprite's "material" (builtin:default-sprite-alpha/additive, builtin:procedural-material with
// "proceduralMaterial", or builtin:engine-material with "materials", "textures" and "inputs").
auto readMaterial(const godot::Dictionary& item, const TextureLookup& textures, const MaterialLookup& materials,
    MaterialChoice& out) -> Result;
// The material a Default or Engine choice draws with: a fresh instance, so each renderer binds its own data.
auto makeMaterial(const MaterialChoice& choice) -> godot::Ref<godot::Material>;
// Built-in shaders. Each starts with the include text, so its helpers are the ones user materials use.
auto defaultShader(bool additive) -> godot::Ref<godot::Shader>;
// A CPU Procedural Material sprite: particle values from particle_material_values (6 texels per instance).
auto proceduralCpuShader(bool additive) -> godot::Ref<godot::Shader>;
// A procedural model drawn by a CPU model renderer: the Procedural Material (or white) times the instance color.
auto proceduralModelShader(bool additive, bool doubleSided) -> godot::Ref<godot::Shader>;
auto includeText() -> godot::String;
// Drops the cached built-in shaders (extension unload, before the RenderingServer goes away).
void releaseShaders();

auto channelRows(std::uint32_t count) -> std::uint32_t;
// Uploads count instances of channels 4-19 into texture (created or resized as needed).
auto uploadChannels(const float* values, std::uint32_t count, godot::PackedByteArray& scratch,
    godot::Ref<godot::ImageTexture>& texture) -> bool;
// Channel 19 for particles whose material values do not carry the seed: stable per particle id.
auto random01(std::uint64_t id) -> float;
} // namespace liberafx::godot_adapter::sprites
