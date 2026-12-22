#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <array>
#include <vector>

using namespace liberafx::interop_detail;

// #112 Post Process (docs/design/post-process.md §2): a host's Screens for one camera, and the merge of every
// effect's entries into one block per view.
namespace interop_post_process_detail
{
static_assert(sizeof(LiberaPostProcessEntry) == 80, "LiberaPostProcessEntry layout");

liberafx::post_process::Entry toNative(const LiberaPostProcessEntry &entry) noexcept
{
    auto native = liberafx::post_process::Entry{};
    for (auto lane = 0u; lane < 16; ++lane) native.values[lane] = entry.values[lane];
    native.weight = entry.weight;
    native.priority = entry.priority;
    native.mode = entry.mode == 1 ? liberafx::post_process::Mode::Override : liberafx::post_process::Mode::Blend;
    return native;
}
} // namespace interop_post_process_detail
using namespace interop_post_process_detail;

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_post_process_entries(LiberaSpawnableHostHandle host,
    const double cameraToWorld[16], const double projection[4], LiberaPostProcessEntry *entries, uint32_t capacity,
    uint32_t *count)
{
    if (!cameraToWorld || !projection || !count || (capacity && !entries)) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto items = std::array<liberafx::post_process::Entry, 16>{};
        auto written = std::size_t{};
        const auto status = native->postProcessEntries(cameraToWorld, projection, items.data(), items.size(), written);
        if (status != liberafx::Result::Ok) return toLiberaResult(status);
        *count = static_cast<uint32_t>(written);
        if (written > capacity) return LIBERA_INSUFFICIENT_WORK;
        for (auto index = std::size_t{}; index < written; ++index)
        {
            auto &out = entries[index];
            out = {};
            for (auto lane = 0u; lane < 16; ++lane) out.values[lane] = items[index].values[lane];
            out.weight = items[index].weight;
            out.priority = items[index].priority;
            out.mode = items[index].mode == liberafx::post_process::Mode::Override ? 1u : 0u;
        }
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_post_process_merge(const LiberaPostProcessEntry *entries, uint32_t count,
    float out[16], uint32_t *active)
{
    if (!out || !active || (count && !entries) || count > 4096) return LIBERA_INVALID_ARGUMENT;
    auto native = std::vector<liberafx::post_process::Entry>{};
    try { native.reserve(count); }
    catch (...) { return LIBERA_INSUFFICIENT_WORK; }
    for (auto index = 0u; index < count; ++index)
    {
        if (entries[index].mode > 1) return LIBERA_INVALID_ARGUMENT;
        native.push_back(toNative(entries[index]));
    }
    auto merged = 0u;
    const auto block = liberafx::post_process::merge(native.data(), native.size(), merged);
    for (auto lane = 0u; lane < 16; ++lane) out[lane] = block[lane];
    *active = merged;
    return LIBERA_OK;
}
