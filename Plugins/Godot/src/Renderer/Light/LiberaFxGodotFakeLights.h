// #150 stage 2 (docs/design/light-renderer.md sections 7.2, 7.4 and 7.6): the fake lights of the Light Renderer in Godot. Every
// card gives its lights to one list per process (main thread); LiberaFakeLightEffect, a CompositorEffect before translucent
// objects, adds up those of its camera in a target of 1/n of the picture and puts the sum onto the picture once.
// Forward+ and Mobile only. Without a light for its camera the effect does nothing, and after a while it frees its targets.
#pragma once

#include "liberafx/engine/Renderer/LbLights.h"

#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace godot { class Camera3D; class Node3D; }

namespace liberafx::godot_adapter::fake_lights {

struct Shown final {
    std::uint64_t camera = 0; // ObjectID of the Camera3D
    godot::Transform3D transform;
};

// The Render Graph output rows of a GPU Light Renderer on the rendering device; no buffer: there are none.
struct GpuRows final {
    godot::RID outputs;
    std::uint32_t capacity = 0, stride = 0;
    std::array<std::uint32_t, 4> slots{}; // position, color, brightness, radius
    godot::Transform3D toWorld;
};

// The fake lights of one card in one instance. The card owns it; the list of the process only looks at it.
struct Set final {
    std::mutex mutex;
    std::vector<Shown> cameras; // empty: nothing is seen
    std::vector<draw::Light> lights;
    GpuRows rows; // a GPU Light Renderer's, instead of lights
    float unitsPerMetre = 1;
};

// Why the project's renderer cannot draw them for the cameras that draw now (Compatibility, and Mobile with MSAA); null: it can.
auto unsupported() -> const char*;
auto create() -> std::shared_ptr<Set>;
// The cameras of node's world that draw the card (instanceKey, viewLayer: LiberaFxGodotLodViews.h) get these lights this frame.
void show(Set& set, const godot::Node3D& node, std::uint64_t instanceKey, std::uint32_t viewLayer, const std::vector<draw::Light>& lights,
    double unitsPerMetre);
// The same for the rows of a GPU card, for the cameras whose view its box (in the world's axes, holds what the lights reach) touches.
void show(Set& set, const godot::Node3D& node, std::uint64_t instanceKey, std::uint32_t viewLayer, const GpuRows& rows,
    const godot::AABB& box, double unitsPerMetre);
void hide(Set& set);

// The wanted size of the sum for the whole game (LiberaFxQuality.set_fake_light_resolution): 0 automatic, else a ratio. A value
// that is negative or not finite changes nothing. The first read takes the project setting.
inline constexpr auto kLbResolutionSetting = "libera_fx/quality/fake_light_resolution";
void setResolution(double resolution);
auto resolution() -> double;
// The size that the last picture of the camera used: 1, 1/2, 1/3 or 1/4; 0 when no fake light was drawn for it.
auto usedResolution(std::uint64_t camera) -> double;

// Render thread. The lights of a camera, by its id, or for 0 (a compositor that several cameras share) by its place: 2 x 4
// floats each, camera space with z forward (LiberaFakeLight, resource Lights).
struct CameraList final {
    std::vector<float> rows;
    struct Gpu final {
        GpuRows rows;                       // toWorld: to the camera instead, z backward
        float unitsPerMetre = 1;
    };
    std::vector<Gpu> gpu;
    float unitsPerMetre = 1;
    bool limit = false; // lights were left out

    auto empty() const -> bool { return rows.empty() && gpu.empty(); }
};
void collect(std::uint64_t camera, const godot::Transform3D& transform, CameraList& out);
void used(std::uint64_t camera, const godot::Transform3D& transform, std::uint32_t step); // step 0: nothing drawn

void registerClasses();

struct Pass; // LiberaFxGodotFakeLightPass.cpp

class LiberaFakeLightEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaFakeLightEffect, godot::CompositorEffect)

public:
    LiberaFakeLightEffect();
    ~LiberaFakeLightEffect() override;
    void _render_callback(int32_t type, godot::RenderData* data) override;
    void setCamera(std::uint64_t camera) { camera_ = camera; }
    auto camera() const -> std::uint64_t { return camera_; }
    // What the engine must keep for the pass (its normals, the resolved picture): only while there are lights. Main thread.
    void need(bool wanted);

protected:
    static void _bind_methods();

private:
    std::uint64_t camera_ = 0;
    std::unique_ptr<Pass> pass_;
};

} // namespace liberafx::godot_adapter::fake_lights
