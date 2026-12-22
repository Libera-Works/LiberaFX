#pragma once

#include "liberafx/engine/Renderer/LbDrawLevels.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::lod_views {

// #146/#185 LOD per view in Godot (docs/design/quality-lod.md §3.5). Godot has no per-view hook for scene geometry, so
// LOD views are visibility layers: every 3D camera that renders (the root viewport's and each SubViewport's current
// camera) gets one bit of a reserved range of layers (project settings libera_fx/lod/first_view_layer, default 13, and
// libera_fx/lod/view_layer_count, default 8: layers 13..20), and keeps only its own bit of that range in its cull mask. A
// Framebuffer draw limited by quality / LOD at the current tier carries only the bits of the cameras whose band includes
// it (a draw of a non-Game Render View: only cameras that draw that view); every other draw keeps its layers. The range
// must lie in layers 1..20: LIBERA's render-target layers (21..28) and Render View layers (29..32) use the rest of
// Godot's 32 layer bits, so one camera per reserved layer is a real limit. More cameras than layers: the later ones see
// no limited draw (logged once for each camera). The camera of a View Place (#125) needs no layer: a place's effect is drawn
// for that camera alone, on the layer of its view.
inline constexpr int kLbMaxLodViewLayers = 20;
inline constexpr int kLbDefaultLodViewLayerCount = 8;
inline constexpr int kLbDefaultFirstLodViewLayer = 13; // 1-based, as in the editor

// A renderer's quality / LOD: the scope's table and its entry (-1 = every tier and band).
struct Levels final {
    std::shared_ptr<const levels::DrawLevels> table;
    std::int32_t entry = levels::kLbNoLevels;
};

// The scope's table when any renderer is limited, else null (shared by its renderers).
auto share(const levels::DrawLevels& levels) -> std::shared_ptr<const levels::DrawLevels>;

// The layer mask of a Framebuffer draw this frame: base when it is not limited at tier (or tier < 0: High), else the
// LOD bits of the cameras whose band at anchor (Godot units; unitsPerMetre converts) includes it. viewLayer: the
// draw's Render View layer (#128), 0 for Game. instanceKey: the draw's hysteresis key (an instance or node id).
auto layerMask(const Levels& levels, std::uint64_t instanceKey, const godot::Vector3& anchor, double unitsPerMetre,
    int tier, std::uint32_t base, std::uint32_t viewLayer) -> std::uint32_t;

// Whether any camera's band draws the draw this frame (true when it is not limited at tier): Render Texture draws and
// decals, which are not per camera, follow this. viewLayer: the draw's Render View layer, for an effect in a View Place.
auto drawnAnywhere(const Levels& levels, std::uint64_t instanceKey, const godot::Vector3& anchor, double unitsPerMetre,
    int tier, std::uint32_t viewLayer) -> bool;

// The tier LOD uses for a host quality snapshot (Known: its tier, else High).
auto tierOf(bool known, int tier) -> int;

// #249 (quality-lod.md §8.2): marks a draw (its instance key) whose material reads LOD Fade: it then keeps drawing
// through the scope's transition window at a LOD border. §8.2.9: its last layerMask groups the cameras that draw it by
// the LOD Fade they see; layerMask returns group 0's cameras, viewVariants how many groups there are (1 while the
// cameras agree) and variantMask the cameras of a group, whose own instance (set up under ScopedVariant) carries that
// mask. lodFade: the current group's LOD Fade (fade, progress, direction, 0; 1, 1, 0, 0 when unknown). forget: drop a
// destroyed draw.
void markFades(std::uint64_t instanceKey);
void lodFade(std::uint64_t instanceKey, double out[4]);
auto viewVariants(std::uint64_t instanceKey) -> int;
// The draw keeps render data per group (else it shows to every camera with the strongest camera's value).
void splitsByFade(std::uint64_t instanceKey);
// A key for a draw with no instance of its own (a CPU decal set): never an object id.
auto nextDrawKey() -> std::uint64_t;
auto variantMask(std::uint64_t instanceKey, int variant) -> std::uint32_t;
void forget(std::uint64_t instanceKey);
// Builds one group's render data: lodFade gives that group's value while it lives (render thread of the scene: one).
struct ScopedVariant final {
    explicit ScopedVariant(int variant);
    ~ScopedVariant();
    ScopedVariant(const ScopedVariant&) = delete;
    ScopedVariant& operator=(const ScopedVariant&) = delete;
    int previous;
};
// #285 (camera-views.md "Per-view evaluation"): a view-dependent draw (its Render Graph reads the camera, or it sorts
// by View Depth / Distance) keeps render data per camera. cameraGroups lists the cameras that draw it this frame: those
// with a LOD view layer whose cull mask shows the draw's Render View layer (viewLayer, 0 = Game) and, for a draw
// limited by quality / LOD (its layerMask ran this frame), whose band draws it, each with its layer bit and the LOD
// Fade it sees. One camera: no split. A camera past the reserved layers gets no layer and so draws no per-camera
// draw: counted (camerasWithoutLayer, statistics) and logged once for each camera.
struct CameraGroup final {
    std::uint64_t camera = 0; // ObjectID of the Camera3D
    std::uint32_t mask = 0;   // its LOD view layer bit
    double fade[4]{1, 1, 0, 0};
};
void cameraGroups(std::uint64_t instanceKey, std::uint32_t viewLayer, std::vector<CameraGroup>& out);
// The same for a draw built through ScopedVariant (CPU draws): from this call on this frame its groups are its cameras
// (viewVariants is their count, variantMask a camera's bit while there is more than one, lodFade the current group's
// camera's value) and variantCamera the current group's camera (0 when the draw is not split per camera).
auto splitsByCamera(std::uint64_t instanceKey, std::uint32_t viewLayer) -> int;
auto variantCamera(std::uint64_t instanceKey) -> std::uint64_t;
// A decal is one scene object for every camera (docs/site/decal-renderer.md): one whose Render Graph reads the camera
// (viewDependent, draw::ViewDependence bits) follows one of them. Warns once per run, naming the effect's node, when more
// than one camera draws such a decal. Main thread.
void warnDecalCameras(const godot::Node& effect, std::uint32_t viewDependent, std::uint64_t instanceKey, std::uint32_t viewLayer);
// Rendering 3D cameras that got no LOD view layer at the last collection (0 while they fit).
auto camerasWithoutLayer() -> int;
// The cameras are listed once per frame: list them again (#125: a View Place woke, and its effect draws in this frame).
void camerasChanged();
// Verification: the band a camera got last for instanceKey, or levels::kLbNoPreviousBand.
auto lastBand(std::uint64_t instanceKey, std::uint64_t cameraId) -> std::int32_t;

} // namespace liberafx::godot_adapter::lod_views
