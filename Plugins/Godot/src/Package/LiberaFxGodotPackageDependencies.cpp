// #203 stage C / #217 (docs/design/dependency-graph.md §7): a package's dependency table, logged the first time this
// process plays it, and its hard dependencies. A Godot export names each engine resource by its res:// (or uid://)
// path; a resource named only by its display name has no Godot asset in the package. Embedded effects are inside the
// package. Nothing is loaded here: ResourceLoader.exists only looks the path up.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotTextureAssets.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/resource_loader.hpp>
#include <mutex>
#include <unordered_set>

namespace liberafx::godot_adapter {

using godot::PackedStringArray;
using godot::String;

namespace {

auto zeroId(const std::array<std::uint8_t, 16>& id) -> bool
{
    for (const auto byte : id)
        if (byte != 0) return false;
    return true;
}

auto idText(const std::array<std::uint8_t, 16>& id) -> String
{
    static const char* const digits = "0123456789abcdef";
    auto text = std::string{};
    for (auto i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) text += '-';
        text += digits[id[i] >> 4];
        text += digits[id[i] & 15];
    }
    return String(text.c_str());
}

// Once a package content a process (FNV-1a of its bytes): players replay the same package often. Each caller has its own.
struct Seen final
{
    std::mutex mutex;
    std::unordered_set<std::uint64_t> packages;

    auto first(const std::uint8_t* bytes, std::size_t count) -> bool
    {
        auto hash = std::uint64_t{14695981039346656037ull};
        for (auto i = std::size_t{}; i < count; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
        const auto lock = std::lock_guard<std::mutex>(mutex);
        return packages.insert(hash).second;
    }
};

} // namespace

PackedStringArray checkPackageDependencies(const SpawnablePackage& package)
{
    auto problems = PackedStringArray{};
    auto checked = std::unordered_set<std::string>{};
    for (const auto& item : package.dependencies) {
        if (item.kind != 2 || item.strength != 0) continue;
        const auto name = String::utf8(item.name.c_str());
        if (name.begins_with("res://") || name.begins_with("uid://")) {
            if (checked.insert(item.name).second && !godot::ResourceLoader::get_singleton()->exists(name))
                problems.push_back(String("an effect needs ") + name +
                    ", which does not exist. Restore it, export the effect for this project again, or bind a replacement.");
        }
        else if (!zeroId(item.id) && !name.begins_with("builtin:"))
            problems.push_back(String("an effect references the resource '") + name + "' (" + idText(item.id) +
                "), but the package names no Godot resource for it. Bind the resource to a Godot resource in the editor and export the effect for Godot again.");
    }
    return problems;
}

void reportPackageDependencies(const SpawnablePackage& package, const std::uint8_t* bytes, std::size_t count)
{
    if (package.dependencies.empty()) return;
    static auto seen = Seen{};
    if (!seen.first(bytes, count)) return;
    static const char* const channels[] = {"", "particles", "fields", "fluids", "game", "points"};
    auto resources = 0;
    auto embedded = String{}, reads = String{}, publishes = String{}, libraries = String{};
    for (const auto& item : package.dependencies) {
        const auto name = String::utf8(item.name.c_str());
        const auto channel = String(item.category < 6 ? channels[item.category] : "");
        if (item.kind == 1) {
            if (!embedded.is_empty()) embedded += ", ";
            embedded += name;
        }
        else if (item.kind == 2) ++resources;
        else if (item.kind == 5) { // #215/#227: a library asset (a hard one is inside the package)
            if (!libraries.is_empty()) libraries += ", ";
            libraries += name;
        }
        else {
            auto& list = item.kind == 3 ? reads : publishes;
            if (!list.is_empty()) list += ", ";
            list += channel + String(" ") + name;
        }
    }
    godot::UtilityFunctions::print(String("LIBERA FX: package depends on ") + String::num_int64(static_cast<int64_t>(package.dependencies.size())) +
        ": embedded effects [" + embedded + "], " + String::num_int64(resources) + " resource(s), libraries [" + libraries + "]; reads [" + reads +
        "]; publishes [" + publishes + "]");
    for (const auto& problem : checkPackageDependencies(package)) godot::UtilityFunctions::push_warning(String("LIBERA FX: ") + problem);
}

PackedStringArray LiberaFxEffect::check_package_dependencies(const godot::PackedByteArray& bytes)
{
    auto package = SpawnablePackage{};
    if (bytes.is_empty() || liberafx::loadSpawnablePackage(bytes.ptr(), static_cast<std::size_t>(bytes.size()), package) != Result::Ok)
        return PackedStringArray{String("the bytes are not a LIBERA FX package")};
    return checkPackageDependencies(package);
}

godot::Dictionary LiberaFxEffect::parts_for_rendering_device(const godot::PackedByteArray& bytes, const godot::Dictionary& textures)
{
    auto particles = false, fluids = false;
    auto drawn = PackedStringArray{};
    const auto read = [&](const std::vector<std::uint8_t>& containers, const std::vector<std::uint8_t>& programs,
        const std::vector<std::uint8_t>& render)
    {
        auto scope = gpu_payload::ScopePayload{};
        const auto json = gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(), render.data(), render.size()};
        if (gpu_payload::readGpuPayload(json, scope, nullptr) == Result::Ok)
        {
            particles = particles || !scope.programs.empty();
            fluids = fluids || !scope.fluids2D.empty() || !scope.fluids3D.empty();
        }
        auto description = draw::RenderDescription{};
        if (render.empty() || draw::describeRender(render.data(), render.size(), description, false) != Result::Ok) return;
        for (const auto& resource : description.procedural)
        {
            if (resource.kind != draw::ProceduralKind::Texture) continue;
            const auto key = String(textureAssetKey(resource.nodeId).c_str());
            // Shown by a file (#357): nothing is drawn for it.
            if (!resource.identity.empty() && (textures.has(key) || textures.has(key + String(":") + String(textureAssetContent(resource.identity).c_str())))) continue;
            const auto name = String::utf8(draw::assetName(resource).c_str());
            if (!drawn.has(name)) drawn.push_back(name);
        }
    };
    auto package = SpawnablePackage{};
    if (!bytes.is_empty() && liberafx::loadSpawnablePackage(bytes.ptr(), static_cast<std::size_t>(bytes.size()), package) == Result::Ok)
    {
        read(package.rootGpuContainersJson, package.rootGpuProgramsJson, package.rootRenderConfiguration);
        for (const auto& entry : package.templates) read(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration);
    }
    auto parts = godot::Dictionary{};
    parts["particles"] = particles;
    parts["fluids"] = fluids;
    parts["textures"] = drawn;
    return parts;
}

void LiberaFxEffect::warnLeftOut(const godot::PackedByteArray& bytes) const
{
    static auto seen = Seen{};
    if (!seen.first(bytes.ptr(), static_cast<std::size_t>(bytes.size()))) return;
    const auto parts = parts_for_rendering_device(bytes, {});
    const auto particles = static_cast<bool>(parts["particles"]), fluids = static_cast<bool>(parts["fluids"]);
    godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": its ",
        particles && fluids ? "GPU particles and fluids" : particles ? "GPU particles" : "fluids", " do not play. They need the Forward+ or "
        "Mobile renderer, and this game runs with Compatibility. The other parts of the effect play.");
}

} // namespace liberafx::godot_adapter
