#include "LiberaFxGodotTextureAssets.h"
#include "LiberaFxGodotProceduralGpu.h"
#include "../Host/LiberaFxGodotThreads.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/marshalls.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <atomic>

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

namespace texture_assets_detail {
static auto drawOnGpu(const procedural_adapter::Resource& resource) -> godot::Ref<godot::Image>
{
    auto gpu = ProceduralGpu{};
    auto error = godot::String{};
    if (gpu.initialize(resource.definition(), {}, error) && gpu.update(resource.rows(), 0))
        return gpu.texture()->get_image(); // waits for the render thread
    if (!error.is_empty()) godot::UtilityFunctions::push_warning(error);
    return {};
}

// Eight lines a task on Godot's worker threads; the caller waits.
struct CpuPicture final {
    const LiberaProceduralPixelProgram& program;
    const std::vector<float>& rows;
    float* pixels;
    std::atomic<bool> failed{false};
};
constexpr auto kLbCpuPictureLines = 8u;
static void drawLines(void* context, std::uint32_t task) noexcept
{
    auto& picture = *static_cast<CpuPicture*>(context);
    const auto first = task * kLbCpuPictureLines, size = picture.program.resolution;
    if (libera_procedural_pixel_draw_lines(&picture.program, picture.rows.data(), static_cast<std::uint32_t>(picture.rows.size() / 4), 0, first,
            std::min(kLbCpuPictureLines, size - first), nullptr, nullptr, picture.pixels + std::size_t{first} * size * 4) != LIBERA_OK)
        picture.failed = true;
}
static auto drawOnCpu(const procedural_adapter::Resource& resource) -> godot::Ref<godot::Image>
{
    const auto& program = resource.definition().pixel;
    const auto size = static_cast<std::int32_t>(program.resolution);
    auto bytes = godot::PackedByteArray{};
    if (bytes.resize(std::int64_t{size} * size * 4 * static_cast<std::int64_t>(sizeof(float))) != godot::OK) return {};
    auto picture = CpuPicture{program, resource.rows(), reinterpret_cast<float*>(bytes.ptrw())};
    parallelFor(godotThreads(), (program.resolution + kLbCpuPictureLines - 1) / kLbCpuPictureLines, &drawLines, &picture);
    if (picture.failed) return {};
    auto image = godot::Image::create_from_data(size, size, false, godot::Image::FORMAT_RGBAF, bytes);
    if (image.is_valid()) image->convert(godot::Image::FORMAT_RGBAH);
    return image;
}

template <typename Draw>
static auto picture(const godot::PackedByteArray& packageBytes, const godot::String& node, const Draw& draw) -> godot::Ref<godot::Image>
{
    auto image = godot::Ref<godot::Image>{};
    const auto wanted = std::string(node.utf8().get_data());
    eachTexture(packageBytes, [&](const SpawnablePackage&, const draw::ProceduralResource& texture)
    {
        if (hex(texture.nodeId) != wanted) return false;
        auto resource = procedural_adapter::Resource(texture.definition);
        auto dirty = false;
        if (resource.initialize() == LIBERA_OK && resource.update({}, 0, dirty, {}) == LIBERA_OK) image = draw(resource);
        return true;
    });
    return image;
}
} // namespace texture_assets_detail

godot::Ref<godot::Image> LiberaTextureAssets::bake(const godot::PackedByteArray& packageBytes, const godot::String& node)
{
    const auto* server = godot::RenderingServer::get_singleton();
    const auto gpu = server && server->get_rendering_device();
    return texture_assets_detail::picture(packageBytes, node, gpu ? &texture_assets_detail::drawOnGpu : &texture_assets_detail::drawOnCpu);
}
godot::Ref<godot::Image> LiberaTextureAssets::bake_on_cpu(const godot::PackedByteArray& packageBytes, const godot::String& node)
{
    return texture_assets_detail::picture(packageBytes, node, &texture_assets_detail::drawOnCpu);
}

void LiberaTextureAssets::_bind_methods()
{
    godot::ClassDB::bind_static_method("LiberaTextureAssets", godot::D_METHOD("constant_textures", "package_bytes"),
        &LiberaTextureAssets::constant_textures);
    godot::ClassDB::bind_static_method("LiberaTextureAssets", godot::D_METHOD("bake", "package_bytes", "node"),
        &LiberaTextureAssets::bake);
    godot::ClassDB::bind_static_method("LiberaTextureAssets", godot::D_METHOD("_bake_on_cpu", "package_bytes", "node"),
        &LiberaTextureAssets::bake_on_cpu);
}
void registerTextureAssets() { godot::ClassDB::register_class<LiberaTextureAssets>(); }
}
