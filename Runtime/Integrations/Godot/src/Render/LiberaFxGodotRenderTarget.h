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
};

// Add 0, Max 1, Alpha 2, Multiply 3; -1 for any other name.
auto blendIndex(const std::string& name) -> std::int8_t;

// Reads a renderer entry's target; false when it is malformed or names a slot the project does not define
// (render_targets::slotDefined; post-process.md §2.1: an unknown slot is a load error).
auto read(const godot::Dictionary& renderer, Target& out) -> bool;

// Godot draws sprites (CPU, GPU, Direct Draw) with a Procedural Material or the default sprite material into
// render target slots (LiberaFxGodotRenderTargetPass). Other renderers under a Render Texture target (models,
// ribbons, metaballs, Engine Material sprites: #132) are skipped and never drawn into the scene. skip is true for
// such a renderer; the notice naming `renderer` and the slot prints once per package (beginPackage). Returns
// false when the target is malformed.
auto skips(const godot::Dictionary& entry, const char* renderer, bool& skip) -> bool;

// The notice of a skipped renderer under `slot` (once per renderer kind and slot per package).
void noticeSkipped(const char* renderer, const std::string& slot);

// Starts loading a package: the skip notices print again for its slots.
void beginPackage();

} // namespace liberafx::godot_adapter::render_targets
