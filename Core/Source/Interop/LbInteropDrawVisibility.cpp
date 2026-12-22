#include "LbInteropInternal.h"
#include "liberafx/engine/Renderer/LbDrawVisibility.h"
#include "liberafx/LiberaFX.h"

#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>

// #135: tracker handles. The map lock guards handle lookup only; a tracker itself is used from one thread.
namespace interop_draw_visibility_detail {

std::mutex& trackerMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<LiberaDrawVisibilityHandle, std::unique_ptr<liberafx::visibility::DrawVisibilityTracker>>& trackers()
{
    static std::unordered_map<LiberaDrawVisibilityHandle, std::unique_ptr<liberafx::visibility::DrawVisibilityTracker>> map;
    return map;
}

LiberaDrawVisibilityHandle nextHandle = 0;

liberafx::visibility::DrawVisibilityTracker* find(LiberaDrawVisibilityHandle handle)
{
    const std::lock_guard lock(trackerMutex());
    const auto found = trackers().find(handle);
    return found == trackers().end() ? nullptr : found->second.get();
}

void write(const liberafx::visibility::DrawCounters& source, uint32_t state, LiberaDrawVisibilityCounters& target)
{
    target.built = source.built;
    target.skipped = source.skipped;
    target.unseenFrames = source.unseenFrames;
    target.state = state;
}

} // namespace interop_draw_visibility_detail
using namespace interop_draw_visibility_detail;

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_create(LiberaDrawVisibilityHandle* outTracker)
{
    if (!outTracker) return LIBERA_INVALID_ARGUMENT;
    *outTracker = 0;
    try
    {
        auto tracker = std::make_unique<liberafx::visibility::DrawVisibilityTracker>();
        const std::lock_guard lock(trackerMutex());
        if (nextHandle == UINT64_MAX) return LIBERA_INVALID_ARGUMENT;
        const auto handle = ++nextHandle;
        trackers().emplace(handle, std::move(tracker));
        *outTracker = handle;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_release(LiberaDrawVisibilityHandle tracker)
{
    const std::lock_guard lock(trackerMutex());
    return trackers().erase(tracker) ? LIBERA_OK : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_update(
    LiberaDrawVisibilityHandle tracker, uint64_t draw, uint8_t seenLastFrame, uint8_t* build)
{
    if (!build) return LIBERA_INVALID_ARGUMENT;
    auto* found = find(tracker);
    if (!found) return LIBERA_INVALID_HANDLE;
    try
    {
        *build = found->update(draw, seenLastFrame != 0) ? 1 : 0;
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        *build = 1;
        return LIBERA_INSUFFICIENT_WORK;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_mark_off(LiberaDrawVisibilityHandle tracker, uint64_t draw)
{
    auto* found = find(tracker);
    if (!found) return LIBERA_INVALID_HANDLE;
    try
    {
        found->markOff(draw);
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_set_enabled(LiberaDrawVisibilityHandle tracker, uint8_t enabled)
{
    auto* found = find(tracker);
    if (!found) return LIBERA_INVALID_HANDLE;
    found->setEnabled(enabled != 0);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_counters(
    LiberaDrawVisibilityHandle tracker, uint64_t draw, LiberaDrawVisibilityCounters* counters)
{
    if (!counters) return LIBERA_INVALID_ARGUMENT;
    auto* found = find(tracker);
    if (!found) return LIBERA_INVALID_HANDLE;
    const auto value = found->counters(draw);
    write(value, static_cast<uint32_t>(value.state), *counters);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_totals(
    LiberaDrawVisibilityHandle tracker, LiberaDrawVisibilityCounters* counters)
{
    if (!counters) return LIBERA_INVALID_ARGUMENT;
    auto* found = find(tracker);
    if (!found) return LIBERA_INVALID_HANDLE;
    write(found->totals(), found->skippingDraws(), *counters);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_visibility_forget(LiberaDrawVisibilityHandle tracker, uint64_t draw)
{
    auto* found = find(tracker);
    if (!found) return LIBERA_INVALID_HANDLE;
    found->forget(draw);
    return LIBERA_OK;
}
