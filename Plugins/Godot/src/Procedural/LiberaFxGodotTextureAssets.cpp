#include "LiberaFxGodotTextureAssets.h"
#include "LiberaFxGodotProceduralGpu.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/marshalls.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>

namespace liberafx::godot_adapter {
namespace texture_assets_detail {
static auto hex(const std::array<std::uint8_t, 16>& id) -> std::string
{
    static const char* const digits = "0123456789abcdef";
    auto text = std::string{};
    for (const auto byte : id)
    {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}
// Calls visit(package, resource) for each constant texture until it answers true.
template <typename Visit>
static void eachTexture(const godot::PackedByteArray& bytes, const Visit& visit)
{
    auto package = SpawnablePackage{};
    if (bytes.is_empty() || loadSpawnablePackage(bytes.ptr(), static_cast<std::size_t>(bytes.size()), package) != Result::Ok) return;
    const auto read = [&](const std::vector<std::uint8_t>& render)
    {
        auto description = draw::RenderDescription{};
        if (render.empty() || draw::describeRender(render.data(), render.size(), description, false) != Result::Ok) return false;
        return std::any_of(description.procedural.begin(), description.procedural.end(), [&](const auto& resource)
            { return resource.kind == draw::ProceduralKind::Texture && !resource.identity.empty() && visit(package, resource); });
    };
    if (read(package.rootRenderConfiguration)) return;
    for (const auto& entry : package.templates)
        if (read(entry.renderConfiguration)) return;
}
}

auto textureAssetKey(const std::array<std::uint8_t, 16>& nodeId) -> std::string
{
    return "procedural:" + texture_assets_detail::hex(nodeId);
}
auto textureAssetContent(const std::vector<std::uint8_t>& identity) -> std::string
{
    auto bytes = godot::PackedByteArray{};
    bytes.resize(static_cast<std::int64_t>(identity.size()));
    std::copy(identity.begin(), identity.end(), bytes.ptrw());
    return godot::Marshalls::get_singleton()->raw_to_base64(bytes).sha256_text().utf8().get_data();
}

godot::Array LiberaTextureAssets::constant_textures(const godot::PackedByteArray& packageBytes)
{
    auto textures = godot::Array{};
    auto seen = std::vector<std::string>{};
    texture_assets_detail::eachTexture(packageBytes, [&](const SpawnablePackage& package, const draw::ProceduralResource& resource)
    {
        const auto node = texture_assets_detail::hex(resource.nodeId);
        if (std::find(seen.begin(), seen.end(), node) != seen.end()) return false;
        seen.push_back(node);
        auto entry = godot::Dictionary{};
        const auto saved = std::any_of(package.assetId.begin(), package.assetId.end(), [](const auto byte) { return byte != 0; });
        entry["effect"] = saved ? godot::String(texture_assets_detail::hex(package.assetId).c_str()) : godot::String();
        entry["node"] = godot::String(node.c_str());
        entry["name"] = godot::String::utf8(draw::assetName(resource).c_str());
        entry["content"] = godot::String(textureAssetContent(resource.identity).c_str());
        entry["size"] = static_cast<std::int64_t>(resource.definition.resolution);
        textures.push_back(entry);
        return false;
    });
    return textures;
}

godot::Ref<godot::Image> LiberaTextureAssets::bake(const godot::PackedByteArray& packageBytes, const godot::String& node)
{
    auto image = godot::Ref<godot::Image>{};
    const auto wanted = std::string(node.utf8().get_data());
    texture_assets_detail::eachTexture(packageBytes, [&](const SpawnablePackage&, const draw::ProceduralResource& texture)
    {
        if (texture_assets_detail::hex(texture.nodeId) != wanted) return false;
        auto resource = procedural_adapter::Resource(texture.definition);
        auto dirty = false;
        auto gpu = ProceduralGpu{};
        auto error = godot::String{};
        if (resource.initialize() != LIBERA_OK || resource.update({}, 0, dirty, {}) != LIBERA_OK) return true;
        if (!gpu.initialize(resource.definition(), {}, error) || !gpu.update(resource.rows(), 0))
        {
            if (!error.is_empty()) godot::UtilityFunctions::push_warning(error);
            return true;
        }
        image = gpu.texture()->get_image(); // waits for the render thread
        return true;
    });
    return image;
}

void LiberaTextureAssets::_bind_methods()
{
    godot::ClassDB::bind_static_method("LiberaTextureAssets", godot::D_METHOD("constant_textures", "package_bytes"),
        &LiberaTextureAssets::constant_textures);
    godot::ClassDB::bind_static_method("LiberaTextureAssets", godot::D_METHOD("bake", "package_bytes", "node"),
        &LiberaTextureAssets::bake);
}
void registerTextureAssets() { godot::ClassDB::register_class<LiberaTextureAssets>(); }
}
