// #265 draw batching (docs/design/draw-batching.md): CPU sprites drawn through the GPU sprite chain (#151 fix 2b) by
// players of one shared effect world share one RenderingServer instance, one MultiMesh and one GPU sprite chain per
// batch key: same chain (Render Graph program, sort, sprite timeline, parts), material (shader and parameter values),
// coordinate basis (the effect-to-instance 3x3), projection, draw order (#130), Render View and camera (#303). Each member keeps its
// own view and draw rows, origin, Draw scale, quality tier and LOD Fade as segment data (gpu_detail::appendSegment),
// and its own box for the #135 skip. The shared world collects the members its completions update and builds every
// batch once after them (flush). Godot's Compatibility renderer has no RenderingDevice: its sprites stay on the CPU
// path and never batch.
#pragma once

#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotGpuCpuSprites.h"

#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace liberafx::godot_adapter::cpu_sprite_batches {

// One CPU sprite draw of one player's scope in a batch. Held by the draw's renderable (released with it); the
// registry keeps weak references. Main thread.
struct Member final {
    ~Member();
    const void* world = nullptr; // the shared world it was submitted to
    std::uint64_t owner = 0;     // the renderer that drew it (statistics)
    godot::RID scenario;
    std::shared_ptr<gpu_detail::CpuSpriteGpu> sprites;
    godot::Ref<godot::ShaderMaterial> material;
    bool sharedMaterial = false; // #300: it takes nothing per draw, so the batch draws with it as it is
    std::shared_ptr<const gpu_detail::CpuSpriteGpuFrame> frame;
    // The member's own instance origin (host, the sort anchor) and its effect-to-instance translation (the basis: frame->instanceRows).
    godot::Vector3 anchor;
    std::array<double, 3> translation{};
    // How far the sprites reach past the position box (estimate, before the batch measures it; negative = unknown).
    double reachEstimate = -1;
    // Package bounds (Fixed): the resolved box in the member's instance space.
    bool fixedBox = false;
    godot::AABB box;
    // The camera the member was evaluated for (host), for the far-to-near order.
    godot::Vector3 camera;
    draw_order::Key sort;
    // #303: a draw split per camera (#285) joins with one member per camera: that camera's layer bit (in the key: a batch
    // holds one camera's copies and shows to it only); 0 = every camera.
    std::uint32_t cameraMask = 0;
    double unitsPerMetre = 1;
    int tier = -1;
    // A Procedural Material (its particle values travel with its frame, CpuSpriteGpuFrame::values) and the extra
    // custom floats.
    bool procedural = false;
    godot::PackedByteArray extras;
    std::uint32_t extraCount = 0;
    std::uint64_t serial = 0;
    // Shown: false while the budget hides the player (#233) or no camera's band draws it (#236); then not drawn.
    bool visible = true;
    // Shown: false while its scope is hidden, outside the tree or exiting (synchronizeCpuScope).
    bool shown = true;
    // In: it drew itself this frame (enrolled only: a flush counts it but no batch draws it).
    bool drew = false;
    // Out (flush): its key had no other member at the last flush (or it is new): it draws itself next frame.
    bool alone = true;
    // Out (flush): drawn by a batch at the last flush, and the box it was drawn with (member's instance space).
    bool drawn = false;
    godot::AABB drawnBox;
    bool drawnBoxKnown = false;
};

// Whether draws completed now join batches: batching is on (project setting libera_fx/render/batch_draws, test hook)
// and a shared world is completing its players (Collect).
auto collecting() -> bool;
void setEnabled(bool enabled);
auto enabled() -> bool;
// batching false (one effect in the world: nothing to batch with): nothing joins, and only a batch whose members left
// is rebuilt (dropped) at the end.
struct Collect final {
    Collect(const void* world, bool batching);
    ~Collect();
    Collect(const Collect&) = delete;
    auto operator=(const Collect&) -> Collect& = delete;
    const void* world;
    bool batching;
};
// #617: whether a draw of this GPU program is in the world that is collecting, now or at its last flush: then a new one most likely shares a
// batch and joins at once, without buffers, uniform sets and a material of its own. When it does not (another view, another value of the
// material), a batch of one draws it for one frame. Main thread.
auto company(const void* program) -> bool;
// Whether a draw of this GPU program was made before, and remembers it while the program lives. Main thread.
auto known(const std::shared_ptr<const liberafx::draw::CpuSpriteGpuProgram>& program) -> bool;
// Registers or refreshes member for the current collection. Main thread.
void submit(const std::shared_ptr<Member>& member);
// Marks member's batch to rebuild (its visibility changed outside a collection). Main thread.
void touch(Member& member);
// Builds every batch of world whose members changed and drops the batches nobody joins. Main thread.
void flush(const void* world);
// Whether a member of world left or changed since the last flush (flush then even without completions).
auto dirty(const void* world) -> bool;
// Frees every batch of world (the shared world leaves the tree).
void release(const void* world);
// Statistics (the 67f43d77b rule): the batches whose resources owner holds (each counted once, by one member's
// renderer): draws, instance capacity and the bytes their last frames uploaded.
struct OwnedStats final {
    std::uint64_t draws = 0, instances = 0, bytes = 0;
};
auto ownedStats(std::uint64_t owner) -> OwnedStats;
// Tests: the batches of world that drew at the last flush, and their members.
void stats(const void* world, std::int64_t& batches, std::int64_t& members);
// Tests: each live member of world's key parts (chain, material, other), the material parameters that differ from the
// first member's, and whether a batch drew it.
auto describe(const void* world) -> godot::Array;

} // namespace liberafx::godot_adapter::cpu_sprite_batches
