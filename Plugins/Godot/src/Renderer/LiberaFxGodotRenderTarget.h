#pragma once

#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <cstdint>
#include <string>

namespace liberafx::godot_adapter::render_targets {

// The Target a renderer sits under (docs/design/post-process.md §2.1): the framebuffer, or a Render Texture slot with
// the renderer's slot blend override (#129) and its draw order within the target (#130: lower draws first, ties keep
// the package order). Core reads it from the package (draw::Target); fromCore turns it into this.
struct Target final {
    bool renderTexture = false;
    std::string slot;
    // Blend index (Add, Max, Alpha, Multiply), or -1 for the slot's blend.
    std::int8_t blend = -1;
    std::int32_t order = 0;
    // Drawn through the slot's layer view (#132, LiberaFxGodotRenderTargetLayers.h): models, ribbons, metaballs and
    // Engine Material sprites render with Godot's own pipeline on the slot's visibility layer; sprites with a
    // Procedural or default material draw with the RenderTargetSprite pass (false).
    bool layer = false;
    // On such a layer, and the slot's blend (or the override) is Add: a material adds its RGBA as it is (surface::kLbSlot).
    bool adds = false;
};

// Add 0, Max 1, Alpha 2, Multiply 3; -1 for any other name.
auto blendIndex(const std::string& name) -> std::int8_t;

// A renderer's target as Core describes it (liberafx/engine/Renderer/LbDrawDescription.h, its GPU payload) in Godot's terms; layer:
// the renderer draws through the slot's layer view. False when it names a slot the project does not define (logged;
// post-process.md §2.1: an unknown slot is a load error).
auto fromCore(const draw::Target& in, bool layer, Target& out) -> bool;

// Godot draws sprites (CPU, GPU, Direct Draw) with a Procedural Material or the default sprite material into
// render target slots with the RenderTargetSprite pass (LiberaFxGodotRenderTargetPass); every other renderer under
// a Render Texture target (models, ribbons, metaballs, Engine Material sprites: #132) draws through the slot's layer
// view (LiberaFxGodotRenderTargetLayers.h). None of them draws into the scene.

} // namespace liberafx::godot_adapter::render_targets
