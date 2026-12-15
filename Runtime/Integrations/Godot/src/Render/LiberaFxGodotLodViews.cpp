#include "LiberaFxGodotLodViews.h"
#include "../Player/LiberaFxGodotQuality.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <array>
#include <mutex>

namespace liberafx::godot_adapter::lod_views {

namespace {

// Namespace-scope state holds no godot types (they would construct before godot-cpp is initialised).
struct Slot final {
    std::uint64_t camera = 0; // ObjectID
    godot::Vector3 position;
    std::uint32_t cullMask = 0;
};

std::mutex lock;
std::array<Slot, kLbMaxLodViewLayers> slots;
std::uint64_t collectedFrame = ~0ull;
int firstBit = kLbDefaultFirstLodViewLayer - 1;
int layerCount = kLbDefaultLodViewLayerCount;
bool reportedFull = false;
levels::ViewBandTracker tracker;

// The range from the project settings; a range outside layers 1..20 falls back to the defaults (logged once).
void readRange()
{
    auto* settings = godot::ProjectSettings::get_singleton();
    const auto read = [&](const char* name, int fallback) {
        const auto key = godot::String(name);
        return settings && settings->has_setting(key) ? static_cast<int>(settings->get_setting(key)) : fallback;
    };
    auto first = read("libera_fx/lod/first_view_layer", kLbDefaultFirstLodViewLayer);
    auto count = read("libera_fx/lod/view_layer_count", kLbDefaultLodViewLayerCount);
    if (first < 1 || count < 1 || first + count - 1 > kLbMaxLodViewLayers)
    {
        static auto reported = false;
        if (!reported)
        {
            reported = true;
            godot::UtilityFunctions::push_warning("LiberaFX: libera_fx/lod/first_view_layer ", first, " and view_layer_count ", count,
                " leave layers 1..20; using layers 13..20.");
        }
        first = kLbDefaultFirstLodViewLayer;
        count = kLbDefaultLodViewLayerCount;
    }
    firstBit = first - 1;
    layerCount = count;
}

void addCamera(godot::Camera3D* camera, std::array<bool, kLbMaxLodViewLayers>& seen)
{
    if (!camera || !camera->is_inside_tree()) return;
    const auto id = static_cast<std::uint64_t>(camera->get_instance_id());
    auto free = -1;
    for (auto index = 0; index < layerCount; ++index)
    {
        auto& slot = slots[static_cast<std::size_t>(index)];
        if (slot.camera == id) { free = index; break; }
        if (free < 0 && slot.camera == 0) free = index;
    }
    if (free < 0)
    {
        if (!reportedFull)
        {
            reportedFull = true;
            godot::UtilityFunctions::push_warning("LiberaFX: more than ", layerCount,
                " cameras render; later ones draw no quality / LOD limited cards (raise libera_fx/lod/view_layer_count).");
        }
        return;
    }
    auto& slot = slots[static_cast<std::size_t>(free)];
    slot.camera = id;
    // The reserved range belongs to LIBERA: the camera keeps only its own bit of it (a new camera's default cull mask
    // has all twenty layers).
    const auto range = ((1u << layerCount) - 1u) << firstBit;
    const auto wanted = (camera->get_cull_mask() & ~range) | (1u << (firstBit + free));
    if (camera->get_cull_mask() != wanted) camera->set_cull_mask(wanted);
    slot.position = camera->get_global_transform().origin;
    slot.cullMask = camera->get_cull_mask();
    seen[static_cast<std::size_t>(free)] = true;
}

// Once per process frame: the current camera of the root viewport and of every SubViewport.
void collect()
{
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    if (frame == collectedFrame) return;
    collectedFrame = frame;
    const auto previous = std::make_pair(firstBit, layerCount);
    readRange();
    if (previous != std::make_pair(firstBit, layerCount)) slots = {}; // a changed range reassigns every camera
    tracker.endFrame(frame);
    auto seen = std::array<bool, kLbMaxLodViewLayers>{};
    auto* tree = godot::Object::cast_to<godot::SceneTree>(godot::Engine::get_singleton()->get_main_loop());
    auto* root = tree ? tree->get_root() : nullptr;
    if (root)
    {
        addCamera(root->get_camera_3d(), seen);
        const auto viewports = root->find_children("*", "SubViewport", true, false);
        for (auto index = 0; index < viewports.size(); ++index)
            if (auto* viewport = godot::Object::cast_to<godot::SubViewport>(viewports[index]))
                if (viewport->get_update_mode() != godot::SubViewport::UPDATE_DISABLED) addCamera(viewport->get_camera_3d(), seen);
    }
    for (auto index = 0; index < kLbMaxLodViewLayers; ++index)
        if (!seen[static_cast<std::size_t>(index)]) slots[static_cast<std::size_t>(index)] = Slot{};
}

} // namespace

auto share(const levels::DrawLevels& levels) -> std::shared_ptr<const levels::DrawLevels>
{
    return levels.entries.empty() ? nullptr : std::make_shared<const levels::DrawLevels>(levels);
}

auto tierOf(bool known, int tier) -> int { return known && tier >= 0 && tier < 5 ? tier : 2; }

auto layerMask(const Levels& levels, std::uint64_t instanceKey, const godot::Vector3& anchor, double unitsPerMetre,
    int tier, std::uint32_t base, std::uint32_t viewLayer) -> std::uint32_t
{
    if (!levels.table || levels.entry < 0) return base;
    const auto chosen = static_cast<std::uint32_t>(tier < 0 ? 2 : tier);
    if (!levels::limited(*levels.table, levels.entry, chosen)) return base;
    const auto guard = std::lock_guard(lock);
    collect();
    const auto& bands = levels.table->bands[chosen];
    const auto metres = unitsPerMetre > 0 ? unitsPerMetre : 1.0;
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    auto mask = 0u;
    for (auto index = 0; index < layerCount; ++index)
    {
        const auto& slot = slots[static_cast<std::size_t>(index)];
        if (slot.camera == 0) continue;
        if (viewLayer != 0 && (slot.cullMask & viewLayer) == 0) continue; // that camera does not draw the draw's view
        const auto preview = lodDistanceOverride(); // #146/#185 editor LOD preview, else the camera's own distance
        const auto distance = preview >= 0 ? preview : static_cast<double>(slot.position.distance_to(anchor)) / metres;
        const auto band = tracker.band(instanceKey, slot.camera, bands, distance, levels.table->hysteresis, frame);
        if (levels::enabled(*levels.table, levels.entry, chosen, band)) mask |= 1u << (firstBit + index);
    }
    return mask;
}

auto drawnAnywhere(const Levels& levels, std::uint64_t instanceKey, const godot::Vector3& anchor, double unitsPerMetre,
    int tier) -> bool
{
    if (!levels.table || levels.entry < 0) return true;
    const auto chosen = static_cast<std::uint32_t>(tier < 0 ? 2 : tier);
    if (!levels::limited(*levels.table, levels.entry, chosen)) return true;
    return layerMask(levels, instanceKey, anchor, unitsPerMetre, tier, 0u, 0u) != 0;
}

auto lastBand(std::uint64_t instanceKey, std::uint64_t cameraId) -> std::int32_t
{
    const auto guard = std::lock_guard(lock);
    return tracker.lastBand(instanceKey, cameraId);
}

} // namespace liberafx::godot_adapter::lod_views
