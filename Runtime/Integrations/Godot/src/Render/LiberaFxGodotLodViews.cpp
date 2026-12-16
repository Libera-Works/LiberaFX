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
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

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
// #249: the draws (instance keys) whose Render Graph reads LOD Fade, and per draw this frame the cameras that draw it
// grouped by the LOD Fade they see (§8.2.8) with each group's layer bits.
struct FadeValue final {
    std::uint64_t frame = ~0ull;
    levels::LodFadeVariants variants;
    std::array<std::uint32_t, levels::kLbMaxLodFadeVariants> masks{};
};
int currentVariant = 0;
std::unordered_set<std::uint64_t> fading;
// §8.2.8: the draws that keep render data per group of cameras (splitsByFade); any other fading draw shows to every
// camera that draws it with the LOD Fade of the camera that shows it most.
std::unordered_set<std::uint64_t> splitting;
std::unordered_map<std::uint64_t, FadeValue> fades;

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
    // #249: a draw not asked about for a while (destroyed, or no longer limited) is forgotten.
    for (auto it = fades.begin(); it != fades.end();)
        if (frame > it->second.frame && frame - it->second.frame > levels::kLbForgetViewFrames)
        {
            fading.erase(it->first);
            splitting.erase(it->first);
            it = fades.erase(it);
        }
        else ++it;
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
    // #249: the window runs on the real clock; only a draw whose Render Graph reads LOD Fade keeps drawing through it.
    const auto seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto window = fading.count(instanceKey) != 0 ? levels.table->transition : 0.0;
    auto& fade = fades[instanceKey];
    if (fade.frame != frame) fade = FadeValue{frame};
    const auto windowed = window > 0;
    auto mask = 0u;
    for (auto index = 0; index < layerCount; ++index)
    {
        const auto& slot = slots[static_cast<std::size_t>(index)];
        if (slot.camera == 0) continue;
        if (viewLayer != 0 && (slot.cullMask & viewLayer) == 0) continue; // that camera does not draw the draw's view
        const auto preview = lodDistanceOverride(); // #146/#185 editor LOD preview, else the camera's own distance
        const auto distance = preview >= 0 ? preview : static_cast<double>(slot.position.distance_to(anchor)) / metres;
        tracker.band(instanceKey, slot.camera, bands, distance, levels.table->hysteresis, frame, seconds,
            levels.table->transition);
        const auto transition = levels::transition(*levels.table, levels.entry, chosen,
            tracker.state(instanceKey, slot.camera), window);
        if (!transition.drawn) continue;
        mask |= 1u << (firstBit + index);
        if (!windowed) continue;
        const double value[3]{transition.fade, transition.progress, transition.direction};
        fade.masks[fade.variants.add(slot.camera, value)] |= 1u << (firstBit + index);
    }
    // §8.2.8: while cameras see different LOD Fades this draw shows only to group 0's; the others get render data of
    // their own (variantMask).
    return fade.variants.count() > 1 && splitting.count(instanceKey) != 0 ? fade.masks[0] : mask;
}

auto drawnAnywhere(const Levels& levels, std::uint64_t instanceKey, const godot::Vector3& anchor, double unitsPerMetre,
    int tier) -> bool
{
    if (!levels.table || levels.entry < 0) return true;
    const auto chosen = static_cast<std::uint32_t>(tier < 0 ? 2 : tier);
    if (!levels::limited(*levels.table, levels.entry, chosen)) return true;
    return layerMask(levels, instanceKey, anchor, unitsPerMetre, tier, 0u, 0u) != 0;
}

void markFades(std::uint64_t instanceKey)
{
    const auto guard = std::lock_guard(lock);
    fading.insert(instanceKey);
    // Kept with a fade entry so it is forgotten with it (a draw that is never limited has no other).
    auto& fade = fades[instanceKey];
    if (fade.frame == ~0ull) fade.frame = godot::Engine::get_singleton()->get_process_frames();
}

void lodFade(std::uint64_t instanceKey, double out[4])
{
    const auto guard = std::lock_guard(lock);
    out[0] = 1, out[1] = 1, out[2] = 0, out[3] = 0;
    const auto found = fades.find(instanceKey);
    if (found == fades.end()) return;
    const auto& variants = found->second.variants;
    if (splitting.count(instanceKey) != 0)
    {
        variants.value(static_cast<std::uint32_t>(std::max(0, currentVariant)), out);
        return;
    }
    for (auto variant = 0u; variant < variants.count(); ++variant)
    {
        double value[4];
        variants.value(variant, value);
        if (variant == 0 || value[0] > out[0]) std::copy(value, value + 4, out);
    }
}

auto nextDrawKey() -> std::uint64_t
{
    static auto next = std::atomic<std::uint64_t>{std::uint64_t{1} << 62};
    return next.fetch_add(1);
}

void splitsByFade(std::uint64_t instanceKey)
{
    const auto guard = std::lock_guard(lock);
    splitting.insert(instanceKey);
}

auto fadeVariants(std::uint64_t instanceKey) -> int
{
    const auto guard = std::lock_guard(lock);
    const auto found = fades.find(instanceKey);
    return found == fades.end() || fading.count(instanceKey) == 0 || splitting.count(instanceKey) == 0 ? 1
        : std::max(1, static_cast<int>(found->second.variants.count()));
}

auto variantMask(std::uint64_t instanceKey, int variant) -> std::uint32_t
{
    const auto guard = std::lock_guard(lock);
    const auto found = fades.find(instanceKey);
    return found == fades.end() || variant < 0 || variant >= static_cast<int>(levels::kLbMaxLodFadeVariants) ? 0u
        : found->second.masks[static_cast<std::size_t>(variant)];
}

ScopedVariant::ScopedVariant(int variant) : previous(currentVariant) { currentVariant = variant; }
ScopedVariant::~ScopedVariant() { currentVariant = previous; }

void forget(std::uint64_t instanceKey)
{
    const auto guard = std::lock_guard(lock);
    fading.erase(instanceKey);
    splitting.erase(instanceKey);
    fades.erase(instanceKey);
    tracker.forgetInstance(instanceKey);
}

auto lastBand(std::uint64_t instanceKey, std::uint64_t cameraId) -> std::int32_t
{
    const auto guard = std::lock_guard(lock);
    return tracker.lastBand(instanceKey, cameraId);
}

} // namespace liberafx::godot_adapter::lod_views
