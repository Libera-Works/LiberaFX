// Sprites through materials (docs/design/sprite-materials.md): a sprite is a unit quad instance
// drawn with its material: the built-in default sprite material, an Engine Material (a Godot
// ShaderMaterial using shaders/libera_sprite.gdshaderinc) or a Procedural Material. Channels 0-3
// (color) are INSTANCE_CUSTOM; channels 4-19 go to a per-instance RGBA32F data texture.
#pragma once
#include "liberafx/engine/Gpu/LbInstanceLayout.generated.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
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
constexpr std::uint32_t kLbChannelFloats = gpu::kLbSpriteChannelsBytes / 4;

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
    // #219 the built-in default material's soft particles and camera fade (Default only).
    draw::SoftParticles soft;
};

using TextureLookup = std::function<godot::Ref<godot::Texture2D>(const godot::String&)>;
using MaterialLookup = std::function<godot::Ref<godot::Material>(const godot::String&)>;

// A sprite's (or metaball surface's) material as Core describes it (draw::Draw, gpu_payload::Renderer): material is
// builtin:default-sprite-alpha/additive, builtin:procedural-material (with procedural) or builtin:engine-material
// (with materials, textures and inputs).
struct MaterialSource final {
    std::string material;
    std::string procedural; // the Procedural Material's id (idText), empty without one
    std::vector<draw::MaterialSlot> materials;
    std::vector<draw::Texture> textures;
    std::vector<draw::Input> inputs;
    draw::SoftParticles soft; // #219 sprites only (set by the caller after materialSource)
};
// A node id as package text (lower-case, hyphenated), the key the procedural modules use.
auto idText(const draw::Id& id) -> std::string;
template <class Described>
auto materialSource(const Described& in) -> MaterialSource
{
    return {in.material, in.proceduralMaterial ? idText(*in.proceduralMaterial) : std::string{}, in.materials, in.textures,
        in.inputs};
}

// The type of the material's shader parameter that takes this value of an effect: a texture (width 0), a number, a vector or a colour. NIL:
// there is none, and the log says so with the ones there are (#647).
auto parameterFor(const godot::Ref<godot::Material>& material, const std::string& name, std::size_t width) -> bool;

// Picks the sprite's material: Engine Material slot 0 only (a quad has one surface), its textures and parameter
// defaults (every input must set a material parameter of slot 0).
auto readMaterial(const MaterialSource& item, const TextureLookup& textures, const MaterialLookup& materials,
    MaterialChoice& out) -> Result;
// The material a Default or Engine choice draws with: a fresh instance, so each renderer binds its own data.
// metresPerUnit (1 / the effect's units per metre, #162) scales the built-in material's soft particles and camera fade.
// viewLayer: of the draw (draw_order::Key), 0 in the view Game.
auto makeMaterial(const MaterialChoice& choice, std::uint32_t viewLayer, double metresPerUnit = 1.0) -> godot::Ref<godot::Material>;
// Built-in shaders. Each starts with the include text, so its helpers are the ones user materials use.
auto defaultShader(procedural_adapter::Blend blend) -> godot::Ref<godot::Shader>;
// A CPU Procedural Material sprite: particle values from particle_material_values (6 texels per instance).
// lodFade (here and below): the program has the LOD Fade operation (resolveMaterialFormat).
auto proceduralCpuShader(procedural_adapter::Blend blend, bool lodFade = false) -> godot::Ref<godot::Shader>;
// A procedural model drawn by a CPU model renderer: the Procedural Material (or white) times the instance color.
// values: the draw passes the particle values the program reads (#337, Editor/Models/Graph/ModelParticleValues.cs); only then the
// shader has the instance uniform that says where they are.
auto proceduralModelShader(procedural_adapter::Blend blend, bool doubleSided, bool lodFade = false, bool values = false,
    bool animated = false) -> godot::Ref<godot::Shader>;
auto includeText() -> godot::String;
// Drops the cached built-in shaders (extension unload, before the RenderingServer goes away).
void releaseShaders();

// #344: the third axis gpu-sprite-instances gives a quad is right x up of the effect's space. A coordinate basis that
// mirrors (left-handed effect to right-handed Godot) turns it away from the viewer, and QuadMesh's normal is +Z: the
// host mesh's Z is taken backwards then. rows: the kernel's Rows 0-2 (effect world to the instance's space).
inline auto quadNormalSign(const float* rows) -> float
{
    const auto determinant = rows[0] * (rows[5] * rows[10] - rows[6] * rows[9]) - rows[1] * (rows[4] * rows[10] - rows[6] * rows[8]) +
        rows[2] * (rows[4] * rows[9] - rows[5] * rows[8]);
    return determinant < 0 ? -1.0f : 1.0f;
}
auto channelRows(std::uint32_t count) -> std::uint32_t;
// Uploads count instances of channels 4-19 into texture (created or resized as needed).
auto uploadChannels(const float* values, std::uint32_t count, godot::PackedByteArray& scratch,
    godot::Ref<godot::ImageTexture>& texture) -> bool;
} // namespace liberafx::godot_adapter::sprites
