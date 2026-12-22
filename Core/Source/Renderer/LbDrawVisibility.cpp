#include "liberafx/engine/Renderer/LbDrawVisibility.h"

namespace liberafx::visibility {

bool DrawVisibilityTracker::update(std::uint64_t draw, bool seenLastFrame)
{
    auto& entry = draws_[draw];
    if (seenLastFrame) entry.unseenFrames = 0;
    else if (entry.unseenFrames < UINT32_MAX) ++entry.unseenFrames;
    // Unseen frames past the grace: skip, except one refresh build every kLbRefreshSkippedFrames frames.
    const auto pastGrace = entry.unseenFrames >= kLbSkipAfterUnseenFrames;
    const auto refresh = pastGrace && (entry.unseenFrames - kLbSkipAfterUnseenFrames + 1) % kLbRefreshSkippedFrames == 0;
    const auto skip = enabled_ && pastGrace && !refresh;
    if (skip)
    {
        ++entry.skipped;
        ++totals_.skipped;
        entry.state = DrawState::Skipped;
        return false;
    }
    ++entry.built;
    ++totals_.built;
    entry.state = entry.unseenFrames == 0 ? DrawState::Drawn : DrawState::Unseen;
    return true;
}

void DrawVisibilityTracker::markOff(std::uint64_t draw)
{
    auto& entry = draws_[draw];
    entry.unseenFrames = 0;
    ++entry.skipped;
    ++totals_.skipped;
    entry.state = DrawState::Off;
}

DrawCounters DrawVisibilityTracker::counters(std::uint64_t draw) const
{
    const auto found = draws_.find(draw);
    return found == draws_.end() ? DrawCounters{} : found->second;
}

std::uint32_t DrawVisibilityTracker::skippingDraws() const noexcept
{
    auto count = std::uint32_t{0};
    for (const auto& [key, entry] : draws_)
        if (entry.state == DrawState::Skipped) ++count;
    return count;
}

} // namespace liberafx::visibility
