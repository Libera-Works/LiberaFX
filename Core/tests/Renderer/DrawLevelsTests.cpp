// #146/#185 quality and LOD of draws (docs/design/quality-lod.md §3, §4): parsing, band selection with hysteresis,
// membership per tier, per-view state and the C ABI.
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbDrawLevels.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Package/LbJson.h"
#include "../TestCheck.h"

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

// A list ribbon (no Render Graph needed) with this target, in a render configuration with these drawLevels.
static auto config(const std::string& target, const std::string& drawLevels) -> std::string
{
    const auto input = [](const char* name, int width, const char* defaults) {
        return std::string("{\"id\":\"") + name + "\",\"width\":" + std::to_string(width) +
            ",\"sourceNodeId\":null,\"sourceComponent\":0,\"defaults\":[" + defaults + "],\"materialParameter\":null}";
    };
    const auto id = std::string{"11111111-1111-1111-1111-111111111111"};
    auto ribbon = "{\"kind\":\"ribbon\",\"nodeId\":\"" + id + "\",\"assetPath\":\"/Game/Ribbon\"," +
        "\"materials\":[],\"textures\":[],\"billboard\":false,\"inputs\":[" + input("width", 1, "1") + "," +
        input("tint", 4, "1,1,1,1") + "," + input("position0", 3, "0,0,0") + "," + input("position1", 3, "1,0,0") + "]," +
        "\"ribbon\":{\"version\":1,\"sourceKind\":\"list\",\"sourceNodeId\":\"" + id + "\",\"capacity\":0,\"maxAge\":0," +
        "\"facing\":\"camera\",\"uvMode\":\"stretch\",\"up\":[0,1,0],\"repeatLength\":1,\"headLength\":0,\"tailLength\":0," +
        "\"headRatio\":0,\"tailRatio\":0,\"headU\":0,\"tailU\":0," +
        "\"points\":[{\"position\":[0,0,0],\"width\":1,\"color\":[1,1,1,1]},{\"position\":[1,0,0],\"width\":1,\"color\":[1,1,1,1]}]}," +
        "\"target\":" + target + "}";
    auto root = std::string("{\"type\":\"render_config\",\"cpuParticleVersion\":1,\"cpuParticles\":[") + ribbon + "]";
    if (!drawLevels.empty()) root += ",\"drawLevels\":" + drawLevels;
    return root + "}";
}

