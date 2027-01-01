#pragma once

// #135 visibility skip (docs/design/sort-order.md §4). Libera does not cull; the engine does. The engine glue reports,
// once per frame and renderer card, whether the card's draw was rendered by any view last frame, and asks whether to
// build this frame's render data (Render Graph evaluation for drawing, instance writes, GPU uploads). The simulation
// never asks: it always runs.
//
// Rules (decided 2026-12-11):
// - A draw is skipped after kLbSkipAfterUnseenFrames consecutive frames the engine reports as not rendered. One unseen
//   frame (a camera cut, a frame where the draw was still being created) never skips.
// - A draw reported as rendered builds again in the same frame. Because the report is about the previous frame, a draw
//   that comes back into view shows last built data for one frame (data that may be several frames old); the next
//   frame is current. The engine object and its bounds stay registered while skipping, so the engine can still find
//   it visible.
// - While skipping, one frame in kLbRefreshSkippedFrames still builds (counted as built, state Unseen), so data and
//   bounds are at most that many frames old.
// - A draw that has never been reported builds (new draws are never skipped).
// - An answer counts for the next frame only. A draw that was not asked about in the frame before (its effect was hidden, paused or
//   culled) starts again as a new one, with counters of its own; the totals keep what it counted.
// - So nobody has to say that a draw is gone (an instance of a Spawnable Group that ended): it is forgotten.
// - With the tracker disabled (the per-card debug switch "Always build"), every call builds and nothing is counted as
//   skipped.

#include "liberafx/engine/Math/LbNameId.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::visibility {

inline constexpr std::uint32_t kLbSkipAfterUnseenFrames = 2;
// While skipping, every kLbRefreshSkippedFrames-th frame still builds ("thinned"), so the draw's bounds follow moving
// particles and the engine can find the draw visible again even when its bounds come from the built data.
inline constexpr std::uint32_t kLbRefreshSkippedFrames = 8;

// The state shown by debuggers per renderer card.
enum class DrawState : std::uint8_t {
    Drawn = 0,      // built this frame and seen (or not yet known)
    Unseen = 1,     // built this frame although not seen (within the grace frames)
    Skipped = 2,    // "skipped (not visible)": nothing built this frame
    Off = 3,        // "off (quality/LOD)": no view draws it at this tier and band (#236), nothing built this frame
};

struct DrawCounters {
    std::uint64_t built = 0;
    std::uint64_t skipped = 0;
    std::uint32_t unseenFrames = 0;
    DrawState state = DrawState::Drawn;
};

class LIBERA_RUNTIME_CORE_API DrawVisibilityTracker {
public:
    // One call per frame and draw, before building its render data. seenLastFrame is the engine's answer for the
    // previous frame. Returns true when the draw's render data must be built this frame.
    bool update(std::uint64_t draw, bool seenLastFrame);

    // #236 (docs/design/quality-lod.md §8.1.5): this frame no view draws the draw at its quality tier and LOD band, so
    // nothing is built (whatever the debug switch says). Counted as skipped with state Off; the unseen count restarts,
    // so the draw builds in the first frame a view draws it again.
    void markOff(std::uint64_t draw);

    // Before the draws of a frame. `frame` counts up by one from frame to frame, as the engine counts them; an adapter that asks once
    // in each simulation step counts its steps. The same number again is the same frame. enabled: the debug switch, false = always build.
    // An effect may ask in every third frame only (a component that ticks less often): a round of asking is what counts. After a break
    // more than twice as long as the one before (a pause), every draw starts as a new one.
    void beginFrame(std::uint64_t frame, bool enabled) noexcept;
    bool enabled() const noexcept { return enabled_; }

    // Counters of one draw (zeros when unknown or gone) and of all draws.
    DrawCounters counters(std::uint64_t draw) const;
    DrawCounters totals() const noexcept { return totals_; }
    std::uint32_t skippingDraws() const noexcept { return skipping_; } // in this frame
    std::size_t knownDraws() const noexcept { return draws_.size(); }

    void clear() noexcept;

private:
    struct Draw final {
        DrawCounters counters;
        std::uint64_t asked = 0; // the last round it was asked about in
    };
    auto isGone(const Draw& draw) const noexcept -> bool { return draw.asked != round_ && draw.asked + 1 != round_; }
    Draw& ask(std::uint64_t draw);
    void setState(Draw& draw, DrawState state) noexcept;

    std::unordered_map<std::uint64_t, Draw> draws_;
    DrawCounters totals_;
    std::uint64_t frame_ = 0, interval_ = 1; // of the last round, and how long after the one before it came
    std::uint64_t round_ = 0;
    std::size_t forgetAt_ = 16; // so many draws are known when those that are gone are looked for
    std::uint32_t skipping_ = 0;
    bool enabled_ = true;
};

// Stable 64-bit key for a draw from text (for example "<draw node id>/<card>"), FNV-1a.
constexpr std::uint64_t drawKey(const char* text, std::uint64_t seed = name_id_detail::kLbOffset) noexcept
{
    return text ? hashText(text, seed) : seed;
}

} // namespace liberafx::visibility
