#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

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
