#pragma once
// #141 Tune while playing on Godot (docs/design/live-game-sessions.md, "Asset overrides"). Debug builds only (the editor
// and debug export templates; OS::is_debug_build): release export templates always play the asset's own package.
//   - playedPackage: the package a NEW host plays for an asset's bytes. That is the asset's own package or the one
//     the editor transferred for the asset (Core's process-wide registry, keyed by the identity inside the package).
//     Hold the result while reading its bytes. Hosts already made keep theirs, so a transfer never touches them.
//   - gameHasAsset: the Live Game endpoint's missing-asset check, resolved as Godot's renderers resolve identities.
//   - LiberaAssetOverrideMarker: the "override active" line on screen and a print on every change.
#include "liberafx/engine/Host/LbAssetOverrides.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace liberafx::godot_adapter {

class LiberaEffectPlayer;

struct PlayedPackage final {
    const std::uint8_t* bytes = nullptr;
    std::size_t count = 0;
    std::shared_ptr<const host::AssetOverride> assetOverride; // set while a transferred package is played
};

// The asset's own bytes (own must outlive the result) or, in debug builds, the transferred package for the asset.
auto playedPackage(const godot::PackedByteArray& own) -> PlayedPackage;

// Whether the game can resolve an engine asset a transferred package names, in the renderer's order: the endpoint's
// resource bindings, the bindings of any LiberaEffectPlayer in the scene, then a res:// resource of the kind.
// Main thread.
auto gameHasAsset(host::EngineAssetKind kind, std::string_view identity, const godot::Dictionary& endpointBindings,
    godot::Node* sceneNode) -> bool;

// Binds the res:// resources a transferred package names that the player does not bind yet (the importer's
// auto-resolution for the asset's own package). Main thread, before the player creates its renderers.
void bindTransferredResources(LiberaEffectPlayer& player, const PlayedPackage& played);

// The "override active" marker: one node under the scene root (created on first use, debug builds only).
class LiberaAssetOverrideMarker final : public godot::Node {
    GDCLASS(LiberaAssetOverrideMarker, godot::Node)

public:
    // Adds the marker under the tree's root once. No-op in release builds.
    static void ensure(godot::Node& anyNodeInTree);
    void _ready() override;
    void _process(double delta) override;

protected:
    static void _bind_methods() {}

private:
    void refresh();
    std::uint64_t revision_ = 0;
    std::uint64_t labelId_ = 0;
};

void registerAssetOverrideClasses();

} // namespace liberafx::godot_adapter
