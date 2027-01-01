// Scene Depth for GPU particles (docs/design/world-layers.md W7c) in Godot: one linear view-depth
// texture (R32F, Godot units, 0 where nothing was drawn) on the global RenderingDevice that programs
// read through their SceneDepth slot (ops 55/56). LiberaSceneDepthEffect (a CompositorEffect)
// linearizes the camera's depth after the opaque pass; particles read it on their next step.
#pragma once
#include "liberafx/Numbers.h"
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector4.hpp>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace godot { class Viewport; class RenderingDevice; }

namespace liberafx { class SpawnableHost; }

namespace liberafx::godot_adapter {

struct SceneDepthState final {
    godot::RID texture;
    int width = 0, height = 0;
    godot::Transform3D worldToView; // view x right, y up, z forward
    float p00 = 0, p11 = 0; // both negative: the view has no perspective (#627)
    std::uint64_t generation = 0; // bumps when the texture is replaced
    bool given = false;           // by a test, which needs no camera
    bool valid() const { return texture.is_valid() && p00 * p11 > 0 && width > 0; }
};
SceneDepthState& kLbSceneDepth();
// Extension uninitialize (main thread), after every player: frees the depth texture, which outlives the cameras (#385).
void releaseSceneDepth();

// #175 CPU scene-depth collision: while an effect of the shared world collides with the scene depth, the capture
// effect also writes a small copy (every step-th texel, at most kLbCpuSceneDepthSide a side) and reads it back
// asynchronously; the shared world hands the newest one to Core. Camera: row-major, column vectors (Right, Up,
// Forward, Position) in Godot world coordinates, Forward = the camera's -Z.
inline constexpr int kLbCpuSceneDepthSide = LIBERA_CPU_SCENE_DEPTH_SIDE;
struct CpuSceneDepthImage final {
    std::vector<float> depth;
    int width = 0, height = 0;
    double camera[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double p00 = 0, p11 = 0;
};
void setCpuSceneDepthWanted(bool wanted);
// Main thread: the newest finished copy, once.
bool consumeCpuSceneDepth(CpuSceneDepthImage& out);

// The rows of a texture slot that shows the picture, from Core; draw: the simulation in effect space. False, and zeros: there is no depth, and
// nothing collides.
bool sceneDepthRows(const SpawnableHost& host, const float draw[16], float rows[16]);
// Tests: a linear depth image (row 0 at the top) seen by a view, or none any more (width 0).
bool setSceneDepthForTest(const godot::PackedFloat32Array& depth, int width, int height, const godot::Transform3D& worldToView,
                          float p00, float p11);
// The viewport's current camera gives the depth, through a LiberaSceneDepthEffect.
void ensureSceneDepthCapture(godot::Viewport* viewport);
void registerSceneDepthClasses();

class LiberaSceneDepthEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaSceneDepthEffect, godot::CompositorEffect)
    godot::RID shader_, pipeline_, sampler_;
    void recordCpuCopy(godot::RenderingDevice& rd, const godot::RID& depth, godot::Vector2i size, const float transform[4],
        const godot::Transform3D& camera, float p00, float p11);
protected:
    static void _bind_methods();
public:
    // texture_get_data_async callback: the small copy's texels.
    void _libera_cpu_depth(const godot::PackedByteArray& texels);
    LiberaSceneDepthEffect();
    ~LiberaSceneDepthEffect() override;
    void _render_callback(int32_t type, godot::RenderData* data) override;
};

}
