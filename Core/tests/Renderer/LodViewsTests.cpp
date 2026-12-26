// #571 which draws of an effect a view draws now (LbLodViews.h): the state of every view, once for the three engines.
#include "liberafx/engine/Renderer/LbLodViews.h"
#include "../TestCheck.h"

#include <cstdio>
#include <limits>

using namespace liberafx::levels;

namespace {

// Bands of 20 and 60 m at tiers 1 to 4, 20 and 40 m at tier 0. Entry 0: near only (band 0). 1: everywhere. 2: never at tier 0. 3: off at
// Feature Level 1.
auto table() -> DrawLevels
{
    auto levels = DrawLevels{};
    levels.present = true;
    for (auto& bands : levels.bands) bands = {20, 60};
    levels.bands[0] = {20, 40};
    levels.entries.resize(4);
    for (auto& tier : levels.entries[0].tiers) tier = {false, 1};
    levels.entries[2].tiers[0] = {false, 0};
    levels.entries[3].offAt = 1;
    return levels;
}

auto at(double metres, std::uint64_t frame, double seconds = 0) -> LodViews::Look { return {metres, 1, frame, seconds, false}; }

void viewsKeepTheirOwnBand(const DrawLevels& levels)
{
    auto views = LodViews{};
    LIBERAFX_CHECK(views.look(7, levels, 2, 1, at(5, 1)) == 0 && views.look(7, levels, 2, 2, at(30, 1)) == 1);
    LIBERAFX_CHECK(views.look(7, levels, 2, 1, at(21, 2)) == 0 && views.look(7, levels, 2, 2, at(19, 2)) == 1); // hysteresis
    LIBERAFX_CHECK(views.size() == 2 && views.state(7, 2).band == 1 && views.state(7, 3).band == kLbNoPreviousBand);
    views.endFrame(2 + kLbForgetViewFrames);
    LIBERAFX_CHECK(views.size() == 2);
    views.endFrame(3 + kLbForgetViewFrames);
    LIBERAFX_CHECK(views.size() == 0 && views.look(7, levels, 2, 1, at(21, 100)) == 1); // forgotten: no hysteresis
    views.forget(7);
    LIBERAFX_CHECK(views.size() == 0);
}

// Another table of bands begins without hysteresis, also when it has as many bands as the old one (Unity compared only the number).
void anotherTableBeginsAnew(const DrawLevels& levels)
{
    auto views = LodViews{};
    LIBERAFX_CHECK(views.look(1, levels, 2, 1, at(43, 1)) == 1);
    LIBERAFX_CHECK(views.look(1, levels, 0, 1, at(43, 2)) == kLbBeyondBands); // with the old state it would stay in band 1 up to 44 m
    auto draw = LodDraw{1, &levels, 0, 0};
    draw.fades = true;
    LIBERAFX_CHECK(views.sees(draw, 1).direction == 0); // and no window runs
}

// Distances are metres, whatever the engine's unit is (Unity compared its own).
void distancesAreMetres(const DrawLevels& levels)
{
    auto views = LodViews{};
    LIBERAFX_CHECK(views.look(1, levels, 2, 1, {500, 100, 1, 0, false}) == 0);
    LIBERAFX_CHECK(views.look(1, levels, 2, 2, {3000, 100, 1, 0, false}) == 1);
    LIBERAFX_CHECK(views.look(1, levels, 2, 3, {0.5, 0.01, 1, 0, false}) == 1);
    LIBERAFX_CHECK(views.look(1, levels, 2, 4, {std::numeric_limits<double>::quiet_NaN(), 1, 1, 0, false}) == 0);
}

void whatAViewSees(const DrawLevels& levels)
{
    auto views = LodViews{};
    const auto close = LodDraw{1, &levels, 0, 2};
    const auto never = LodDraw{1, &levels, 2, 0};
    LIBERAFX_CHECK(reach(close) == LodReach::ByDistance && reach(never) == LodReach::Never && reach(LodDraw{1, &levels, 2, 1}) == LodReach::Always);
    LIBERAFX_CHECK(reach(LodDraw{1, &levels, 1, 2}) == LodReach::Always && reach(LodDraw{1, &levels, kLbNoLevels, 2}) == LodReach::Always);
    LIBERAFX_CHECK(reach(LodDraw{1, nullptr, 0, 2}) == LodReach::Always);
    LIBERAFX_CHECK(reach(LodDraw{1, &levels, 3, 2, 1}) == LodReach::Never && reach(LodDraw{1, &levels, 3, 2, 3}) == LodReach::Always);
    LIBERAFX_CHECK(reach(LodDraw{1, &levels, 3, 2, kLbNoFeatureLevel}) == LodReach::Always);
    // Nobody has looked yet: drawn, except what no distance draws.
    LIBERAFX_CHECK(views.sees(close, 1).drawn && views.seen(close, 1) && !views.seen(never, 1) && !views.sees(never, 1).drawn);
    views.look(1, levels, 2, 1, at(5, 1));
    views.look(1, levels, 2, 2, at(30, 1));
    LIBERAFX_CHECK(views.sees(close, 1).drawn && !views.sees(close, 2).drawn && views.seen(close, 1));
    // The near view stops looking: its last look counts for two frames.
    for (auto frame = 2u; frame <= 4; ++frame)
    {
        views.look(1, levels, 2, 2, at(30, frame));
        LIBERAFX_CHECK(views.seen(close, frame) == (frame < 4));
    }
}

// quality-lod.md §8.2: a draw that reads LOD Fade draws through the window, the others switch at once; time is the engine's clock.
void theWindow(const DrawLevels& levels)
{
    auto views = LodViews{};
    const auto plain = LodDraw{1, &levels, 0, 2};
    auto fading = plain;
    fading.fades = true;
    views.look(1, levels, 2, 1, at(5, 1, 10));
    views.look(1, levels, 2, 2, at(5, 1, 10));
    LIBERAFX_CHECK(views.sees(fading, 1).fade == 1 && views.groups(fading, 1).count() == 1);
    views.look(1, levels, 2, 1, at(30, 2, 10.5));
    views.look(1, levels, 2, 2, at(5, 2, 10.5));
    LIBERAFX_CHECK(!views.sees(plain, 1).drawn && views.sees(fading, 1).drawn && views.sees(fading, 1).direction == -1);
    views.look(1, levels, 2, 1, at(30, 3, 10.75));
    views.look(1, levels, 2, 1, at(30, 3, 10.75)); // the same clock again: no time passes
    LIBERAFX_CHECK(views.sees(fading, 1).fade == 0.5);
    // Two views, two values: two sets of render data; the plain draw needs one, for the view that still draws it.
    const auto groups = views.groups(fading, 2);
    LIBERAFX_CHECK(groups.count() == 2 && groups.variantOf(1) != groups.variantOf(2) && views.groups(plain, 2).views().size() == 1);
    LIBERAFX_CHECK(views.groups(fading, 3).views().size() == 1); // only the looks since that frame
    views.look(1, levels, 2, 1, at(30, 4, 11.5));
    LIBERAFX_CHECK(!views.sees(fading, 1).drawn && views.groups(fading, 2).count() == 1);
}

void onceInAFrameAndThePreview(const DrawLevels& levels)
{
    auto views = LodViews{};
    auto look = LodViews::Look{5, 1, 1, 0, true};
    LIBERAFX_CHECK(views.look(1, levels, 2, 1, look) == 0);
    look.distance = 30;
    LIBERAFX_CHECK(views.look(1, levels, 2, 1, look) == 0); // decided for this frame
    views.decideAgain();
    LIBERAFX_CHECK(views.look(1, levels, 2, 1, look) == 1);
    views.setPreviewDistance(100);
    LIBERAFX_CHECK(views.previewDistance() == 100 && views.look(1, levels, 2, 1, look) == kLbBeyondBands);
    const auto close = LodDraw{1, &levels, 0, 2};
    LIBERAFX_CHECK(!views.seen(close, 1));
    views.setPreviewDistance(-1);
    LIBERAFX_CHECK(views.seen(close, 1) && !views.seen(close, 1 + kLbLodRecentFrames + 1)); // built until the view has decided again
    look.distance = 5;
    LIBERAFX_CHECK(views.previewDistance() < 0 && views.look(1, levels, 2, 1, look) == 0);
    views.setPreviewDistance(std::numeric_limits<double>::infinity());
    LIBERAFX_CHECK(views.previewDistance() < 0);
}

} // namespace

int main()
{
    const auto levels = table();
    viewsKeepTheirOwnBand(levels);
    anotherTableBeginsAnew(levels);
    distancesAreMetres(levels);
    whatAViewSees(levels);
    theWindow(levels);
    onceInAFrameAndThePreview(levels);
    std::printf("LOD views: ok\n");
    return 0;
}
