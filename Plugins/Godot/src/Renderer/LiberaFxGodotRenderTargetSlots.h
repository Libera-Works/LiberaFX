// Render targets at runtime in Godot (docs/design/post-process.md §1.3, §2.1, #112, #131): the project's slot
// definitions, the game's slot bindings (LiberaRenderTargets) and the draw registry. Players submit each sprite
// renderer's draw on the main thread (one entry per renderer, replaced every frame); the CompositorEffect
// (LiberaPostProcessEffect, LiberaFxGodotRenderTargetPass) reads a snapshot on the render thread, draws every bound
// slot of its view after transparency and hands the module Distortion its input. Everything here is guarded by
// one mutex.
#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "liberafx/renderer/Procedural.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace liberafx::godot_adapter::render_targets {

using Format = liberafx::draw::SlotFormat;

// An exported game has the slots of its project.lfxsettings in a file of that name and this behind it. liberafx_export_plugin.gd has it too.
inline constexpr auto kLbSlotBlockExtension = ".slots";

// A slot of the project (project.lfxsettings, or the game's set_slot_definitions), as Core reads it (#574).
using SlotDefinition = liberafx::draw::TargetSlot;

// How a bound slot is drawn: its definition, and the game's format and resolution scale of the per-view texture,
// or the game's own RenderingDevice texture (drawn at that texture's size).
struct SlotPass final {
    SlotDefinition definition;
    Format format = Format::RG16F;
    float scale = 1.0f;
    godot::RID texture;
};

// A sprite renderer's material for a render target draw: a Procedural Material program (count > 0) evaluated by the
// pixel interpreter, or none (count 0: the instance colour). RenderingServer texture RIDs, resolved to
// RenderingDevice textures on the render thread.
struct MaterialBinding final {
    godot::RID program;
    std::array<godot::RID, LIBERA_PIXEL_MAX_TEXTURES> textures;
    std::uint32_t pictures = 0; // #647: a bit for each of them that is a picture of the project, which has sRGB values
    godot::RID extra, values;
    std::int32_t result = 0;
    std::uint32_t count = 0, extraCount = 0, extraWidth = 0;
    float time = 0, emission = 1;
    float surface = -2; // procedural_adapter::surfaceValue: blended
};

// One sprite renderer's draw into a slot, as of the last game frame (immutable once submitted).
struct Sprites final {
    std::string slot;
    std::int8_t blend = -1; // the renderer's override (#129), or -1 for the slot's blend
    std::int32_t order = 0; // #130: lower draws first within the slot; ties keep the submission order (key)
    std::uint64_t key = 0;
    std::uint64_t scenario = 0; // the World3D scenario the renderer plays in (0: any)
    std::uint32_t viewLayer = 0; // #580: only cameras that draw this layer of a Render View (0: Game, every camera)
    // CPU and Direct Draw sprites: 16 floats per instance (three host affine rows of the unit quad relative to
    // origin, then the colour) and customStride float4 per instance (channels 4-19).
    std::vector<float> instances;
    std::vector<float> custom;
    std::array<double, 3> origin{};
    // GPU sprites: the instance and channel buffers the sprite instance kernel writes (RenderingDevice RIDs).
    godot::RID gpuInstances, gpuCustom;
    std::uint32_t count = 0;
    std::uint32_t customStride = 4;
    // Particles per composition part: instance i reads the particle values of i % particlesPerPart (0: i).
    std::uint32_t particlesPerPart = 0;
    MaterialBinding material;
    // #132: the renderers drawn through the slot's layer view (models, ribbons, metaballs, Engine Material sprites).
    // The first such entry of a slot composites the view's layer texture once, with its blend, at its order.
    bool layer = false;
};

// Whether the project defines a slot of this name (case-sensitive, as the editor's names).
auto slotDefined(const std::string& name) -> bool;
// Another number whenever the definitions are others.
auto slotRevision() -> std::uint64_t;
// The slot's index in the project's list (its layer bit, #132), or -1; its definition when defined.
auto slotIndex(const std::string& name) -> int;
auto slotDefinition(const std::string& name, SlotDefinition& out) -> bool;

// #132, main thread: a renderer drawn through the slot's layer view. It counts as drawing into the slot (In Use,
// what reads it) while the layer manager marks it active (its node is in the tree and visible).
auto addLayer(const std::string& slot, std::int8_t blend, std::int32_t order) -> std::uint64_t;
void setLayerState(std::uint64_t key, bool active, std::uint64_t scenario);
void removeLayer(std::uint64_t key);

// Main thread: a renderer's entry in the registry; destroying the handle removes its draw.
class Handle final {
public:
    Handle(std::string slot, std::int8_t blend, std::int32_t order);
    ~Handle();
    Handle(const Handle&) = delete;
    auto operator=(const Handle&) -> Handle& = delete;

    // This frame's draw (its slot, blend override, order, key and the view of ensureView are set here).
    void submit(Sprites&& sprites);
    // Puts the slot pass (LiberaPostProcessEffect) on the compositor of the camera that draws `node`, or of those that draw its
    // Render View, once per camera.
    void ensureView(godot::Node& node, const godot::String& view);
    // Draws nothing until the next submit.
    void clear();

private:
    std::string slot_;
    std::int8_t blend_ = -1;
    std::int32_t order_ = 0;
    std::uint64_t key_ = 0;
    std::vector<std::uint64_t> cameras_;
    std::uint32_t viewLayer_ = 0;
    bool submitted_ = false;
};

// Render thread: the bound slots and, per slot, the draws for a scenario (0: every draw) that camera draws (its Render Views;
// 0: a pass of several cameras, every draw), ordered by (order, key).
struct Frame final {
    std::vector<SlotPass> slots;
    std::vector<std::vector<std::shared_ptr<const Sprites>>> sprites; // per slot
};
auto snapshot(std::uint64_t scenario, std::uint64_t camera) -> Frame;

// #526: something draws into a bound slot that the module Distortion reads, in this scenario. Any thread.
auto drawsDistortion(std::uint64_t scenario) -> bool;

// Unbound slots any submitted draw uses (the debugger's list).
auto unboundSlotsInUse() -> std::vector<std::string>;

void registerClasses();

} // namespace liberafx::godot_adapter::render_targets

namespace liberafx::godot_adapter {

// The game's slot API (static methods; docs/site/render-targets.md "Slots in Godot").
class LiberaRenderTargets final : public godot::Object {
    GDCLASS(LiberaRenderTargets, godot::Object)
protected:
    static void _bind_methods();
public:
    static godot::PackedStringArray get_slot_names();
    // #589 (docs/design/slot-list-binary.md): the block that convert_slot_definitions or LiberaFxConverter slots made, of this version.
    static bool set_slot_definitions(const godot::PackedByteArray& block);
    static void reset_slot_definitions(); // back to the project's own list
    // For tools: a project.lfxsettings, a RenderTargets.json or an array of slots. Empty: they are not valid.
    static godot::PackedByteArray convert_slot_definitions(const godot::String& json);
    static void set_auto_create_default_slots(bool enabled);
    static bool get_auto_create_default_slots();
    static bool register_render_target_format(const godot::String& slot, int format, double resolution_scale);
    static bool register_render_target(const godot::String& slot, const godot::RID& texture);
    static void unregister_render_target(const godot::String& slot);
    static bool is_render_target_bound(const godot::String& slot);
    static godot::PackedStringArray get_unbound_slots_in_use();
};

} // namespace liberafx::godot_adapter
