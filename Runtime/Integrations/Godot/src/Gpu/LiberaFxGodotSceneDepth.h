// Scene Depth for GPU particles (docs/design/world-layers.md W7c) in Godot: one linear view-depth
// texture (R32F, Godot units, 0 where nothing was drawn) on the global RenderingDevice that programs
// read through their SceneDepth slot (ops 55/56). LiberaSceneDepthEffect (a CompositorEffect)
// linearizes the camera's depth after the opaque pass; particles read it on their next step.
#pragma once
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector4.hpp>
#include <array>
#include <cstdint>

namespace godot { class Viewport; }

namespace liberafx::godot_adapter {

struct SceneDepthState final {
    godot::RID texture;
    int width = 0, height = 0;
    godot::Transform3D worldToView; // view x right, y up, z forward
    float p00 = 0, p11 = 0;
    std::uint64_t generation = 0; // bumps when the texture is replaced
    bool supplied = false;        // a capture effect or a test supplies the depth
    bool valid() const { return texture.is_valid() && p00 > 0 && p11 > 0 && width > 0; }
};
SceneDepthState& kLbSceneDepth();

// The four mapping rows of a SceneDepth slot: simulation space to view rows, then (P00, P11,
// depth scale, 1 / width). All zero (nothing collides) without depth.
// #144 stage 5: simulationToWorld is relative to the instance origin; originHost (host coordinates, double) is added
// in double where the view's own translation cancels it, so the rows stay precise far from the world origin.
bool sceneDepthMapping(const godot::Transform3D& simulationToWorld, const std::array<double, 3>& originHost,
    std::array<godot::Vector4, 4>& rows);
// Tests: a linear depth image (row 0 at the top) seen by a view.
bool setSceneDepthForTest(const godot::PackedFloat32Array& depth, int width, int height, const godot::Transform3D& worldToView,
                          float p00, float p11);
// Without a source, adds a LiberaSceneDepthEffect to the viewport's current camera.
void ensureSceneDepthCapture(godot::Viewport* viewport);
void registerSceneDepthClasses();

class LiberaSceneDepthEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaSceneDepthEffect, godot::CompositorEffect)
    godot::RID shader_, pipeline_, sampler_;
protected:
    static void _bind_methods() {}
public:
    LiberaSceneDepthEffect();
    ~LiberaSceneDepthEffect() override;
    void _render_callback(int32_t type, godot::RenderData* data) override;
};

}
