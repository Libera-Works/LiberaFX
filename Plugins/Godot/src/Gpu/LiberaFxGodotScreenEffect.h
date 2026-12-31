// LiberaScreenEffect (#526, docs/design/post-process.md §5.3): one module that changes the screen, as an entry of a Compositor. Its place in
// the list, and the callback type that every CompositorEffect has, say when it draws. Render thread, except the setters.
#pragma once
#include "LiberaFxGodotRadialBlur.h"

#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <atomic>
#include <cstdint>

namespace godot { class RenderSceneBuffersRD; }

namespace liberafx::godot_adapter {

class LiberaScreenEffect final : public godot::CompositorEffect
{
    GDCLASS(LiberaScreenEffect, godot::CompositorEffect)

public:
    LiberaScreenEffect();
    void set_module(int module);
    int get_module() const { return module_; }
    // The one camera whose Compositor this plugin made; 0: every camera that the Compositor draws.
    void setCamera(std::uint64_t camera) { camera_ = camera; }
    void _render_callback(int32_t type, godot::RenderData* data) override;
    // LiberaPostProcessEffect has drawn the buffers of this view; an invalid RID where nothing went into one.
    static void setBuffers(const godot::RenderSceneBuffersRD& buffers, const godot::RID& distortion, const radial_blur::Buffer& blur);

protected:
    static void _bind_methods();

private:
    std::atomic<int> module_{1};
    std::atomic<std::uint64_t> camera_{0};
    bool warned_ = false;
};

} // namespace liberafx::godot_adapter
