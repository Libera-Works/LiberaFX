// #141 Tune while playing on Godot: the package new hosts play, the missing-asset check and the "override active"
// marker. Debug builds only; see LiberaFxGodotAssetOverride.h.
#include "LiberaFxGodotAssetOverride.h"
#include "LiberaFxGodotPlayer.h"

#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector2.hpp>

#include <string>
#include <vector>

namespace liberafx::godot_adapter {
namespace {

auto developmentBuild() -> bool
{
    static const auto debug = godot::OS::get_singleton() && godot::OS::get_singleton()->is_debug_build();
    return debug;
}

auto isKind(host::EngineAssetKind kind, const godot::Variant& value) -> bool
{
    switch (kind) {
    case host::EngineAssetKind::Model: return godot::Ref<godot::Mesh>(value).is_valid();
    case host::EngineAssetKind::Texture: return godot::Ref<godot::Texture2D>(value).is_valid();
    default: return godot::Ref<godot::Material>(value).is_valid();
    }
}

// A res:// resource of the kind (what the importer's auto-resolution binds), or null.
auto projectResource(host::EngineAssetKind kind, std::string_view identity) -> godot::Ref<godot::Resource>
{
    if (identity.size() <= 6 || identity.substr(0, 6) != "res://") return {};
    const auto path = godot::String::utf8(identity.data(), static_cast<std::int64_t>(identity.size()));
    auto* loader = godot::ResourceLoader::get_singleton();
    if (!loader || !loader->exists(path)) return {};
    auto resource = loader->load(path);
    return resource.is_valid() && isKind(kind, resource) ? resource : godot::Ref<godot::Resource>{};
}

constexpr auto kLbMarkerName = "__LiberaFxAssetOverrideMarker";

} // namespace

auto playedPackage(const godot::PackedByteArray& own) -> PlayedPackage
{
    auto played = PlayedPackage{own.ptr(), static_cast<std::size_t>(own.size()), nullptr};
    if (!developmentBuild() || played.count == 0) return played;
    auto& overrides = host::processAssetOverrides();
    if (overrides.size() == 0) return played;
    if (auto found = overrides.find(played.bytes, played.count)) {
        played.bytes = found->bytes.data();
        played.count = found->bytes.size();
        played.assetOverride = std::move(found);
    }
    return played;
}

auto gameHasAsset(host::EngineAssetKind kind, std::string_view identity, const godot::Dictionary& endpointBindings,
    godot::Node* sceneNode) -> bool
{
    const auto key = std::string(identity);
    const auto text = godot::String::utf8(key.c_str());
    if (endpointBindings.has(text) && isKind(kind, endpointBindings[text])) return true;
    if (sceneNode && sceneNode->is_inside_tree()) {
        auto pending = std::vector<godot::Node*>{sceneNode->get_tree()->get_root()};
        while (!pending.empty()) {
            auto* node = pending.back();
            pending.pop_back();
            if (auto* player = godot::Object::cast_to<LiberaFxEffect>(node);
                player && player->hasResourceBinding(kind, key))
                return true;
            for (auto index = node->get_child_count(true) - 1; index >= 0; --index)
                pending.push_back(node->get_child(index, true));
        }
    }
    return projectResource(kind, identity).is_valid();
}

void bindTransferredResources(LiberaFxEffect& player, const PlayedPackage& played)
{
    if (!played.assetOverride) return;
    auto references = std::vector<host::EngineAssetReference>{};
    if (host::packageEngineAssets(played.bytes, played.count, references) != Result::Ok) return;
    for (const auto& reference : references) {
        if (player.hasResourceBinding(reference.kind, reference.path)) continue;
        if (auto resource = projectResource(reference.kind, reference.path); resource.is_valid())
            player.bindResource(reference.kind, reference.path, resource);
    }
}

godot::PackedStringArray LiberaFxEffect::_package_resources(const PackedByteArray& packageBytes)
{
    auto paths = godot::PackedStringArray{};
    auto references = std::vector<host::EngineAssetReference>{};
    if (host::packageEngineAssets(packageBytes.ptr(), static_cast<std::size_t>(packageBytes.size()), references) != Result::Ok) return paths;
    for (const auto& reference : references) paths.push_back(godot::String::utf8(reference.path.c_str()));
    return paths;
}

void LiberaAssetOverrideMarker::ensure(godot::Node& anyNodeInTree)
{
    static auto markerId = std::uint64_t{};
    if (!developmentBuild() || !anyNodeInTree.is_inside_tree()) return;
    if (godot::ObjectDB::get_instance(markerId)) return;
    auto* root = anyNodeInTree.get_tree()->get_root();
    if (auto* found = root->get_node_or_null(godot::NodePath(kLbMarkerName))) {
        markerId = found->get_instance_id();
        return;
    }
    auto* marker = memnew(LiberaAssetOverrideMarker);
    marker->set_name(kLbMarkerName);
    markerId = marker->get_instance_id();
    root->call_deferred("add_child", marker); // the root may be busy setting up its children
}

void LiberaAssetOverrideMarker::_ready()
{
    set_process_mode(PROCESS_MODE_ALWAYS);
    auto* layer = memnew(godot::CanvasLayer);
    layer->set_layer(128);
    add_child(layer);
    auto* label = memnew(godot::Label);
    label->set_position(godot::Vector2(12, 12));
    label->add_theme_color_override("font_color", godot::Color(1.0f, 0.6f, 0.1f));
    label->add_theme_color_override("font_outline_color", godot::Color(0, 0, 0));
    label->add_theme_constant_override("outline_size", 4);
    label->set_visible(false);
    layer->add_child(label);
    labelId_ = label->get_instance_id();
    set_process(true);
    refresh();
}

void LiberaAssetOverrideMarker::_process(double)
{
    refresh();
}

void LiberaAssetOverrideMarker::refresh()
{
    auto& overrides = host::processAssetOverrides();
    const auto count = static_cast<std::int64_t>(overrides.size());
    const auto revision = overrides.revision();
    if (revision != revision_) {
        revision_ = revision;
        auto names = godot::String{};
        for (const auto& info : overrides.list())
            names += (names.is_empty() ? "" : ", ") + godot::String::utf8(info.label.c_str());
        godot::UtilityFunctions::print("LIBERA FX: ", count, " transferred asset override(s) active",
            names.is_empty() ? godot::String{} : ": " + names);
    }
    if (auto* label = godot::Object::cast_to<godot::Label>(godot::ObjectDB::get_instance(labelId_))) {
        label->set_visible(count != 0);
        if (count != 0)
            label->set_text(godot::vformat("LIBERA FX: %d transferred asset override(s) active (debug build)", count));
    }
}

void registerAssetOverrideClasses()
{
    godot::ClassDB::register_internal_class<LiberaAssetOverrideMarker>();
}

} // namespace liberafx::godot_adapter
