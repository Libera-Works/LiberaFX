#include "LiberaFxGodotLodViews.h"
#include "LiberaFxGodotViewports.h"
#include "../Host/LiberaFxGodotQuality.h"
#include "LiberaFxGodotRenderViews.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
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
std::unordered_set<std::uint64_t> reportedCameras;
// #125: the cameras of the awake View Places. They need no layer of their own: a place's effect is drawn for that camera alone
// (placeOf), so the layer of its view shows it.
std::vector<Slot> placeCameras;
constexpr int kLbPlaceIndex = kLbMaxLodViewLayers; // in FadeValue, after the cameras with a layer
struct OwnPlace final {
    std::uint64_t camera = 0, frame = 0;
};
std::unordered_map<std::uint64_t, OwnPlace> ownPlaces; // per draw key, for a call outside its effect's drawing
levels::ViewBandTracker tracker;
// #249: the draws (instance keys) whose material reads LOD Fade, and per draw this frame the cameras that draw it
// grouped by the LOD Fade they see (§8.2.8) with each group's layer bits.
struct FadeValue final {
    std::uint64_t frame = ~0ull;
    levels::LodFadeVariants variants;
    std::array<std::uint32_t, levels::kLbMaxLodFadeVariants> masks{};
    // #285: the draw was limited this frame (layerMask ran past its early outs): the cameras whose band draws it and
    // the LOD Fade each sees (1, 1, 0, 0 outside a transition window).
    bool limited = false;
    std::uint32_t drawn = 0;
    std::array<std::array<double, 4>, kLbMaxLodViewLayers + 1> cameraFade{};
};
int withoutLayer = 0;
int countingWithoutLayer = 0;
// #285: the draws split per camera (splitsByCamera), with the frame they were split for.
struct CameraSplit final {
    std::uint64_t frame = 0;
    std::vector<CameraGroup> groups;
};
std::unordered_map<std::uint64_t, CameraSplit> cameraSplits;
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

// The slot id has, else a free one; -1: none is left.
auto slotFor(std::uint64_t id) -> int
{
    auto free = -1;
    for (auto index = 0; index < layerCount; ++index)
    {
        const auto camera = slots[static_cast<std::size_t>(index)].camera;
        if (camera == id) return index;
        if (free < 0 && camera == 0) free = index;
    }
    return free;
}

// Once for each camera.
void reportNoLayer(const godot::Camera3D& camera)
{
    if (!reportedCameras.insert(static_cast<std::uint64_t>(camera.get_instance_id())).second) return;
    godot::UtilityFunctions::push_warning("LIBERA FX: the camera '", godot::String(camera.get_path()),
        "' does not show every card of an effect: cards with a distance or quality limit and cards that read the camera are "
        "missing. ", layerCount, " other cameras draw at the same time, and there is one visual layer for each. "
        "Let fewer cameras draw at once, or reserve more layers in the project settings: a smaller libera_fx/lod/first_view_layer (now ",
        firstBit + 1, ") and a larger libera_fx/lod/view_layer_count (now ", layerCount, "), up to layer 20.");
}

void addCamera(godot::Camera3D* camera, bool place, std::array<bool, kLbMaxLodViewLayers>& seen)
{
    if (!camera || !camera->is_inside_tree()) return;
    const auto id = static_cast<std::uint64_t>(camera->get_instance_id());
    if (place)
    {
        placeCameras.push_back(Slot{id, camera->get_global_transform().origin, camera->get_cull_mask()});
        return;
    }
    const auto index = slotFor(id);
    if (index < 0)
    {
        ++countingWithoutLayer;
        reportNoLayer(*camera);
        return;
    }
    auto& slot = slots[static_cast<std::size_t>(index)];
    slot.camera = id;
    // The reserved range belongs to LIBERA: the camera keeps only its own bit of it (a new camera's default cull mask
    // has all twenty layers).
    const auto range = ((1u << layerCount) - 1u) << firstBit;
    const auto wanted = (camera->get_cull_mask() & ~range) | (1u << (firstBit + index));
    if (camera->get_cull_mask() != wanted) camera->set_cull_mask(wanted);
    slot.position = camera->get_global_transform().origin;
    slot.cullMask = camera->get_cull_mask();
    seen[static_cast<std::size_t>(index)] = true;
}

// The place's camera that the draw instanceKey is made for, if any: of the place its effect stands in. For an effect that stands
// in none, the first place that shows its view, when no camera of the game does.
auto placeOf(std::uint64_t instanceKey, std::uint32_t viewLayer) -> Slot
{
    auto own = render_views::currentPlaceCamera();
    if (own == render_views::kLbNoEffect)
    {
        const auto known = ownPlaces.find(instanceKey);
        own = known == ownPlaces.end() ? 0 : known->second.camera;
    }
    else if (own != 0) ownPlaces[instanceKey] = {own, collectedFrame};
    else ownPlaces.erase(instanceKey);
    if (viewLayer == 0 || placeCameras.empty()) return {};
    if (own == 0)
        for (auto index = 0; index < layerCount; ++index)
            if (const auto& slot = slots[static_cast<std::size_t>(index)]; slot.camera != 0 && (slot.cullMask & viewLayer) != 0) return {};
    for (const auto& camera : placeCameras)
        if ((camera.cullMask & viewLayer) != 0 && (own == 0 || camera.camera == own)) return camera;
    return {};
}

