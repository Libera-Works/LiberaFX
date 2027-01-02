#pragma once

#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cstdint>
#include <vector>

namespace godot {
class Camera3D;
class Node;
class Viewport;
} // namespace godot

namespace liberafx::godot_adapter::render_views {

// #128 per-view drawing (docs/design/camera-views.md "Drawing per view"). Godot has no per-view hook for scene
// geometry, so Render Views are visibility layers: every Framebuffer draw of a scope whose Render View is not Game
// carries only that view's layer bit (layers 29..32, after the render-target slots' 21..28); a camera draws the
// view when its cull mask has the bit. A camera draws a view when an effect maps it (set_camera_view)
// or when it is in the group "libera_view_<Name>"; this module adds the bit to such cameras' cull masks.
// Game draws keep their nodes' layers, so a view camera still sees Game draws unless its cull mask leaves those
// layers out (engine-differences: Godot). At most four non-Game Render Views per process; a fifth draws as Game
// (logged once).
inline constexpr int kLbFirstViewLayerBit = 28;
inline constexpr int kLbViewLayerCount = 4;

// The Render View a camera tags itself with: group "libera_view_" + view.
auto groupName(const godot::String& view) -> godot::String;

// The layer bit of a non-Game Render View (allocated on first use); 0 for Game or when every bit is taken.
auto layerBit(const godot::String& view) -> std::uint32_t;

// #125: as layerBit, but silent when every bit is taken (a View Place refuses the tag with a message of its own).
auto tryLayerBit(const godot::String& view) -> std::uint32_t;

// #125 View Places (LiberaFxGodotViewPlace.h): a place's viewport and the camera in it. An effect in that viewport
// evaluates the place's view for this camera, whatever other cameras draw the view.
void addPlace(const godot::Viewport& viewport, const godot::String& view, const godot::Camera3D& camera);
void removePlace(std::uint64_t viewport);
auto isPlace(const godot::Viewport* viewport) -> bool;
// The camera of the place that context is in, when that place shows view; else null.
auto placeCamera(const godot::String& view, const godot::Node* context) -> godot::Camera3D*;

// Says once for each effect that a card does nothing in a place, when viewport is one. True when it is one.
auto warnInPlace(const godot::Viewport* viewport, const godot::Node& node, const char* card) -> bool;

// While one effect is drawn: the camera of the place it stands in (0: in none). Of all places it draws for that one alone, so
// ten places with one tag do not make ten copies of each of its cards.
constexpr std::uint64_t kLbNoEffect = ~0ull;
class ScopedPlaceCamera final {
public:
    explicit ScopedPlaceCamera(std::uint64_t camera);
    ~ScopedPlaceCamera();
    ScopedPlaceCamera(const ScopedPlaceCamera&) = delete;
    ScopedPlaceCamera& operator=(const ScopedPlaceCamera&) = delete;

private:
    std::uint64_t previous_;
};
auto currentPlaceCamera() -> std::uint64_t; // kLbNoEffect outside a scope

// The layers (of the views besides Game) a playing effect draws on; 0: it stopped. Effects of Game alone never call it.
void setPlaying(std::uint64_t effect, std::uint32_t layers);
void playingOn(std::uint32_t layer, std::vector<std::uint64_t>& effects);

// A player maps camera to view (set_camera_view): the camera draws it from now on.
void map(const godot::String& view, godot::Camera3D* camera);

// The camera a scope in view evaluates for (Render Graph view, ribbon facing, Camera bounds): Game = fallback; else a
// camera mapped to view, else the first of group "libera_view_<view>" in context's tree, else fallback. Every camera
// found gets the view's bit in its cull mask. A view no camera drew for 5 seconds is logged once.
auto cameraFor(const godot::String& view, const godot::Node* context, godot::Camera3D* fallback) -> godot::Camera3D*;

// For a draw that needs no camera of its own, as a fluid: every camera of the views behind these layer bits draws them, as cameraFor does for one
// view. Main thread, in every frame, because a camera may come later.
void reachCameras(std::uint32_t layers, const godot::Node* context);

// The camera of the effect that node belongs to (LiberaFxEffect::gameCamera), for what is made once for every camera: a light, a decal.
auto effectCamera(const godot::Node* node) -> godot::Camera3D*;

// #580: a Render Texture slot is drawn by a pass of each camera, which has no cull mask. The layers of views that camera was given
// (any thread; all of them for camera 0, a pass that several cameras share), and the cameras that were given layer (main thread).
auto layersOf(std::uint64_t camera) -> std::uint32_t;
auto camerasOf(std::uint32_t layer) -> std::vector<std::uint64_t>;

// The position Camera bounds follow for view (cameraFor's camera; without context the camera found last), else fallback.
auto viewPosition(const godot::String& view, const godot::Node* context, const godot::Vector3& fallback) -> godot::Vector3;

} // namespace liberafx::godot_adapter::render_views