int main()
{
    static_assert(kLbMaxLodBands == 64);
    // Absent: everything draws everywhere.
    auto levels = DrawLevels{};
    auto message = std::string{};
    LIBERAFX_CHECK(parseText("{}", levels, message) == Result::Ok && !levels.present);
    LIBERAFX_CHECK(enabled(levels, 0, 0, kLbBeyondBands) && !limited(levels, 0, 0));

    // A: no entry (all). B: High and up. C: High within band 0 (~20 m), Ultra and Cinematic always. D: never.
    const auto text = std::string{R"({"drawLevels":{"hysteresis":0.1,"tiers":[[],[],[20,60],[],[]],"entries":[
        [false,false,true,true,true],
        [false,false,[0],true,true],
        [false,false,false,false,false]]}})"};
    LIBERAFX_CHECK(parseText(text, levels, message) == Result::Ok && levels.present && levels.entries.size() == 3);
    const auto a = kLbNoLevels, b = 0, c = 1, d = 2;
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
    LIBERAFX_CHECK(levels.defaultTier == kLbDefaultQualityTier); // the project keeps High

    // #146: the project's default tier (engines choose bands with it while the game provides none).
    auto lowDefault = DrawLevels{};
    LIBERAFX_CHECK(parseText(R"({"drawLevels":{"defaultTier":0,"entries":[]}})", lowDefault, message) == Result::Ok &&
        lowDefault.defaultTier == 0);
    LIBERAFX_CHECK(parseText(R"({"drawLevels":{"defaultTier":5}})", lowDefault, message) == Result::InvalidBinary);
    LIBERAFX_CHECK(parseText(R"({"drawLevels":{"defaultTier":1.5}})", lowDefault, message) == Result::InvalidBinary);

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
    LIBERAFX_CHECK(tracker.size() == 2 && tracker.lastBand(7, 2) == 1 && tracker.lastBand(7, 3) == kLbNoPreviousBand);
    tracker.endFrame(2 + kLbForgetViewFrames + 1);
    LIBERAFX_CHECK(tracker.size() == 0);
    LIBERAFX_CHECK(tracker.band(7, 1, high, 21, 0.1, 100) == 1); // forgotten: no hysteresis
    tracker.forgetInstance(7);
    LIBERAFX_CHECK(tracker.size() == 0);

    // #249 (quality-lod.md §8.2): the transition window. C draws in band 0 at High; entry b at every distance.
    LIBERAFX_CHECK(levels.transition == kLbDefaultLodTransition);
    {
        auto view = LodViewState{};
        LIBERAFX_CHECK(stepView(view, high.data(), high.size(), 5, 0.1, 0, 0.5) == 0 && view.fromBand == 0 &&
            view.elapsed >= 0.5); // a new view starts no window
        auto t = transition(levels, c, 2, view, 0.5);
        LIBERAFX_CHECK(t.drawn && t.fade == 1 && t.direction == 0 && t.progress == 1);
        LIBERAFX_CHECK(stepView(view, high.data(), high.size(), 30, 0.1, 1 / 60.0, 0.5) == 1 && view.fromBand == 0 &&
            view.elapsed == 0);
        view.elapsed = 0.125; // C going out, a quarter of the way
        t = transition(levels, c, 2, view, 0.5);
        LIBERAFX_CHECK(t.drawn && t.direction == -1 && t.progress == 0.25 && t.fade == 0.75);
        t = transition(levels, b, 2, view, 0.5); // on in both bands: untouched
        LIBERAFX_CHECK(t.drawn && t.direction == 0 && t.fade == 1);
        t = transition(levels, c, 2, view, 0); // window 0: the instant switch
        LIBERAFX_CHECK(!t.drawn && t.fade == 0);
        // Back to band 0 inside the window: reverses from where it is (C now coming in at a quarter's fade).
        LIBERAFX_CHECK(stepView(view, high.data(), high.size(), 5, 0.1, 0, 0.5) == 0 && view.fromBand == 1 &&
            view.elapsed == 0.375);
        t = transition(levels, c, 2, view, 0.5);
        LIBERAFX_CHECK(t.drawn && t.direction == 1 && t.fade == 0.75);
        // Time passes: the window ends, C fully shown.
        stepView(view, high.data(), high.size(), 5, 0.1, 0.2, 0.5);
        t = transition(levels, c, 2, view, 0.5);
        LIBERAFX_CHECK(view.elapsed >= 0.5 && view.fromBand == 0 && t.drawn && t.fade == 1 && t.direction == 0);
        // Going out and waiting past the window: not drawn any more.
        stepView(view, high.data(), high.size(), 30, 0.1, 0, 0.5);
        stepView(view, high.data(), high.size(), 30, 0.1, 0.6, 0.5);
        LIBERAFX_CHECK(!transition(levels, c, 2, view, 0.5).drawn);
        // Through the tracker: time comes from the engine clock; the same clock again lets no time pass.
        auto timed = ViewBandTracker{};
        LIBERAFX_CHECK(timed.band(1, 1, high, 5, 0.1, 1, 10.0, 0.5) == 0);
        LIBERAFX_CHECK(timed.band(1, 1, high, 30, 0.1, 2, 10.1, 0.5) == 1 && timed.state(1, 1).elapsed == 0);
        LIBERAFX_CHECK(timed.band(1, 1, high, 30, 0.1, 3, 10.3, 0.5) == 1 && timed.state(1, 1).elapsed > 0.19 &&
            timed.state(1, 1).elapsed < 0.21);
        LIBERAFX_CHECK(timed.band(1, 1, high, 30, 0.1, 3, 10.3, 0.5) == 1 && timed.state(1, 1).elapsed < 0.21);
        auto parsedTransition = DrawLevels{};
        LIBERAFX_CHECK(parseText(R"({"drawLevels":{"transition":0}})", parsedTransition, message) == Result::Ok &&
            parsedTransition.transition == 0);
        LIBERAFX_CHECK(parseText(R"({"drawLevels":{"transition":11}})", parsedTransition, message) ==
            Result::InvalidBinary);
    }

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
             std::string{R"({"drawLevels":{"tiers":[[10],[],[],[],[]],"entries":[[[1],true,true,true,true]]}})"},
             std::string{R"({"drawLevels":{"entries":[[true,true,true,true]]}})"},
             std::string{R"({"drawLevels":{"entries":[[true,null,true,true,true]]}})"}})
        LIBERAFX_CHECK(parseText(bad, levels, message) == Result::InvalidBinary && !message.empty());

    // #391: the Feature Levels an entry is off at. It is left out at those, whatever the tier; without a level nothing is.
    {
        const auto masks = std::string{R"({"drawLevels":{"entries":[[true,true,true,true,true],[true,true,true,true,true]],"offAt":[1,6]}})"};
        LIBERAFX_CHECK(parseText(masks, levels, message) == Result::Ok && !leftOut(levels, 0) && !leftOut(levels, 1) && enabled(levels, 0, 2, 0));
        auto value = json::Value{};
        LIBERAFX_CHECK(json::parse(masks, value));
        for (auto level = 1u; level <= 3; ++level)
        {
            LIBERAFX_CHECK(parse(value["drawLevels"], levels, message, level) == Result::Ok);
            LIBERAFX_CHECK(leftOut(levels, 0) == (level == 1) && leftOut(levels, 1) == (level != 1) && !leftOut(levels, kLbNoLevels) && !leftOut(levels, 2));
            for (auto tier = 0u; tier < kLbQualityTierCount; ++tier)
                LIBERAFX_CHECK(enabled(levels, 0, tier, 0) == (level != 1) && limited(levels, 0, tier) == (level == 1));
        }
        for (const auto* bad : {"[1]", "[1,8]", "[1,-1]", "[1,\"2\"]", "3"})
            LIBERAFX_CHECK(parseText(R"({"drawLevels":{"entries":[[true,true,true,true,true],[true,true,true,true,true]],"offAt":)" + std::string(bad) + "}}",
                               levels, message) == Result::InvalidBinary);
    }

    // Through the render description and the C ABI: the ribbon's target names entry 1.
    const auto levelsJson = text.substr(text.find(':') + 1, text.size() - text.find(':') - 2);
    const auto described = config(R"({"kind":"framebuffer","order":0,"levels":1})", levelsJson);
    auto description = liberafx::draw::RenderDescription{};
    LIBERAFX_CHECK(liberafx::draw::describeRender(reinterpret_cast<const std::uint8_t*>(described.data()), described.size(),
                       description) == Result::Ok && description.draws.size() == 1 && description.draws[0].target.levels == 1);
    const auto plain = config(R"({"kind":"framebuffer","order":0})", levelsJson);
    LIBERAFX_CHECK(liberafx::draw::describeRender(reinterpret_cast<const std::uint8_t*>(plain.data()), plain.size(),
                       description) == Result::Ok && description.draws[0].target.levels == kLbNoLevels);
    auto* handle = LiberaRenderDescriptionHandle{};
    // #391: the draw is not in the description at the level it is off at.
    {
        const auto off = config(R"({"kind":"framebuffer","order":0,"levels":0})", R"({"entries":[[true,true,true,true,true]],"offAt":[1]})");
        for (auto level = 0u; level <= 4; ++level)
        {
            auto info = LiberaRenderDescriptionInfo{};
            info.structSize = sizeof(info);
            const auto result = libera_render_describe(reinterpret_cast<const std::uint8_t*>(off.data()), off.size(), 0, level, &handle, nullptr, 0);
            LIBERAFX_CHECK(result == (level > 3 ? LIBERA_INVALID_ARGUMENT : LIBERA_OK));
            if (result != LIBERA_OK) continue;
            LIBERAFX_CHECK(libera_render_description_info(handle, &info) == LIBERA_OK && info.drawCount == (level == 1 ? 0u : 1u));
            auto mask = 9u;
            LIBERAFX_CHECK(libera_render_description_level_off_at(handle, 0, &mask) == LIBERA_OK && mask == 1);
            LIBERAFX_CHECK(libera_render_description_level_off_at(handle, 1, &mask) == LIBERA_OK && mask == 0);
            libera_render_description_destroy(handle);
        }
    }
    char error[256]{};
    LIBERAFX_CHECK(libera_render_describe(reinterpret_cast<const std::uint8_t*>(described.data()), described.size(), 0, 0,
                       &handle, error, sizeof error) == LIBERA_OK);
    auto count = std::uint64_t{};
    auto hysteresis = 0.0;
    LIBERAFX_CHECK(libera_render_description_lod_bands(handle, 2, nullptr, 0, &count, &hysteresis) == LIBERA_OK &&
        count == 2 && hysteresis == 0.1);
    double bands[2]{};
    LIBERAFX_CHECK(libera_render_description_lod_bands(handle, 2, bands, 2, &count, nullptr) == LIBERA_OK &&
        bands[0] == 20 && bands[1] == 60);
    LIBERAFX_CHECK(libera_render_description_lod_bands(handle, 2, bands, 1, &count, nullptr) == LIBERA_INSUFFICIENT_WORK);
    auto entries = std::uint32_t{};
    LIBERAFX_CHECK(libera_render_description_level_count(handle, &entries) == LIBERA_OK && entries == 3);
    auto defaultTier = std::uint32_t{9};
    LIBERAFX_CHECK(libera_render_description_lod_default_tier(handle, &defaultTier) == LIBERA_OK && defaultTier == 2);
    LIBERAFX_CHECK(libera_render_description_lod_default_tier(handle, nullptr) == LIBERA_INVALID_ARGUMENT);
    auto entry = std::int32_t{};
    LIBERAFX_CHECK(libera_render_description_draw_levels_entry(handle, 0, &entry) == LIBERA_OK && entry == 1);
    auto enabledFlag = std::uint8_t{}, limitedFlag = std::uint8_t{};
    LIBERAFX_CHECK(libera_render_description_level(handle, entry, 2, 1, &enabledFlag, &limitedFlag) == LIBERA_OK &&
        enabledFlag == 0 && limitedFlag == 1);
    LIBERAFX_CHECK(libera_render_description_level(handle, entry, 2, 0, &enabledFlag, &limitedFlag) == LIBERA_OK &&
        enabledFlag == 1);
    LIBERAFX_CHECK(libera_render_description_level(handle, LIBERA_LOD_NO_LEVELS, 0, 5, &enabledFlag, &limitedFlag) ==
        LIBERA_OK && enabledFlag == 1 && limitedFlag == 0);
    auto band = std::int32_t{};
    LIBERAFX_CHECK(libera_lod_band_for(bands, 2, 21, 0, 0.1, &band) == LIBERA_OK && band == 0);
    LIBERAFX_CHECK(libera_lod_band_for(bands, 2, 30, LIBERA_LOD_NO_PREVIOUS_BAND, 0.1, &band) == LIBERA_OK && band == 1);
    // #249 through the C ABI.
    auto seconds = 0.0;
    LIBERAFX_CHECK(libera_render_description_lod_transition(handle, &seconds) == LIBERA_OK && seconds == 0.5);
    auto viewState = LiberaLodViewState{LIBERA_LOD_NO_PREVIOUS_BAND, LIBERA_LOD_NO_PREVIOUS_BAND, 0};
    LIBERAFX_CHECK(libera_lod_view_step(bands, 2, 5, 0.1, 0, 0.5, &viewState, &band) == LIBERA_OK && band == 0);
    LIBERAFX_CHECK(libera_lod_view_step(bands, 2, 30, 0.1, 0.1, 0.5, &viewState, nullptr) == LIBERA_OK &&
        viewState.band == 1 && viewState.fromBand == 0 && viewState.elapsed == 0);
    LIBERAFX_CHECK(libera_lod_view_step(bands, 2, 30, 0.1, 0.25, 0.5, &viewState, nullptr) == LIBERA_OK);
    auto drawn = std::uint8_t{};
    double fade[4]{};
    LIBERAFX_CHECK(libera_render_description_level_transition(handle, entry, 2, &viewState, 0.5, &drawn, fade) ==
        LIBERA_OK && drawn == 1 && fade[0] == 0.5 && fade[1] == 0.5 && fade[2] == -1 && fade[3] == 0);
    LIBERAFX_CHECK(libera_render_description_level_transition(handle, entry, 9, &viewState, 0.5, &drawn, fade) ==
        LIBERA_INVALID_ARGUMENT);
    libera_render_description_destroy(handle);
    for (const auto& broken : {config(R"({"order":0})", R"({"tiers":[[5,1],[],[],[],[]]})"),
             config(R"({"order":0,"levels":0})", ""), config(R"({"order":0,"levels":3})", levelsJson)})
        LIBERAFX_CHECK(libera_render_describe(reinterpret_cast<const std::uint8_t*>(broken.data()), broken.size(), 0, 0, &handle,
                           error, sizeof error) != LIBERA_OK);
    // #249 per-view LOD Fade: views that see the same LOD Fade share one variant; a fifth value joins the nearest.
    {
        auto variants = liberafx::levels::LodFadeVariants{};
        const double shown[3]{1, 1, 0}, half[3]{0.5, 0.5, -1};
        LIBERAFX_CHECK(variants.add(10, shown) == 0 && variants.add(11, shown) == 0 && variants.count() == 1);
        LIBERAFX_CHECK(variants.add(12, half) == 1 && variants.count() == 2 && variants.variantOf(12) == 1 &&
            variants.variantOf(99) == 0 && variants.add(12, shown) == 1);
        double value[4];
        variants.value(1, value);
        LIBERAFX_CHECK(value[0] == 0.5 && value[1] == 0.5 && value[2] == -1 && value[3] == 0);
        const double a[3]{0.1, 0.1, 1}, b[3]{0.2, 0.2, 1}, near[3]{0.45, 0.45, -1};
        variants.add(13, a);
        variants.add(14, b);
        LIBERAFX_CHECK(variants.count() == 4 && variants.add(15, near) == 1 && variants.count() == 4);
        variants.clear();
        LIBERAFX_CHECK(variants.count() == 0 && variants.variantOf(10) == 0);
        const double views[9]{1, 1, 0, 0.25, 0.75, 1, 1, 1, 0};
        std::uint32_t groups[3]{}, groupCount = 0;
        double groupValues[LIBERA_LOD_MAX_FADE_VARIANTS * 3]{};
        LIBERAFX_CHECK(libera_lod_fade_group(views, 3, groups, groupValues, &groupCount) == LIBERA_OK && groupCount == 2 &&
            groups[0] == 0 && groups[1] == 1 && groups[2] == 0 && groupValues[3] == 0.25 && groupValues[5] == 1);
        LIBERAFX_CHECK(libera_lod_fade_group(views, 3, nullptr, groupValues, &groupCount) == LIBERA_INVALID_ARGUMENT);
    }
    std::printf("draw levels: ok\n");
    return 0;
}
