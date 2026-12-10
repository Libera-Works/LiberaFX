#pragma once

#include <godot_cpp/variant/dictionary.hpp>

#include <cstdint>
#include <string>

namespace liberafx::godot_adapter::render_targets {

// The Target a renderer sits under (docs/design/post-process.md §2.1). Every renderer entry of a package
// carries "target": {"kind": "framebuffer"} or {"kind": "renderTexture", "slot": "<name>"} (CPU particle
// entries, Ribbon draws, GPU renderer bindings and GPU topology draws); a missing target is the framebuffer.
// A Render Texture target may carry the renderer's slot blend override ("blend", #129) and its draw order within
// the target ("order", #130: lower draws first, ties keep the package order).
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
};

// Add 0, Max 1, Alpha 2, Multiply 3; -1 for any other name.
auto blendIndex(const std::string& name) -> std::int8_t;

// Reads a renderer entry's target; false when it is malformed or names a slot the project does not define
// (render_targets::slotDefined; post-process.md §2.1: an unknown slot is a load error).
auto read(const godot::Dictionary& renderer, Target& out) -> bool;

// Godot draws sprites (CPU, GPU, Direct Draw) with a Procedural Material or the default sprite material into
// render target slots with the RenderTargetSprite pass (LiberaFxGodotRenderTargetPass); every other renderer under
// a Render Texture target (models, ribbons, metaballs, Engine Material sprites: #132) draws through the slot's layer
// view (LiberaFxGodotRenderTargetLayers.h). None of them draws into the scene.

} // namespace liberafx::godot_adapter::render_targets