// The cameras that show viewLayer and have a layer, or the one place's: see(camera, its index in FadeValue, its layer bit).
template <typename See>
void forCameras(std::uint64_t instanceKey, std::uint32_t viewLayer, const See& see)
{
    if (const auto place = placeOf(instanceKey, viewLayer); place.camera != 0) return see(place, kLbPlaceIndex, viewLayer);
    for (auto index = 0; index < layerCount; ++index)
    {
        const auto& slot = slots[static_cast<std::size_t>(index)];
        if (slot.camera != 0 && (viewLayer == 0 || (slot.cullMask & viewLayer) != 0)) see(slot, index, 1u << (firstBit + index));
    }
}

// Once per process frame: the current camera of every viewport that draws.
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
    for (auto it = cameraSplits.begin(); it != cameraSplits.end();)
        if (frame > it->second.frame && frame - it->second.frame > levels::kLbForgetViewFrames) it = cameraSplits.erase(it);
        else ++it;
    for (auto it = ownPlaces.begin(); it != ownPlaces.end();)
        if (frame > it->second.frame && frame - it->second.frame > levels::kLbForgetViewFrames) it = ownPlaces.erase(it);
        else ++it;
    placeCameras.clear();
    auto seen = std::array<bool, kLbMaxLodViewLayers>{};
    countingWithoutLayer = 0;
    for (const auto id : viewports::drawing())
        if (auto* viewport = godot::Object::cast_to<godot::Viewport>(godot::ObjectDB::get_instance(id)))
            addCamera(viewport->get_camera_3d(), render_views::isPlace(viewport), seen);
    for (auto index = 0; index < kLbMaxLodViewLayers; ++index)
        if (!seen[static_cast<std::size_t>(index)]) slots[static_cast<std::size_t>(index)] = Slot{};
    withoutLayer = countingWithoutLayer;
}

} // namespace

auto share(const levels::DrawLevels& levels) -> std::shared_ptr<const levels::DrawLevels>
{
    return levels.entries.empty() ? nullptr : std::make_shared<const levels::DrawLevels>(levels);
}

auto tierOf(bool known, int tier) -> int { return known && tier >= 0 && tier < 5 ? tier : 2; }

void camerasChanged()
{
    viewports::changed();
    const auto guard = std::lock_guard(lock);
    collectedFrame = ~0ull;
}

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
    // #249: the window runs on the real clock; only a draw whose material reads LOD Fade keeps drawing through it.
    const auto seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto window = fading.count(instanceKey) != 0 ? levels.table->transition : 0.0;
    auto& fade = fades[instanceKey];
    if (fade.frame != frame) fade = FadeValue{frame};
    fade.limited = true;
    fade.drawn = 0;
    const auto windowed = window > 0;
    auto mask = 0u;
    forCameras(instanceKey, viewLayer, [&](const Slot& slot, int index, std::uint32_t bit) {
        const auto preview = lodDistanceOverride(); // #146/#185 editor LOD preview, else the camera's own distance
        const auto distance = preview >= 0 ? preview : static_cast<double>(slot.position.distance_to(anchor)) / metres;
        tracker.band(instanceKey, slot.camera, bands, distance, levels.table->hysteresis, frame, seconds,
            levels.table->transition);
        const auto transition = levels::transition(*levels.table, levels.entry, chosen,
            tracker.state(instanceKey, slot.camera), window);
        if (!transition.drawn) return;
        mask |= bit;
        fade.drawn |= 1u << index;
        fade.cameraFade[static_cast<std::size_t>(index)] = windowed
            ? std::array<double, 4>{transition.fade, transition.progress, transition.direction, 0.0}
            : std::array<double, 4>{1.0, 1.0, 0.0, 0.0};
        if (!windowed) return;
        const double value[3]{transition.fade, transition.progress, transition.direction};
        fade.masks[fade.variants.add(slot.camera, value)] |= bit;
    });
    // §8.2.8: while cameras see different LOD Fades this draw shows only to group 0's; the others get render data of
    // their own (variantMask).
    return fade.variants.count() > 1 && splitting.count(instanceKey) != 0 ? fade.masks[0] : mask;
}

