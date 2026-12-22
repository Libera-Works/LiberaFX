// #300 material parameters (docs/design/shared-materials.md, sections 3.4 and 4): the values a Sprite or Model Renderer
// gives every instance, read by engine materials that include shaders/params/parameters.gdshaderinc. One RGBA32F texture,
// the global shader uniform libera_parameter_values, holds them for every effect; each draw owns a range of its texels and
// its place is an instance uniform of the draw (libera_parameter_place). So no material is set per draw, effects share
// one material, and a texture that grows reaches every material at once. A draw whose material does not include the file has
// no Values: no range, no dispatch and no instance uniform.
#pragma once

#include "LiberaFxGodotSprites.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector4i.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace liberafx::godot_adapter::material_parameters {

inline constexpr std::uint32_t kLbTextureWidth = 4096;
// A sprite's channels 4-19 come first: the shared material has no channel texture of its own (libera_sprite_data).
inline constexpr std::uint32_t kLbSpriteBlocks = 4;

// What one draw gives each instance, texel by texel (a block of four channels is a texel).
struct Layout final {
    draw::MaterialParameters parameters;
    bool sprite = false;
    auto ownBlocks() const -> std::uint32_t { return sprite ? kLbSpriteBlocks : 0u; }
    auto texels() const -> std::uint32_t { return ownBlocks() + static_cast<std::uint32_t>(parameters.blocks.size()); }
};

// A draw's texels. Given back a few frames after the last owner lets go, so nothing drawn in the meantime reads another
// draw's values.
class Range final {
public:
    Range(std::uint32_t first, std::uint32_t count) : first_(first), count_(count) {}
    ~Range();
    Range(const Range&) = delete;
    auto operator=(const Range&) -> Range& = delete;
    auto first() const -> std::uint32_t { return first_; }
    auto count() const -> std::uint32_t { return count_; }

private:
    std::uint32_t first_, count_;
};

// One draw's values. Main thread, but for the layout and range the render thread reads.
class Values final {
public:
    explicit Values(Layout layout) : layout_(std::make_shared<const Layout>(std::move(layout))) {}
    auto layout() const -> const std::shared_ptr<const Layout>& { return layout_; }
    auto range() const -> const std::shared_ptr<const Range>& { return range_; }
    // Room for instances (grown by powers of two). False when the texture is full: the draw then shows the defaults.
    auto reserve(std::uint32_t instances) -> bool;
    // Tells an instance where its values are; firstMember: the first of its MultiMesh's members in the range.
    void place(const godot::RID& instance, std::uint32_t firstMember = 0);
    // The CPU path: memory for instances rows of layout()->texels() * 4 floats, then their way into the texture.
    auto begin(std::uint32_t instances) -> float*;
    void upload();

private:
    std::shared_ptr<const Layout> layout_;
    std::shared_ptr<const Range> range_;
    std::uint32_t capacity_ = 0;
    godot::PackedByteArray bytes_;
    std::vector<std::pair<godot::RID, godot::Vector4i>> placed_;
};

// Whether the material's shader (or a next pass') includes parameters.gdshaderinc, itself or through another file;
// remembered per shader for a while. Main thread.
auto reads(const godot::Ref<godot::Material>& material) -> bool;
auto reads(const godot::Ref<godot::Mesh>& mesh) -> bool; // any surface's material
// Whether its shader reads a texture each draw has of its own (the channels of libera_sprite.gdshaderinc, particle_state).
auto readsDrawTextures(const godot::Ref<godot::ShaderMaterial>& material) -> bool;
// A draw's values, or null when its material reads none.
auto make(bool reads, bool sprite, const draw::MaterialParameters& parameters) -> std::unique_ptr<Values>;
// The material every effect's sprites with this choice draw with, instead of a copy per draw: the bound ShaderMaterial,
// or one shared copy with the renderer's values and priority. Null when its shader reads no parameters, or reads a
// texture that each draw has of its own (libera_sprite.gdshaderinc, particle_state).
auto sharedSpriteMaterial(const sprites::MaterialChoice& choice, int priority) -> godot::Ref<godot::ShaderMaterial>;

// Whether the project's and LIBERA FX's include files have the passed parameters at the package's channels. In a game
// without the files the package's channels are used as they are. error names the parameter. Main thread.
auto check(const draw::MaterialParameters& parameters, godot::String& error) -> Result;
// The statistics' lines of a draw whose material shows none of the parameters it passes, once per material: those bound to
// its slots, or the built-in material or the model itself. Nothing when it passes none, or its material reads them.
void noteUnread(const draw::MaterialParameters& parameters, bool reads, const std::string& material,
    const std::vector<draw::MaterialSlot>& materials, godot::PackedStringArray& notes);

// What a Procedural Model's built-in shader does not read: everything but LIBERA FX's own parameters (#337).
auto withoutOwn(draw::MaterialParameters parameters) -> draw::MaterialParameters;

void initialize(); // extension load: registers the global uniform, so the include compiles before anything plays
void release();    // extension unload
struct Usage final { std::uint32_t ranges = 0, texels = 0, rows = 0; };
auto usage() -> Usage; // tests: live ranges and their texels, and the texture's rows

} // namespace liberafx::godot_adapter::material_parameters
