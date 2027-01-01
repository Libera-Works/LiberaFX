// Fluid 3D volume drawing in Godot (docs/design/fluid-3d.md §5): LiberaFluid3DVolumeEffect, a
// CompositorEffect on the viewport camera, draws every visible volume: water before the transparent things (#470), smoke and fire after them,
// with the shader SDK module fluid-3d-volume (LiberaFluid3DVolumeShader.h): the domain box, each
// pixel of its far side marching the camera ray, premultiplied over the scene colour. The ray march
// samples two half4 3D textures (§5.1), named by the volume's VolumeSource.
#pragma once
#include "liberafx/engine/Fields/LbFluid3D.h"
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <array>
#include <map>
#include <memory>
#include <mutex>

namespace godot { class Viewport; }

namespace liberafx::godot_adapter::fluid3d {

// What the ray march samples (docs/design/fluid-3d.md §5.1): two RenderingDevice 3D textures, W x H x D texels
// over the domain box. Fields: rgb velocity (effect axes, m/s), a density. Heat: r temperature, g smoke,
// b water fraction. Simulation: the textures the bridge's Copy kernel refills from Published every step.
// Asset: an engine Texture3D with the same layout (RenderingServer::texture_get_rd_texture); an empty heat
// samples a black stand-in. The asset path has no node yet; the import issue sets it.
struct VolumeSource final {
    enum class Kind : std::uint8_t { Simulation, Asset };
    Kind kind = Kind::Simulation;
    godot::RID fields, heat;
    godot::RID light; // The light grid (docs/design/fluid-3d-light.md); empty: not lit, drawn by fluid-3d-volume.
    // Texels along x, y, z (the simulation grid for Simulation).
    std::uint32_t width = 0, height = 0, depth = 0;
};

// The world and the visibility layers that a volume is in. Only a camera of this world whose cull mask has one of the layers draws it.
struct VolumeSight final {
    std::uint64_t scenario = 0; // RID id; 0: in no world
    std::uint32_t layers = 0;
};

// One volume as the effect draws it. The main thread updates the placement; the render thread reads.
struct VolumeDraw final {
    VolumeSource source;
    liberafx::gpu::Fluid3DSettings settings{};
    using Lit = std::array<std::array<float, 4>, 5>; // Fluid3DLightPlan::draw
    void update(const godot::Transform3D& domainToWorld, bool visible, const VolumeSight& where, const Lit& light = {})
    {
        std::lock_guard<std::mutex> lock(mutex);
        lit = light;
        placement = domainToWorld;
        shown = visible;
        sight = where;
    }
    auto seenBy(std::uint64_t scenario, std::uint32_t cullMask) -> bool
    {
        std::lock_guard<std::mutex> lock(mutex);
        return shown && scenario != 0 && sight.scenario == scenario && (sight.layers & cullMask) != 0;
    }
    auto read(godot::Transform3D& domainToWorld, Lit& light) -> bool
    {
        std::lock_guard<std::mutex> lock(mutex);
        light = lit;
        domainToWorld = placement;
        return shown;
    }

private:
    std::mutex mutex;
    godot::Transform3D placement;
    Lit lit{};
    VolumeSight sight;
    bool shown = false;
};

void registerVolume(const std::shared_ptr<VolumeDraw>& volume);
void unregisterVolume(const std::shared_ptr<VolumeDraw>& volume);
void registerVolumeClasses();

class LiberaFluid3DVolumeEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaFluid3DVolumeEffect, godot::CompositorEffect)
    // One draw program and its pipelines by framebuffer format: fluid-3d-volume, and fluid-3d-volume-lit once a lit fluid is seen.
    struct Program final {
        godot::RID shader;
        std::map<std::int64_t, godot::RID> pipelines;
    };
    Program plain_[2], lit_[2], extent_; // [1] reads a multisampled depth
    godot::RID constants_, extentConstants_, sampler_, nearest_, blackVolume_;
    godot::RID framebuffer_, target_, extentFramebuffer_, extentTarget_;

protected:
    static void _bind_methods() {}

public:
    LiberaFluid3DVolumeEffect();
    // The effect that draws the water, before the transparent things; the other one draws smoke and fire after them.
    void drawWater();
    ~LiberaFluid3DVolumeEffect() override;
    void _render_callback(int32_t type, godot::RenderData* data) override;
};

} // namespace liberafx::godot_adapter::fluid3d
