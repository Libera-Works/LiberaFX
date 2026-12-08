// Fluid 3D volume drawing in Godot (docs/design/fluid-3d.md §5): LiberaFluid3DVolumeEffect, a
// CompositorEffect on the viewport camera, draws every visible volume after the transparent pass
// with the shader SDK module fluid-3d-volume (LiberaFluid3DVolumeShader.h): the domain box, each
// pixel of its far side marching the camera ray, premultiplied over the scene colour.
#pragma once
#include "liberafx/gpu/LbFluid3D.h"
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <map>
#include <memory>
#include <mutex>

namespace godot { class Viewport; }

namespace liberafx::godot_adapter::fluid3d {

// One volume as the effect draws it. The main thread updates the placement; the render thread reads.
struct VolumeDraw final {
    godot::RID published;
    liberafx::gpu::Fluid3DSettings settings{};
    void update(const godot::Transform3D& domainToWorld, bool visible)
    {
        std::lock_guard<std::mutex> lock(mutex);
        placement = domainToWorld;
        shown = visible;
    }
    auto read(godot::Transform3D& domainToWorld) -> bool
    {
        std::lock_guard<std::mutex> lock(mutex);
        domainToWorld = placement;
        return shown;
    }

private:
    std::mutex mutex;
    godot::Transform3D placement;
    bool shown = false;
};

void registerVolume(const std::shared_ptr<VolumeDraw>& volume);
void unregisterVolume(const std::shared_ptr<VolumeDraw>& volume);
// Adds a LiberaFluid3DVolumeEffect to the viewport's current camera once.
void ensureVolumeDrawing(godot::Viewport* viewport);
void registerVolumeClasses();

class LiberaFluid3DVolumeEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaFluid3DVolumeEffect, godot::CompositorEffect)
    godot::RID shader_, constants_;
    std::map<std::int64_t, godot::RID> pipelines_; // by framebuffer format
    godot::RID framebuffer_, target_;

protected:
    static void _bind_methods() {}

public:
    LiberaFluid3DVolumeEffect();
    ~LiberaFluid3DVolumeEffect() override;
    void _render_callback(int32_t type, godot::RenderData* data) override;
};

} // namespace liberafx::godot_adapter::fluid3d
