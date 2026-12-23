#pragma once
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {
// #357 (docs/design/material-export.md, section 9): an asset can show a Procedural Texture of an effect that does not change.
// The texture binding of such an asset is "procedural:<node id>:<content>" when it was made from that content, and
// "procedural:<node id>" when it is the user's own picture, which is used whatever the effect's texture is.
auto textureAssetKey(const std::array<std::uint8_t, 16>& nodeId) -> std::string;
auto textureAssetContent(const std::vector<std::uint8_t>& identity) -> std::string;

// What the editor's import needs of an effect's textures (liberafx_texture_assets.gd).
class LiberaTextureAssets final : public godot::RefCounted {
    GDCLASS(LiberaTextureAssets, godot::RefCounted)

public:
    // The effect's textures that do not change, once each, in the order of the package:
    // {effect, node (32 hex digits each; effect "" when the project was never saved), name, content, size}.
    static godot::Array constant_textures(const godot::PackedByteArray& packageBytes);
    // The picture of one of them as the effect draws it, linear half floats. The GPU draws it; without a RenderingDevice
    // (the Compatibility renderer) the CPU does, with the same shader text (libera_procedural_pixel_draw_lines).
    static godot::Ref<godot::Image> bake(const godot::PackedByteArray& packageBytes, const godot::String& node);
    static godot::Ref<godot::Image> bake_on_cpu(const godot::PackedByteArray& packageBytes, const godot::String& node); // tests compare the two

protected:
    static void _bind_methods();
};
void registerTextureAssets();
}