auto drawnAnywhere(const Levels& levels, std::uint64_t instanceKey, const godot::Vector3& anchor, double unitsPerMetre,
    int tier, std::uint32_t viewLayer) -> bool
{
    if (!levels.table || levels.entry < 0) return true;
    const auto chosen = static_cast<std::uint32_t>(tier < 0 ? 2 : tier);
    if (!levels::limited(*levels.table, levels.entry, chosen)) return true;
    auto inPlace = false; // #125: a View Place's camera counts only for the view it shows
    if (viewLayer != 0)
    {
        const auto guard = std::lock_guard(lock);
        collect();
        inPlace = placeOf(instanceKey, viewLayer).camera != 0;
    }
    return layerMask(levels, instanceKey, anchor, unitsPerMetre, tier, 0u, inPlace ? viewLayer : 0u) != 0;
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
    if (const auto split = cameraSplits.find(instanceKey); split != cameraSplits.end()) // #285 the group's camera's value
    {
        const auto& groups = split->second.groups;
        if (groups.empty()) return;
        const auto& fade = groups[static_cast<std::size_t>(std::clamp(currentVariant, 0, static_cast<int>(groups.size()) - 1))].fade;
        std::copy(std::begin(fade), std::end(fade), out);
        return;
    }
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

auto viewVariants(std::uint64_t instanceKey) -> int
{
    const auto guard = std::lock_guard(lock);
    if (const auto split = cameraSplits.find(instanceKey); split != cameraSplits.end())
        return std::max(1, static_cast<int>(split->second.groups.size()));
    const auto found = fades.find(instanceKey);
    return found == fades.end() || fading.count(instanceKey) == 0 || splitting.count(instanceKey) == 0 ? 1
        : std::max(1, static_cast<int>(found->second.variants.count()));
}

auto variantMask(std::uint64_t instanceKey, int variant) -> std::uint32_t
{
    const auto guard = std::lock_guard(lock);
    if (const auto split = cameraSplits.find(instanceKey); split != cameraSplits.end())
        return split->second.groups.size() > 1 && variant >= 0 && variant < static_cast<int>(split->second.groups.size())
            ? split->second.groups[static_cast<std::size_t>(variant)].mask : 0u;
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
    cameraSplits.erase(instanceKey);
    ownPlaces.erase(instanceKey);
    tracker.forgetInstance(instanceKey);
}

void cameraGroups(std::uint64_t instanceKey, std::uint32_t viewLayer, std::vector<CameraGroup>& out)
{
    out.clear();
    const auto guard = std::lock_guard(lock);
    collect();
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    const auto found = fades.find(instanceKey);
    // The draw's bands as of this frame, or the last one when it is split before its layer mask is set this frame.
    const auto* limited = found != fades.end() && found->second.frame + 1 >= frame && found->second.limited ? &found->second : nullptr;
    forCameras(instanceKey, viewLayer, [&](const Slot& slot, int index, std::uint32_t bit) {
        if (limited && (limited->drawn & (1u << index)) == 0) return;
        auto group = CameraGroup{slot.camera, bit};
        if (limited) std::copy(limited->cameraFade[static_cast<std::size_t>(index)].begin(),
            limited->cameraFade[static_cast<std::size_t>(index)].end(), group.fade);
        out.push_back(group);
    });
}

void warnDecalCameras(const godot::Node& effect, std::uint32_t viewDependent, std::uint64_t instanceKey, std::uint32_t viewLayer)
{
    static auto warned = false;
    if (warned || (viewDependent & (draw::kLbViewDependentViewRows | draw::kLbViewDependentProjection)) == 0) return;
    auto groups = std::vector<CameraGroup>{};
    cameraGroups(instanceKey, viewLayer, groups);
    if (groups.size() < 2) return;
    warned = true;
    godot::UtilityFunctions::push_warning("LiberaFX: a Decal Renderer of '", effect.get_name(), "' reads the camera, and ",
        static_cast<std::int64_t>(groups.size()), " cameras draw it. A decal follows one camera: every camera shows it as placed for that one.");
}

auto splitsByCamera(std::uint64_t instanceKey, std::uint32_t viewLayer) -> int
{
    auto groups = std::vector<CameraGroup>{};
    cameraGroups(instanceKey, viewLayer, groups);
    const auto guard = std::lock_guard(lock);
    auto& split = cameraSplits[instanceKey];
    split.frame = godot::Engine::get_singleton()->get_process_frames();
    split.groups = std::move(groups);
    return std::max(1, static_cast<int>(split.groups.size()));
}

auto variantCamera(std::uint64_t instanceKey) -> std::uint64_t
{
    const auto guard = std::lock_guard(lock);
    const auto split = cameraSplits.find(instanceKey);
    if (split == cameraSplits.end() || split->second.groups.empty()) return 0;
    const auto& groups = split->second.groups;
    return groups[static_cast<std::size_t>(std::clamp(currentVariant, 0, static_cast<int>(groups.size()) - 1))].camera;
}

auto camerasWithoutLayer() -> int
{
    const auto guard = std::lock_guard(lock);
    return withoutLayer;
}

auto lastBand(std::uint64_t instanceKey, std::uint64_t cameraId) -> std::int32_t
{
    const auto guard = std::lock_guard(lock);
    return tracker.lastBand(instanceKey, cameraId);
}

} // namespace liberafx::godot_adapter::lod_views
