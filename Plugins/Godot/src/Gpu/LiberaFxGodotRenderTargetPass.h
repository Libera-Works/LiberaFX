// Render targets in Godot (docs/design/post-process.md §1.2–§1.4, §2.1, #131): the render-thread half. Each
// LiberaPostProcessEffect owns one pass: per bound slot it draws into a texture of the view's own render buffers
// (RenderSceneBuffersRD.get_texture("LiberaFX", <slot>), #526) or into the game's own RenderingDevice texture, clears it to the slot's clear value, draws every sprite renderer submitted for the slot
// with the Shader SDK RenderTargetSprite pass (Procedural Materials through the imported pixel interpreter), with the
// slot's blend or each renderer's override and the depth test against the scene depth, in Sort Order. The texture of
// the slot whose consumer is builtin:distortion-composite then feeds the composite.
#pragma once

#include "LiberaFxGodotRenderTargetLayerPass.h"

#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace godot { class RenderingDevice; class RenderSceneBuffersRD; class RenderSceneData; }

namespace liberafx::godot_adapter::render_targets {

// The colour blend of a slot draw: Add 0, Max 1, Alpha 2, Multiply 3 (the slot's blend or the renderer's override).
auto slotBlendState(std::int8_t blend) -> godot::Ref<godot::RDPipelineColorBlendState>;

class RenderTargetPass final {
public:
    RenderTargetPass() = default;
    ~RenderTargetPass();
    RenderTargetPass(const RenderTargetPass&) = delete;
    auto operator=(const RenderTargetPass&) -> RenderTargetPass& = delete;

    // Render thread, after transparency. Draws every bound slot of this view (draws of `scenario`, 0 = any; layer
    // views of `camera`, 0 = the nearest camera transform) and returns the distortion composite's input with its
    // size, or an invalid RID when nothing drew into it.
    auto render(godot::RenderingDevice& rd, godot::RenderSceneBuffersRD& buffers, godot::RenderSceneData& scene,
        std::uint64_t scenario, std::uint64_t camera, godot::Vector2i& distortionSize) -> godot::RID;

private:
    struct SlotTexture final {
        godot::RID framebuffer;
        godot::RID target; // the texture the framebuffer was made for
        bool hasContent = false; // InUse: keeps its content; cleared when nothing draws
    };
    auto ensureShared(godot::RenderingDevice& rd) -> bool;
    auto pipeline(godot::RenderingDevice& rd, std::int8_t blend, std::int64_t framebufferFormat) -> godot::RID;
    auto buffer(godot::RenderingDevice& rd, std::vector<std::pair<godot::RID, std::uint32_t>>& pool, std::size_t index,
        std::uint32_t bytes, bool uniform) -> godot::RID;
    void release(godot::RenderingDevice& rd, SlotTexture& slot);

    godot::RID shader_, white_, linearSampler_, pointSampler_;
    bool failed_ = false;
    std::map<std::pair<std::int8_t, std::int64_t>, godot::RID> pipelines_;
    std::map<std::string, SlotTexture> slots_; // by slot, and by view where the texture is the view's
    // Per-draw buffers reused across frames (instances, custom, constants), grown as needed.
    std::vector<std::pair<godot::RID, std::uint32_t>> instanceBuffers_, customBuffers_, constantBuffers_;
    LayerComposite layers_; // #132: layer views composited into their slots
};

} // namespace liberafx::godot_adapter::render_targets
