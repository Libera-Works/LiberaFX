// #571 which draws of an effect a view draws now (liberafx/engine/Renderer/LbLodViews.h) for engines that use the C calls.
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbLodViews.h"

#include <cmath>
#include <new>

struct LiberaLodLevels final { liberafx::levels::DrawLevels table; };
struct LiberaLodViewsState final { liberafx::levels::LodViews state; };

namespace interop_lod_views_detail {

auto read(const LiberaLodDraw* draw, liberafx::levels::LodDraw& out) -> bool
{
    if (!draw || draw->tier >= liberafx::levels::kLbQualityTierCount || draw->featureLevel > liberafx::levels::kLbMaxFeatureLevel) return false;
    out = {draw->instance, draw->levels ? &draw->levels->table : nullptr, draw->entry, draw->tier, draw->featureLevel, draw->fades != 0};
    return true;
}

} // namespace interop_lod_views_detail
using namespace interop_lod_views_detail;

LiberaResult LIBERA_INTEROP_CALL libera_lod_levels_create(LiberaRenderDescriptionHandle description, LiberaLodLevelsHandle* outLevels)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!outLevels) return LIBERA_INVALID_ARGUMENT;
    *outLevels = nullptr;
    const auto& table = description->description.levels;
    if (table.entries.empty()) return LIBERA_OK;
    try { *outLevels = new LiberaLodLevels{table}; }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_lod_levels_destroy(LiberaLodLevelsHandle levels) { delete levels; }

LiberaResult LIBERA_INTEROP_CALL libera_lod_views_create(LiberaLodViewsHandle* outViews)
{
    if (!outViews) return LIBERA_INVALID_ARGUMENT;
    *outViews = new (std::nothrow) LiberaLodViewsState{};
    return *outViews ? LIBERA_OK : LIBERA_INSUFFICIENT_WORK;
}

void LIBERA_INTEROP_CALL libera_lod_views_destroy(LiberaLodViewsHandle views) { delete views; }

LiberaResult LIBERA_INTEROP_CALL libera_lod_reach(const LiberaLodDraw* draw, uint32_t* outReach)
{
    auto asked = liberafx::levels::LodDraw{};
    if (!outReach || !read(draw, asked)) return LIBERA_INVALID_ARGUMENT;
    static_assert(static_cast<int>(liberafx::levels::LodReach::ByDistance) == LIBERA_LOD_REACH_BY_DISTANCE &&
        static_cast<int>(liberafx::levels::LodReach::Never) == LIBERA_LOD_REACH_NEVER);
    *outReach = static_cast<uint32_t>(liberafx::levels::reach(asked));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_look(LiberaLodViewsHandle views, const LiberaLodDraw* draw, uint64_t view, double distance,
    double unitsPerMetre, uint64_t frame, double seconds, uint32_t oncePerFrame)
{
    if (!views) return LIBERA_INVALID_HANDLE;
    auto asked = liberafx::levels::LodDraw{};
    if (!read(draw, asked) || !asked.levels || !(unitsPerMetre > 0) || !std::isfinite(unitsPerMetre)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        views->state.look(asked.instance, *asked.levels, asked.tier, view, {distance, unitsPerMetre, frame, seconds, oncePerFrame != 0});
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_sees(LiberaLodViewsHandle views, const LiberaLodDraw* draw, uint64_t view, uint32_t* outDrawn,
    double outFade[4])
{
    if (!views) return LIBERA_INVALID_HANDLE;
    auto asked = liberafx::levels::LodDraw{};
    if (!read(draw, asked)) return LIBERA_INVALID_ARGUMENT;
    const auto result = views->state.sees(asked, view);
    if (outDrawn) *outDrawn = result.drawn ? 1 : 0;
    if (outFade) outFade[0] = result.fade, outFade[1] = result.progress, outFade[2] = result.direction, outFade[3] = 0;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_seen(LiberaLodViewsHandle views, const LiberaLodDraw* draw, uint64_t frame, uint32_t* outSeen)
{
    if (!views) return LIBERA_INVALID_HANDLE;
    auto asked = liberafx::levels::LodDraw{};
    if (!outSeen || !read(draw, asked)) return LIBERA_INVALID_ARGUMENT;
    *outSeen = views->state.seen(asked, frame) ? 1 : 0;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_groups(LiberaLodViewsHandle views, const LiberaLodDraw* draw, uint64_t since, uint64_t* outKeys,
    uint32_t* outGroups, uint32_t capacity, uint32_t* outViews, double* outValues, uint32_t* outCount)
{
    static_assert(LIBERA_LOD_MAX_FADE_VARIANTS == liberafx::levels::kLbMaxLodFadeVariants);
    if (!views) return LIBERA_INVALID_HANDLE;
    auto asked = liberafx::levels::LodDraw{};
    if (!read(draw, asked) || !outViews || !outCount || !outValues || (capacity > 0 && (!outKeys || !outGroups))) return LIBERA_INVALID_ARGUMENT;
    try
    {
        const auto groups = views->state.groups(asked, since);
        auto written = 0u;
        for (const auto& [key, group] : groups.views())
        {
            if (written == capacity) break;
            outKeys[written] = key;
            outGroups[written++] = group;
        }
        *outViews = static_cast<uint32_t>(groups.views().size());
        *outCount = groups.count();
        for (auto group = 0u; group < groups.count(); ++group)
        {
            double value[4];
            groups.value(group, value);
            for (auto lane = 0; lane < 3; ++lane) outValues[group * 3 + lane] = value[lane];
        }
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_preview_distance(LiberaLodViewsHandle views, double metres)
{
    if (!views) return LIBERA_INVALID_HANDLE;
    views->state.setPreviewDistance(metres);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_decide_again(LiberaLodViewsHandle views)
{
    if (!views) return LIBERA_INVALID_HANDLE;
    views->state.decideAgain();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_end_frame(LiberaLodViewsHandle views, uint64_t frame)
{
    if (!views) return LIBERA_INVALID_HANDLE;
    views->state.endFrame(frame);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_forget(LiberaLodViewsHandle views, uint64_t instance)
{
    if (!views) return LIBERA_INVALID_HANDLE;
    if (instance == 0) views->state.clear();
    else views->state.forget(instance);
    return LIBERA_OK;
}
