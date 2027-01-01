// #135 visibility skip bookkeeping (docs/design/sort-order.md §4).
#include "liberafx/engine/Renderer/LbDrawVisibility.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>

using liberafx::visibility::DrawState;
using liberafx::visibility::DrawVisibilityTracker;
using liberafx::visibility::kLbSkipAfterUnseenFrames;

namespace {
// A draw that was not asked about for some frames starts as a new one does: what was known about it before is no answer about now.
void gapTest()
{
    for (const auto gap : {1u, 2u, 7u, 100u})
        for (const auto wasOff : {false, true})
        {
            constexpr auto kLbBack = 1ull, kLbOther = 2ull; // the other draw goes on meanwhile, or the whole effect rests
            for (const auto othersGoOn : {false, true})
            {
                if (!othersGoOn && gap < 7) continue; // as an effect that asks less often: slowTest
                auto tracker = DrawVisibilityTracker{};
                auto frame = std::uint64_t{100};
                for (auto i = 0; i < 6; ++i)
                {
                    tracker.beginFrame(++frame, true);
                    LIBERAFX_CHECK(tracker.update(kLbBack, false) == (i == 0));
                    (void)tracker.update(kLbOther, false);
                }
                LIBERAFX_CHECK(tracker.skippingDraws() == 2);
                if (wasOff) { tracker.beginFrame(++frame, true); tracker.markOff(kLbBack); (void)tracker.update(kLbOther, false); }
                for (auto i = 0u; i < gap; ++i)
                {
                    ++frame;
                    if (!othersGoOn) continue;
                    tracker.beginFrame(frame, true);
                    (void)tracker.update(kLbOther, false);
                }
                auto fresh = DrawVisibilityTracker{};
                for (const auto seen : {false, false, false, true, false, false})
                {
                    tracker.beginFrame(++frame, true);
                    fresh.beginFrame(frame, true);
                    LIBERAFX_CHECK(tracker.update(kLbBack, seen) == fresh.update(kLbBack, seen));
                    const auto a = tracker.counters(kLbBack), b = fresh.counters(kLbBack);
                    LIBERAFX_CHECK(a.built == b.built && a.skipped == b.skipped && a.unseenFrames == b.unseenFrames && a.state == b.state);
                }
            }
        }
}

// An effect that is not updated in every frame (a component that ticks less often, by a time that is no whole number of frames): what nobody
// sees is skipped as in an effect that asks in every frame.
void slowTest()
{
    for (const auto& steps : {std::array<std::uint64_t, 3>{2, 2, 2}, {3, 3, 3}, {6, 7, 6}, {1, 2, 1}, {60, 60, 60}})
    {
        auto slow = DrawVisibilityTracker{}, each = DrawVisibilityTracker{};
        auto frame = std::uint64_t{1000};
        slow.beginFrame(frame, true); // plays in every frame first, then it is far away
        for (auto i = 0; i < 3; ++i) { slow.beginFrame(++frame, true); (void)slow.update(1, true); }
        // The first long step may count as a rest, as nobody knows yet that it stays so.
        for (auto i = 0u; i < 2; ++i) { slow.beginFrame(frame += steps[i], true); (void)slow.update(1, true); }
        for (auto i = 0u; i < 40; ++i)
        {
            slow.beginFrame(frame += steps[i % 3], true);
            each.beginFrame(i, true);
            const auto seen = i == 0 || (i > 20 && i < 24);
            LIBERAFX_CHECK(slow.update(1, seen) == each.update(1, seen));
        }
        LIBERAFX_CHECK(each.counters(1).skipped > 20);
    }
}

// An effect that plays for long: 40 draws stay, and in each frame a new instance draws for three frames and is gone. What is gone is
// forgotten, what stays keeps its counts, and the totals keep everything.
void longPlayTest()
{
    auto tracker = DrawVisibilityTracker{};
    constexpr auto kLbFrames = 5000u, kLbStaying = 40u;
    auto most = std::size_t{};
    for (auto frame = 0u; frame < kLbFrames; ++frame)
    {
        tracker.beginFrame(frame, true);
        auto skipping = 0u;
        for (auto stays = 0u; stays < kLbStaying; ++stays) skipping += tracker.update(stays, stays % 2 == 0) ? 0u : 1u;
        for (auto age = 0u; age < 3 && age <= frame; ++age) skipping += tracker.update(1000 + frame - age, false) ? 0u : 1u;
        LIBERAFX_CHECK(tracker.skippingDraws() == skipping);
        most = std::max(most, tracker.knownDraws());
    }
    LIBERAFX_CHECK(most <= 3 * (kLbStaying + 3));
    for (auto stays = 0u; stays < kLbStaying; ++stays)
        LIBERAFX_CHECK(tracker.counters(stays).built + tracker.counters(stays).skipped == kLbFrames);
    LIBERAFX_CHECK(tracker.counters(1000).built == 0);
    LIBERAFX_CHECK(tracker.totals().built + tracker.totals().skipped == std::uint64_t{kLbFrames} * (kLbStaying + 3) - 3);
}
}

