// #203 stage C / #217 (docs/design/dependency-graph.md §7): a package's dependency table, logged the first time this
// process plays it, and its hard dependencies. A Godot export names each engine resource by its res:// (or uid://)
// path; a resource named only by its display name has no Godot asset in the package. Embedded effects are inside the
// package. Nothing is loaded here: ResourceLoader.exists only looks the path up.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotTextureAssets.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <godot_cpp/classes/project_settings.hpp>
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
    constexpr auto kLbRenderer = "compatibility"; // the renderer without a RenderingDevice
    auto needs = std::uint32_t{}, level = std::uint32_t{};
    auto drawn = PackedStringArray{};
    const auto read = [&](const std::vector<std::uint8_t>& render)
    {
        auto description = draw::RenderDescription{};
        if (render.empty() || draw::describeRender(render.data(), render.size(), description, false, nullptr, level) != Result::Ok) return;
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
    const auto size = static_cast<std::size_t>(bytes.size());
    if (size != 0 && liberafx::readPackageNeeds(bytes.ptr(), size, kLbRenderer, needs) == Result::Ok &&
        liberafx::loadSpawnablePackage(bytes.ptr(), size, package) == Result::Ok)
    {
        level = liberafx::featureLevelOf(package, kLbRenderer);
        read(package.rootRenderConfiguration);
        for (const auto& entry : package.templates) read(entry.renderConfiguration);
    }
    auto parts = godot::Dictionary{};
    parts["particles"] = (needs & kLbNeedsGpuParticles) != 0;
    parts["fluids"] = (needs & kLbNeedsFluids) != 0;
    parts["post_process"] = (needs & kLbNeedsPostProcess) != 0;
    // Without particles that this renderer leaves out as a whole: CPU particles play and collide with nothing.
    parts["scene_depth"] = (needs & (kLbNeedsSceneDepth | kLbNeedsGpuParticles)) == kLbNeedsSceneDepth;
    parts["textures"] = drawn;
    return parts;
}

void LiberaFxEffect::warnLeftOut(const godot::PackedByteArray& bytes) const
{
    static auto seen = Seen{};
    if (!seen.first(bytes.ptr(), static_cast<std::size_t>(bytes.size()))) return;
    const auto parts = parts_for_rendering_device(bytes, {});
    const auto particles = static_cast<bool>(parts["particles"]), fluids = static_cast<bool>(parts["fluids"]);
    if (!particles && !fluids) return; // switched off for this renderer by the author
    const auto* settings = godot::ProjectSettings::get_singleton();
    const auto fell = settings && settings->get_setting_with_override("rendering/renderer/rendering_method") != godot::Variant(String("gl_compatibility"));
    godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": its ",
        particles && fluids ? "GPU particles and fluids" : particles ? "GPU particles" : "fluids", " do not play. They need the Forward+ or "
        "Mobile renderer, and this game runs with Compatibility",
        fell ? ", which is not the project's renderer: this computer cannot run that one, or the command line chose another" : "",
        ". The other parts of the effect play.");
}

String LiberaFxEffect::_package_problem(const PackedByteArray& packageBytes)
{
    auto error = std::string{};
    (void)host::packageMayBeImported(packageBytes.ptr(), static_cast<std::size_t>(packageBytes.size()), "Godot", error);
    return String::utf8(error.c_str());
}

godot::PackedStringArray LiberaFxEffect::_package_resources(const PackedByteArray& packageBytes)
{
    auto paths = godot::PackedStringArray{};
    auto references = std::vector<host::EngineAssetReference>{};
    if (host::packageEngineAssets(packageBytes.ptr(), static_cast<std::size_t>(packageBytes.size()), references) != Result::Ok) return paths;
    for (const auto& reference : references) paths.push_back(godot::String::utf8(reference.path.c_str()));
    return paths;
}

} // namespace liberafx::godot_adapter
