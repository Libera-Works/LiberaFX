#include "liberafx/engine/Renderer/LbDrawVisibility.h"

#include <algorithm>

namespace liberafx::visibility {

void DrawVisibilityTracker::beginFrame(std::uint64_t frame, bool enabled) noexcept
{
    enabled_ = enabled;
    if (frame == frame_) return;
    const auto interval = frame - frame_;
    const auto rested = round_ != 0 && interval / 2 > interval_;
    round_ += rested ? 2 : 1; // two: what was asked in the last round is gone too
    interval_ = round_ == 1 ? 1 : interval;
    frame_ = frame;
    skipping_ = 0;
}

void DrawVisibilityTracker::clear() noexcept
{
    draws_.clear();
    totals_ = {};
    skipping_ = 0;
}

DrawVisibilityTracker::Draw& DrawVisibilityTracker::ask(std::uint64_t draw)
{
    auto found = draws_.find(draw);
    if (found == draws_.end())
    {
        // Looked for when the number of draws has doubled: a draw costs the same however many there were before it.
        if (draws_.size() >= forgetAt_)
        {
            for (auto item = draws_.begin(); item != draws_.end();) item = isGone(item->second) ? draws_.erase(item) : std::next(item);
            forgetAt_ = std::max<std::size_t>(16, draws_.size() * 2);
        }
        found = draws_.try_emplace(draw).first;
    }
    else if (isGone(found->second)) found->second = {};
    auto& entry = found->second;
    if (entry.asked == round_ && entry.counters.state == DrawState::Skipped) --skipping_; // asked again in this frame
    entry.asked = round_;
    return entry;
}

void DrawVisibilityTracker::setState(Draw& draw, DrawState state) noexcept
{
    draw.counters.state = state;
    if (state == DrawState::Skipped) ++skipping_;
}

bool DrawVisibilityTracker::update(std::uint64_t draw, bool seenLastFrame)
{
    auto& entry = ask(draw);
    auto& counters = entry.counters;
    if (seenLastFrame) counters.unseenFrames = 0;
    else if (counters.unseenFrames < UINT32_MAX) ++counters.unseenFrames;
    // Unseen frames past the grace: skip, except one refresh build every kLbRefreshSkippedFrames frames.
    const auto pastGrace = counters.unseenFrames >= kLbSkipAfterUnseenFrames;
    const auto refresh = pastGrace && (counters.unseenFrames - kLbSkipAfterUnseenFrames + 1) % kLbRefreshSkippedFrames == 0;
    const auto skip = enabled_ && pastGrace && !refresh;
    if (skip)
    {
        ++counters.skipped;
        ++totals_.skipped;
        setState(entry, DrawState::Skipped);
        return false;
    }
    ++counters.built;
    ++totals_.built;
    setState(entry, counters.unseenFrames == 0 ? DrawState::Drawn : DrawState::Unseen);
    return true;
}

void DrawVisibilityTracker::markOff(std::uint64_t draw)
{
    auto& entry = ask(draw);
    entry.counters.unseenFrames = 0;
    ++entry.counters.skipped;
    ++totals_.skipped;
    setState(entry, DrawState::Off);
}

DrawCounters DrawVisibilityTracker::counters(std::uint64_t draw) const
{
    const auto found = draws_.find(draw);
    return found == draws_.end() || isGone(found->second) ? DrawCounters{} : found->second.counters;
}

} // namespace liberafx::visibility
