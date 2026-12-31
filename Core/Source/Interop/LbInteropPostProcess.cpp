#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"

#include <algorithm>
#include <array>
#include <vector>

using namespace liberafx::interop_detail;

// What effects ask of the engine's post process (docs/design/post-process.md §2, §3): one host's modules for one camera, and the merge.
namespace interop_post_process_detail
{
static_assert(sizeof(LiberaPostProcessModule) == 48, "LiberaPostProcessModule layout");
static_assert(LIBERA_POST_PROCESS_MODULES == liberafx::post_process::kLbModules &&
    LIBERA_POST_PROCESS_FLASH == static_cast<int>(liberafx::post_process::Module::Flash), "The modules of Modules.json");

liberafx::post_process::ModuleEntry toNative(const LiberaPostProcessModule &entry) noexcept
{
    auto native = liberafx::post_process::ModuleEntry{};
    native.module = static_cast<liberafx::post_process::Module>(entry.module);
    native.priority = entry.priority;
    native.mode = entry.mode == 1 ? liberafx::post_process::Mode::Override : liberafx::post_process::Mode::Blend;
    native.weight = entry.weight;
    for (auto lane = std::size_t{}; lane < native.values.size(); ++lane) native.values[lane] = entry.values[lane];
    return native;
}

LiberaResult give(const liberafx::post_process::ModuleEntry *from, std::size_t written, LiberaPostProcessModule *to,
    uint32_t capacity, uint32_t *count) noexcept
{
    *count = static_cast<uint32_t>(written);
    if (written > capacity) return LIBERA_INSUFFICIENT_WORK;
    for (auto index = std::size_t{}; index < written; ++index)
    {
        const auto &entry = from[index];
        auto &out = to[index];
        out = {};
        out.module = static_cast<uint32_t>(entry.module);
        out.priority = entry.priority;
        out.mode = entry.mode == liberafx::post_process::Mode::Override ? 1u : 0u;
        out.weight = entry.weight;
        for (auto lane = std::size_t{}; lane < entry.values.size(); ++lane) out.values[lane] = entry.values[lane];
    }
    return LIBERA_OK;
}

static_assert(sizeof(LiberaRadialBlurPoint) == 64, "LiberaRadialBlurPoint layout");

LiberaResult give(const std::vector<liberafx::post_process::RadialBlurPoint> &from, LiberaRadialBlurPoint *to, uint32_t capacity, uint32_t *count) noexcept
{
    *count = static_cast<uint32_t>(from.size());
    if (from.size() > capacity) return LIBERA_INSUFFICIENT_WORK;
    for (const auto &point : from)
        *to++ = {point.u, point.v, point.reach, point.strength, point.length, point.falloff, point.inner, point.softness, point.spin,
            point.opacity, point.depth, point.priority, point.mode == liberafx::post_process::Mode::Override ? 1u : 0u, {}};
    return LIBERA_OK;
}

auto native(const LiberaRadialBlurPoint &point) noexcept -> liberafx::post_process::RadialBlurPoint
{
    using liberafx::post_process::Mode;
    return {point.u, point.v, point.reach, point.strength, point.length, point.falloff, point.inner, point.softness, point.spin,
        point.opacity, point.depth, point.priority, point.mode == 1 ? Mode::Override : Mode::Blend};
}
} // namespace interop_post_process_detail
using namespace interop_post_process_detail;

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_post_process_modules(LiberaSpawnableHostHandle host,
    const double cameraToWorld[16], const double projection[4], LiberaPostProcessModule *entries, uint32_t capacity, uint32_t *count)
{
    if (!cameraToWorld || !projection || !count || (capacity && !entries)) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto items = std::array<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>{};
        auto written = std::size_t{};
        const auto status = native->postProcessModules(cameraToWorld, projection, items, written);
        return status == liberafx::Result::Ok ? give(items.data(), written, entries, capacity, count) : toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_post_process_merge_modules(const LiberaPostProcessModule *entries, uint32_t count,
    const float *weights, uint32_t weightCount, LiberaPostProcessModule *merged, uint32_t capacity, uint32_t *mergedCount)
{
    if (!mergedCount || (count && !entries) || (weightCount && !weights) || (capacity && !merged) || count > 65536) return LIBERA_INVALID_ARGUMENT;
    *mergedCount = 0;
    auto native = std::vector<liberafx::post_process::ModuleEntry>{};
    try { native.reserve(count); }
    catch (...) { return LIBERA_INSUFFICIENT_WORK; }
    for (auto index = 0u; index < count; ++index)
    {
        if (entries[index].mode > 1) return LIBERA_INVALID_ARGUMENT;
        native.push_back(toNative(entries[index]));
    }
    auto items = std::array<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>{};
    return give(items.data(), liberafx::post_process::mergeModules(native.data(), native.size(), weights, weightCount, items.data()),
        merged, capacity, mergedCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_radial_blur_points(LiberaSpawnableHostHandle host,
    const double cameraToWorld[16], const double projection[4], LiberaRadialBlurPoint *points, uint32_t capacity, uint32_t *count)
{
    if (!cameraToWorld || !projection || !count || (capacity && !points)) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto items = std::vector<liberafx::post_process::RadialBlurPoint>{};
        const auto status = native->radialBlurPoints(cameraToWorld, projection, items);
        return status == liberafx::Result::Ok ? give(items, points, capacity, count) : toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_has_radial_blur_cards(LiberaSpawnableHostHandle host, uint32_t *present)
{
    if (!present) return LIBERA_INVALID_ARGUMENT;
    *present = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *present = native->hasRadialBlurCards() ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_radial_blur_merge_points(const LiberaRadialBlurPoint *points, uint32_t count, float weight,
    LiberaRadialBlurPoint *merged, uint32_t capacity, uint32_t *mergedCount, float summary[4])
{
    if (!mergedCount || !summary || (count && !points) || (capacity && !merged)) return LIBERA_INVALID_ARGUMENT;
    *mergedCount = 0;
    std::fill_n(summary, 4, 0.0f);
    auto items = std::vector<liberafx::post_process::RadialBlurPoint>{};
    try { items.reserve(count); }
    catch (...) { return LIBERA_INSUFFICIENT_WORK; }
    for (auto index = 0u; index < count; ++index)
    {
        if (points[index].mode > 1) return LIBERA_INVALID_ARGUMENT;
        items.push_back(native(points[index]));
    }
    const auto all = liberafx::post_process::mergeRadialBlur(items, weight);
    const float values[4] = {all.opacity, all.strength, all.u, all.v};
    std::copy_n(values, 4, summary);
    return give(items, merged, capacity, mergedCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_radial_blur_rows(const LiberaRadialBlurPoint *points, uint32_t count, float rows[])
{
    if (count && (!points || !rows)) return LIBERA_INVALID_ARGUMENT;
    for (auto index = 0u; index < count; ++index)
    {
        const auto row = liberafx::post_process::radialBlurRow(native(points[index]));
        rows = std::copy(row.begin(), row.end(), rows);
    }
    return LIBERA_OK;
}
