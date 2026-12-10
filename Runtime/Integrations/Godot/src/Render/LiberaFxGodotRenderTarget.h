#pragma once

#include <godot_cpp/variant/dictionary.hpp>

#include <string>

namespace liberafx::godot_adapter::render_targets {

// The Target a renderer sits under (docs/design/post-process.md §2.1). Every renderer entry of a package
// carries "target": {"kind": "framebuffer"} or {"kind": "renderTexture", "slot": "<name>"} (CPU particle
// entries, Ribbon draws, GPU renderer bindings and GPU topology draws); a missing target is the framebuffer.
struct Target final {
    bool renderTexture = false;
    std::string slot;
};

// Reads a renderer entry's target; false when it is malformed.
auto read(const godot::Dictionary& renderer, Target& out) -> bool;

// Render targets are not implemented in Godot yet (post-process.md §5 R3). Until then a renderer under a
// Render Texture target is skipped: it is not drawn into the scene. skip is true for such a renderer, and
// each slot's notice prints once per package (beginPackage). Returns false when the target is malformed.
// R3 replaces this skip with drawing into the slot's texture.
auto skips(const godot::Dictionary& renderer, bool& skip) -> bool;

// Starts loading a package: the skip notices print again for its slots.
void beginPackage();

} // namespace liberafx::godot_adapter::render_targets