int main()
{
    static_assert(kLbSkipAfterUnseenFrames == 2);
    static_assert(liberafx::visibility::drawKey("a") != liberafx::visibility::drawKey("b"));
    auto tracker = DrawVisibilityTracker{};
    constexpr auto draw = liberafx::visibility::drawKey("draw/Sprite");
    constexpr auto other = liberafx::visibility::drawKey("draw/Model");

    // Unknown draws read zeros; a first unseen report builds (grace frame 1).
    LIBERAFX_CHECK(tracker.counters(draw).built == 0 && tracker.counters(draw).skipped == 0);
    LIBERAFX_CHECK(tracker.update(draw, true));
    LIBERAFX_CHECK(tracker.counters(draw).state == DrawState::Drawn);
    LIBERAFX_CHECK(tracker.update(draw, false));
    LIBERAFX_CHECK(tracker.counters(draw).state == DrawState::Unseen && tracker.counters(draw).unseenFrames == 1);

    // Second consecutive unseen frame and later ones skip and are counted.
    for (auto frame = 0; frame < 5; ++frame) LIBERAFX_CHECK(!tracker.update(draw, false));
    auto counters = tracker.counters(draw);
    LIBERAFX_CHECK(counters.built == 2 && counters.skipped == 5 && counters.unseenFrames == 6);
    LIBERAFX_CHECK(counters.state == DrawState::Skipped);
    LIBERAFX_CHECK(tracker.skippingDraws() == 1);

    // Other draws are independent.
    LIBERAFX_CHECK(tracker.update(other, true) && tracker.update(other, true));
    LIBERAFX_CHECK(tracker.counters(other).skipped == 0);

    // Seen again: builds in the same frame (immediate resume) and the unseen count resets.
    LIBERAFX_CHECK(tracker.update(draw, true));
    counters = tracker.counters(draw);
    LIBERAFX_CHECK(counters.built == 3 && counters.skipped == 5 && counters.unseenFrames == 0 && counters.state == DrawState::Drawn);
    LIBERAFX_CHECK(tracker.skippingDraws() == 0);

    // A single unseen frame between seen frames never skips.
    for (auto frame = 0; frame < 10; ++frame) LIBERAFX_CHECK(tracker.update(draw, frame % 2 == 0));
    LIBERAFX_CHECK(tracker.counters(draw).skipped == 5);

    // Debug switch off: always build, nothing counted as skipped; back on: skips at once (frames stayed unseen).
    tracker.beginFrame(0, false);
    for (auto frame = 0; frame < 4; ++frame) LIBERAFX_CHECK(tracker.update(draw, false));
    LIBERAFX_CHECK(tracker.counters(draw).skipped == 5 && tracker.counters(draw).state == DrawState::Unseen);
    tracker.beginFrame(0, true);
    LIBERAFX_CHECK(!tracker.update(draw, false));
    LIBERAFX_CHECK(tracker.counters(draw).skipped == 6);

    const auto totals = tracker.totals();
    LIBERAFX_CHECK(totals.skipped == 6 && totals.built == tracker.counters(draw).built + tracker.counters(other).built);

    // Clear drops everything: the draw is a new one.
    tracker.clear();
    LIBERAFX_CHECK(tracker.counters(draw).built == 0);
    LIBERAFX_CHECK(tracker.update(draw, false));

    // Thinning: while skipping, one refresh build every kLbRefreshSkippedFrames frames (unseen frames 9, 17, ...).
    tracker.clear();
    for (auto frame = 1; frame <= 20; ++frame)
        LIBERAFX_CHECK(tracker.update(draw, false) == (frame == 1 || frame == 9 || frame == 17));
    LIBERAFX_CHECK(tracker.counters(draw).built == 3 && tracker.counters(draw).skipped == 17);
    // #236: off (quality/LOD) skips whatever the switch says, is its own state and restarts the unseen count, so the
    // draw builds in the first frame a view draws it again.
    tracker.clear();
    for (auto frame = 0; frame < 3; ++frame) (void)tracker.update(draw, false);
    tracker.beginFrame(0, false);
    tracker.markOff(draw);
    tracker.beginFrame(0, true);
    counters = tracker.counters(draw);
    LIBERAFX_CHECK(counters.state == DrawState::Off && counters.unseenFrames == 0 && counters.skipped == 3);
    LIBERAFX_CHECK(tracker.skippingDraws() == 0);
    LIBERAFX_CHECK(tracker.update(draw, false) && tracker.counters(draw).state == DrawState::Unseen);
    tracker.clear();
    LIBERAFX_CHECK(tracker.totals().built == 0 && tracker.skippingDraws() == 0);

    gapTest();
    slowTest();
    longPlayTest();
    return 0;
}
