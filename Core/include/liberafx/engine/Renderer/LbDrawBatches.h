#pragma once

// #574 step 8 (docs/design/shared-plugin-code.md §2.3, draw-batching.md): which draws of many effects are drawn as one, and in
// which order. One answer for every engine: the engine says what each draw is, and builds and draws the batches it is told.
//
// - Draws share a batch when everything that one draw has only once is equal: the chain, the material and its values, the view, the
//   draw order, the basis and the projection.
// - A batch holds draws within 1 km of its first draw, so that a position relative to it keeps its precision in 32 bits (#144).
//   Farther ones begin another batch.
// - Far to near from the camera of the first draw, by each draw's own anchor, as engines order separate draws; draws that are
//   equally far stay in the order of their serials. A draw's particles stay together.
// - A batch keeps its number, and with it the engine's primitive, mesh and material, also when the value of a material changes in
//   every frame: it goes over to a batch of the same shape (#300). A batch of one and a batch of several never go over into each other,
//   because an engine may make them differently. One that nobody uses is hidden and waits for kLbSpareRuns, while its owner draws.
//
// Not thread safe. It holds numbers of the engine and never looks at what they stand for.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::draw_batches {

inline constexpr double kLbBatchReachMetres = 1000;
// How often group() runs before a batch that nobody uses is given up: about two seconds.
inline constexpr std::uint32_t kLbSpareRuns = 120;
inline constexpr std::size_t kLbMaxMembers = std::size_t{1} << 20;

// One draw that shows something in this frame. Positions are the engine's, in its world and units.
//
// chain, material, view and shape: equal numbers MEAN equal things, and draws with equal ones are drawn as one. Give the number of an
// interned thing, or a hash of 64 bits over everything that counts, if the engine accepts that two things in some 10^19 are mixed up.
// Core compares its own hash of 64 bits over all of them.
//
// Values that are no numbers do no harm to the other draws. An origin: the draw is alone. An anchor or a camera: it is drawn last. A
// box: it has none. unitsPerMetre that is not above 0: 1.
struct Member final {
    std::uint64_t draw = 0;     // the draw; the same number in every frame
    std::uint64_t serial = 0;   // rises when anything about the draw changed; no two draws have the same
    // Everything a batch has once and that is not below: the Render Graph's program, sort and sprite values, the mesh, the
    // material's shader, the scene and the layer.
    std::uint64_t chain = 0;
    std::uint64_t material = 0; // the values of the material; read only where needsMaterial() asks for it
    std::uint64_t view = 0;     // the Render View and the camera that see it; 0: all
    // What the engine's own objects for a batch are made of: a batch that was made for this shape can draw it, whatever its
    // material's values are. 0: nothing beyond what two draws of a batch share anyway.
    std::uint64_t shape = 0;
    std::uint64_t owner = 0;    // the effect that holds those objects; 0: nobody
    std::int32_t order = 0, group = 0, priority = 0;
    std::uint32_t variant = 0;  // any other bits that have to be equal
    bool drew = false;          // it drew itself in this frame already: it counts, and joins in the next (Options::loneDrawsItself)
    bool boxed = false;         // boxMin and boxMax are known
    float basis[9]{1, 0, 0, 0, 1, 0, 0, 0, 1}; // effect space to world, row after row
    float projection[4]{};
    double unitsPerMetre = 1;
    double origin[3]{};         // of the effect
    double anchor[3]{};         // the point it is sorted by
    double camera[3]{};
    double boxMin[3]{}, boxMax[3]{}; // around the particles' positions
};

struct Options final {
    // A draw that has no other to share with draws itself, from the next frame on; else it is a batch of one. Until all engines have
    // been measured both ways (#574): then one of the two is the rule.
    bool loneDrawsItself = false;
};

struct Batch final {
    std::uint64_t id = 0;       // the engine's objects belong to this number; never used twice
    std::uint32_t first = 0;    // in order() and offsets()
    std::uint32_t count = 0;
    bool changed = true;        // false: the same draws with the same serials as when it was last built
    bool boxed = false;         // every draw of it is
    double anchor[3]{};         // the mean of its draws'
    double boxMin[3]{}, boxMax[3]{};
};

class LIBERA_RUNTIME_CORE_API DrawBatches final {
public:
    DrawBatches();
    ~DrawBatches();
    DrawBatches(const DrawBatches&) = delete;
    auto operator=(const DrawBatches&) -> DrawBatches& = delete;

    // Marks the draws that agree with another one in everything but the material: only their material has to be read, which can be
    // slow in an engine. Returns how many. needed: count bytes, 0 or 1.
    auto needsMaterial(const Member* members, std::size_t count, std::uint8_t* needed) -> std::size_t;
    // A draw begins, and the engine lets a draw without a partner draw itself: whether it leaves its first picture to a batch already, so
    // that nothing of its own has to be made. What counts is draws, not effects: an instance of the same effect is a partner as good as
    // another effect. Yes when group() saw a draw of this chain the last time, or another one has begun since. From then on lone() says it.
    auto joinsAtOnce(std::uint64_t chain) -> bool;
    // The batches of this frame. What it returned before is gone. Without members it gives up every batch. False, and nothing has
    // happened: more than kLbMaxMembers.
    auto group(const Member* members, std::size_t count, const Options& options) -> bool;

    [[nodiscard]] auto batches() const noexcept -> const std::vector<Batch>&;
    // The places in `members`, batch after batch, in the order in which they are drawn.
    [[nodiscard]] auto order() const noexcept -> const std::vector<std::uint32_t>&;
    // Beside order(): from the first draw's origin to this draw's, in effect space, three each.
    [[nodiscard]] auto offsets() const noexcept -> const std::vector<double>&;
    // By place in `members`: 1 when it had no other to share with.
    [[nodiscard]] auto lone() const noexcept -> const std::vector<std::uint8_t>&;
    // The batches whose objects are to be destroyed, and those to hide, because they wait for the next use.
    [[nodiscard]] auto released() const noexcept -> const std::vector<std::uint64_t>&;
    [[nodiscard]] auto hidden() const noexcept -> const std::vector<std::uint64_t>&;

    // The engine could not build this batch and has destroyed what it had. The next group() gives its draws a new one.
    void failed(std::uint64_t batch) noexcept;
    // Forgets everything; the engine destroys its objects.
    void clear() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace liberafx::draw_batches
