// #146/#185 quality and LOD of draws (docs/design/quality-lod.md §3, §4): parsing, band selection with hysteresis,
// membership per tier, per-view state and the C ABI.
#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbDrawLevels.h"
#include "liberafx/LbInteropDrawDescription.h"
#include "liberafx/detail/LbJson.h"
#include "TestCheck.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace liberafx;
using namespace liberafx::levels;

static auto parseText(const std::string& text, DrawLevels& out, std::string& message) -> Result
{
    auto value = json::Value{};
    if (!json::parse(text, value)) return Result::InvalidBinary;
    return parse(value["drawLevels"], out, message);
}

static Id makeId(std::uint8_t last)
{
    auto id = Id{};
    id[15] = last;
    return id;
}

int main()
{
    static_assert(kLbMaxLodBands == 64);
    // Absent: everything draws everywhere.
    auto levels = DrawLevels{};
    auto message = std::string{};
    LIBERAFX_CHECK(parseText("{}", levels, message) == Result::Ok && !levels.present);
    LIBERAFX_CHECK(enabled(levels, makeId(1), 0, kLbBeyondBands) && !limited(levels, makeId(1), 0));

    // A: not listed (all). B: High only. C: High, band ~20 m only. D: never.
    const auto text = std::string{R"({"drawLevels":{"hysteresis":0.1,"tiers":[[],[],[20,60],[],[]],"draws":[
        {"nodeId":"00000000-0000-0000-0000-000000000002","tiers":[false,false,true,true,true]},
        {"nodeId":"00000000-0000-0000-0000-000000000003","tiers":[false,false,[0],true,true]},
        {"nodeId":"00000000-0000-0000-0000-000000000004","tiers":[null,null,null,null,null]}]}})"};
    LIBERAFX_CHECK(parseText(text, levels, message) == Result::Ok && levels.present && levels.draws.size() == 3);
    const auto a = makeId(1), b = makeId(2), c = makeId(3), d = makeId(4);
    const auto& high = levels.bands[2];
    const auto near = bandFor(high.data(), high.size(), 5, kLbNoPreviousBand, 0.1);
    const auto middle = bandFor(high.data(), high.size(), 30, kLbNoPreviousBand, 0.1);
    const auto far = bandFor(high.data(), high.size(), 100, kLbNoPreviousBand, 0.1);
    LIBERAFX_CHECK(near == 0 && middle == 1 && far == kLbBeyondBands);
    LIBERAFX_CHECK(enabled(levels, a, 2, near) && enabled(levels, b, 2, near) && enabled(levels, c, 2, near));
    LIBERAFX_CHECK(enabled(levels, a, 2, middle) && enabled(levels, b, 2, middle) && !enabled(levels, c, 2, middle));
    LIBERAFX_CHECK(enabled(levels, a, 0, near) && !enabled(levels, b, 0, near) && !enabled(levels, c, 0, near));
    LIBERAFX_CHECK(!enabled(levels, d, 4, near) && limited(levels, c, 2) && !limited(levels, b, 2) && limited(levels, b, 0));
    LIBERAFX_CHECK(enabled(levels, b, 9, near)); // a tier past 4 reads as 4

    // Hysteresis around 20 m (h = 0.1: farther at 22, nearer below 18).
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 21, 0, 0.1) == 0);
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 22, 0, 0.1) == 1);
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 19, 1, 0.1) == 1);
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 17.9, 1, 0.1) == 0);
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 59, kLbBeyondBands, 0.1) == kLbBeyondBands);
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 50, kLbBeyondBands, 0.1) == 1);
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), 200, 0, 0.1) == kLbBeyondBands); // jumps several bands
    LIBERAFX_CHECK(bandFor(high.data(), high.size(), -3, kLbNoPreviousBand, 0.1) == 0);
    LIBERAFX_CHECK(bandFor(nullptr, 0, 5, kLbNoPreviousBand, 0.1) == kLbBeyondBands);

    // Per view: two views at different distances keep their own band and hysteresis.
    auto tracker = ViewBandTracker{};
    LIBERAFX_CHECK(tracker.band(7, 1, high, 5, 0.1, 1) == 0 && tracker.band(7, 2, high, 30, 0.1, 1) == 1);
    LIBERAFX_CHECK(tracker.band(7, 1, high, 21, 0.1, 2) == 0 && tracker.band(7, 2, high, 19, 0.1, 2) == 1);
    LIBERAFX_CHECK(tracker.size() == 2);
    tracker.endFrame(2 + kLbForgetViewFrames + 1);
    LIBERAFX_CHECK(tracker.size() == 0);
    LIBERAFX_CHECK(tracker.band(7, 1, high, 21, 0.1, 100) == 1); // forgotten: no hysteresis
    tracker.forgetInstance(7);
    LIBERAFX_CHECK(tracker.size() == 0);

    // Many bands are fine; 65 are rejected; bad data is rejected.
    auto many = std::string{R"({"drawLevels":{"tiers":[[)"};
    for (auto index = 1; index <= 20; ++index) many += (index > 1 ? "," : "") + std::to_string(index * 5);
    many += "],[],[],[],[]]}}";
    LIBERAFX_CHECK(parseText(many, levels, message) == Result::Ok && levels.bands[0].size() == 20);
    auto tooMany = std::string{R"({"drawLevels":{"tiers":[[)"};
    for (auto index = 1; index <= 65; ++index) tooMany += (index > 1 ? "," : "") + std::to_string(index);
    tooMany += "],[],[],[],[]]}}";
    for (const auto& bad : {tooMany, std::string{R"({"drawLevels":{"tiers":[[30,10],[],[],[],[]]}})"},
             std::string{R"({"drawLevels":{"tiers":[[],[],[],[]]}})"},
             std::string{R"({"drawLevels":{"hysteresis":0.9}})"},
             std::string{R"({"drawLevels":{"tiers":[[10],[],[],[],[]],"draws":[{"nodeId":"00000000-0000-0000-0000-000000000002","tiers":[[1],true,true,true,true]}]}})"},
             std::string{R"({"drawLevels":{"draws":[{"nodeId":"00000000-0000-0000-0000-000000000002","tiers":[true,true,true,true,true]},{"nodeId":"00000000-0000-0000-0000-000000000002","tiers":[true,true,true,true,true]}]}})"}})
        LIBERAFX_CHECK(parseText(bad, levels, message) == Result::InvalidBinary && !message.empty());

    // Through the render description and the C ABI.
    const auto config = std::string{R"({"type":"render_config",)"} + text.substr(1);
    auto* handle = LiberaRenderDescriptionHandle{};
    char error[256]{};
    LIBERAFX_CHECK(libera_render_describe(reinterpret_cast<const std::uint8_t*>(config.data()), config.size(), 0, &handle,
                       error, sizeof error) == LIBERA_OK);
    auto count = std::uint64_t{};
    auto hysteresis = 0.0;
    LIBERAFX_CHECK(libera_render_description_lod_bands(handle, 2, nullptr, 0, &count, &hysteresis) == LIBERA_OK &&
        count == 2 && hysteresis == 0.1);
    double bands[2]{};
    LIBERAFX_CHECK(libera_render_description_lod_bands(handle, 2, bands, 2, &count, nullptr) == LIBERA_OK &&
        bands[0] == 20 && bands[1] == 60);
    LIBERAFX_CHECK(libera_render_description_lod_bands(handle, 2, bands, 1, &count, nullptr) == LIBERA_INSUFFICIENT_WORK);
    auto enabledFlag = std::uint8_t{}, limitedFlag = std::uint8_t{};
    LIBERAFX_CHECK(libera_render_description_draw_level(handle, c.data(), 2, 1, &enabledFlag, &limitedFlag) == LIBERA_OK &&
        enabledFlag == 0 && limitedFlag == 1);
    LIBERAFX_CHECK(libera_render_description_draw_level(handle, c.data(), 2, 0, &enabledFlag, &limitedFlag) == LIBERA_OK &&
        enabledFlag == 1);
    auto band = std::int32_t{};
    LIBERAFX_CHECK(libera_lod_band_for(bands, 2, 21, 0, 0.1, &band) == LIBERA_OK && band == 0);
    LIBERAFX_CHECK(libera_lod_band_for(bands, 2, 30, LIBERA_LOD_NO_PREVIOUS_BAND, 0.1, &band) == LIBERA_OK && band == 1);
    libera_render_description_destroy(handle);
    const auto broken = std::string{R"({"type":"render_config","drawLevels":{"tiers":[[5,1],[],[],[],[]]}})"};
    LIBERAFX_CHECK(libera_render_describe(reinterpret_cast<const std::uint8_t*>(broken.data()), broken.size(), 0, &handle,
                       error, sizeof error) != LIBERA_OK);
    std::printf("draw levels: ok\n");
    return 0;
}
