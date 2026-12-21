// Render target layers in Godot (#132, docs/design/post-process.md §5 R4): the render-thread half of the layer views.
// Models, ribbons, metaballs and Engine Material sprites under a Render Texture target render with Godot's own
// pipeline and their own materials into a layer view per camera and slot (LiberaFxGodotRenderTargetLayers.h): a
// RenderingServer viewport with the main camera's view, whose camera sees only the slot's visibility layer.
//   - LiberaRenderTargetLayerEffect (on the layer camera's compositor) writes the main view's depth of the last
//     frame into the layer's depth buffer before the opaque and the transparent passes (the slot's depth test: a
//     layer fragment behind the scene fails Godot's own depth test), and copies the layer's colour (linear,
//     before tone mapping) into a texture after the transparent pass.
//   - LayerComposite (used by RenderTargetPass in the main view) copies the main view's depth for the layer views
//     and composites a layer texture into its slot with the slot's blend or the renderers' override, at the first
//     layer renderer's place in the slot's order. Texels the layer did not touch (all zero) are left alone.
// Textures are found by the main camera's instance id, else by the nearest camera transform (an effect on a shared
// World3D compositor does not know its camera). Engine glue shaders (copies and a full-view blend) are GLSL here.
#pragma once

#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <cstdint>
#include <map>
#include <string>

namespace godot { class RenderingDevice; }

namespace liberafx::godot_adapter::render_targets {

// The layer colour of `slot` for the main view (camera id, else nearest transform); invalid when none was captured.
auto layerTexture(std::uint64_t camera, const godot::Transform3D& transform, const std::string& slot, godot::Vector2i& size) -> godot::RID;

class LayerComposite final {
public:
    LayerComposite() = default;
    ~LayerComposite();
    LayerComposite(const LayerComposite&) = delete;
    auto operator=(const LayerComposite&) -> LayerComposite& = delete;

    // Main view: copies its scene depth (device z) for the layer views of the next frame.
    void publishDepth(godot::RenderingDevice& rd, const godot::RID& kLbSceneDepth, godot::Vector2i size, std::uint64_t camera,
        const godot::Transform3D& transform);
    // A full-view draw of `layer` into a slot framebuffer of `slotSize`: its uniform set (freed by the caller after the
    // draw list), pipeline and push constants. False when it cannot be drawn.
    struct Draw final { godot::RID set, pipeline; godot::PackedByteArray push; };
    auto prepare(godot::RenderingDevice& rd, std::int64_t framebufferFormat, std::int8_t blend, const godot::RID& layer,
        godot::Vector2i slotSize, Draw& out) -> bool;

private:
    auto ensure(godot::RenderingDevice& rd) -> bool;
    godot::RID compositeShader_, copyShader_, copyPipeline_, sampler_, depth_;
    godot::Vector2i depthSize_;
    bool failed_ = false;
    std::map<std::pair<std::int8_t, std::int64_t>, godot::RID> pipelines_;
};

} // namespace liberafx::godot_adapter::render_targets

namespace liberafx::godot_adapter {

// On a layer view's camera: mode 0 writes the main view's depth into the layer's depth buffer (registered twice:
// before the opaque and before the transparent pass), mode 1 captures the layer's colour after the transparent pass.
class LiberaRenderTargetLayerEffect final : public godot::CompositorEffect {
    GDCLASS(LiberaRenderTargetLayerEffect, godot::CompositorEffect)
protected:
    static void _bind_methods() {}
public:
    LiberaRenderTargetLayerEffect() = default;
    ~LiberaRenderTargetLayerEffect() override;
    void configure(std::int32_t callback, std::uint64_t camera, const std::string& slot, bool capture);
    void _render_callback(int32_t type, godot::RenderData* data) override;

private:
    auto ensure(godot::RenderingDevice& rd) -> bool;
    std::uint64_t camera_ = 0;
    std::string slot_;
    bool capture_ = false, failed_ = false;
    godot::RID shader_, pipeline_, sampler_, texture_, framebuffer_, framebufferTarget_;
    std::int64_t framebufferFormat_ = -1;
    godot::Vector2i size_;
};

} // namespace liberafx::godot_adapter
