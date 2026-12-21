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
// - With the tracker disabled (the per-card debug switch "Always build"), every call builds and nothing is counted as
//   skipped.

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

    // Global switch (debug): false = always build. Counters keep their values.
    void setEnabled(bool enabled) noexcept { enabled_ = enabled; }
    bool enabled() const noexcept { return enabled_; }

    // Counters of one draw (zeros when unknown) and of all draws.
    DrawCounters counters(std::uint64_t draw) const;
    DrawCounters totals() const noexcept { return totals_; }
    std::uint32_t skippingDraws() const noexcept;

    void forget(std::uint64_t draw) { draws_.erase(draw); }
    void clear() noexcept { draws_.clear(); totals_ = {}; }

private:
    std::unordered_map<std::uint64_t, DrawCounters> draws_;
    DrawCounters totals_;
    bool enabled_ = true;
};

// Stable 64-bit key for a draw from text (for example "<draw node id>/<card>"), FNV-1a.
constexpr std::uint64_t drawKey(const char* text, std::uint64_t seed = 14695981039346656037ull) noexcept
{
    auto hash = seed;
    for (; text && *text; ++text) hash = (hash ^ static_cast<unsigned char>(*text)) * 1099511628211ull;
    return hash;
}

} // namespace liberafx::visibility
