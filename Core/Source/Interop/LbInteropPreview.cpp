// #139 the live preview protocol through the C ABI (liberafx/Live.h).
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Live/LbLivePreview.h"
#include "../Live/LbLivePackage.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <string>

namespace interop_preview_detail {

using liberafx::livepreview::FrameView;
using liberafx::livepreview::Kind;
using liberafx::livepreview::SequenceCursor;
using liberafx::host::PreviewClock;
using liberafx::livepreview::SequenceResult;

// Cursors are small and owner-agnostic: their own lock, not the registry's.
std::mutex cursorMutex;
std::map<LiberaPreviewCursorHandle, SequenceCursor> cursors;
LiberaPreviewCursorHandle nextCursor = 1;
// Clocks are small in the same way.
std::mutex clockMutex;
std::map<LiberaPreviewClockHandle, PreviewClock> clocks;
LiberaPreviewClockHandle nextClock = 1;
static_assert(static_cast<int>(PreviewClock::Order::Done) == LIBERA_PREVIEW_CLOCK_DONE &&
    static_cast<int>(PreviewClock::Order::Restart) == LIBERA_PREVIEW_CLOCK_RESTART &&
    static_cast<int>(PreviewClock::Order::Step) == LIBERA_PREVIEW_CLOCK_STEP);

auto toView(const LiberaPreviewFrame* frame, FrameView& out) -> bool
{
    if (!frame || frame->structSize < sizeof(LiberaPreviewFrame) || frame->kind < 1 || frame->kind > 5 ||
        frame->reserved || (frame->payloadLength && !frame->payload) || frame->payloadLength > SIZE_MAX)
        return false;
    out = {static_cast<Kind>(frame->kind), frame->sequence, frame->baseSequence, frame->timeSeconds,
        frame->playbackRate, frame->flags, frame->payload, static_cast<std::size_t>(frame->payloadLength)};
    return true;
}

auto verdict(SequenceResult result) -> uint32_t
{
    return result == SequenceResult::Accept ? LIBERA_PREVIEW_ACCEPT
        : result == SequenceResult::Stale ? LIBERA_PREVIEW_STALE : LIBERA_PREVIEW_RESYNC;
}

template <class Function>
auto withCursor(LiberaPreviewCursorHandle handle, Function function) -> LiberaResult
{
    auto lock = std::lock_guard<std::mutex>(cursorMutex);
    const auto found = cursors.find(handle);
    if (found == cursors.end()) return LIBERA_INVALID_HANDLE;
    return function(found->second);
}

template<typename Function>
auto withClock(LiberaPreviewClockHandle handle, Function function) -> LiberaResult
{
    auto lock = std::lock_guard<std::mutex>(clockMutex);
    const auto found = clocks.find(handle);
    if (found == clocks.end()) return LIBERA_INVALID_HANDLE;
    function(found->second);
    return LIBERA_OK;
}

class CallbackAdapter final : public liberafx::host::IPackagePreviewAdapter {
public:
    CallbackAdapter(const LiberaPreviewAdapter& callbacks, const FrameView& frame)
        : callbacks_(callbacks), frame_(frame) {}
    auto loadPackage(const std::uint8_t* bytes, std::size_t count, bool playing, double rate)
        -> liberafx::Result override
    {
        if (!callbacks_.loadPackage) return liberafx::Result::UnsupportedBinary;
        return fromCallback(callbacks_.loadPackage(callbacks_.context, bytes, count, playing ? 1u : 0u, rate));
    }
    auto setPlayback(bool playing, double rate) -> liberafx::Result override
    {
        if (!callbacks_.setPlayback) return liberafx::Result::UnsupportedBinary;
        return fromCallback(callbacks_.setPlayback(callbacks_.context, playing ? 1u : 0u, rate));
    }
    auto supportsCurveDeltas() const noexcept -> bool override { return callbacks_.supportsCurveDeltas != 0; }
    auto applyParameterDelta(const liberafx::host::ParameterDeltaUpdate*, std::size_t count)
        -> liberafx::Result override
    {
        if (!callbacks_.applyParameterDelta) return liberafx::Result::UnsupportedBinary;
        // The JSON Core just checked, so the engine applies exactly what was validated.
        return fromCallback(callbacks_.applyParameterDelta(callbacks_.context,
            reinterpret_cast<const char*>(frame_.payload), frame_.payloadLength, static_cast<uint32_t>(count)));
    }
    void resetPreview() override {}
    auto hasBuiltinSpriteMaterials() const -> bool override { return callbacks_.hasBuiltinSpriteMaterials != 0; }
    LiberaResult failure = LIBERA_OK; // a callback's own result, kept when it has no Core equivalent

private:
    auto fromCallback(LiberaResult result) -> liberafx::Result
    {
        if (result == LIBERA_OK) return liberafx::Result::Ok;
        failure = result;
        return liberafx::Result::InvalidArgument;
    }
    const LiberaPreviewAdapter& callbacks_;
    const FrameView& frame_;
};

void copyText(const std::string& text, char* destination, std::size_t capacity)
{
    const auto length = std::min(text.size(), capacity - 1);
    std::memcpy(destination, text.data(), length);
    destination[length] = '\0';
}

} // namespace interop_preview_detail
using namespace interop_preview_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_preview_decode_frame(const uint8_t* data, uint64_t byteCount,
    LiberaPreviewFrame* outFrame)
{
    if (!outFrame || outFrame->structSize < sizeof(LiberaPreviewFrame) || byteCount > SIZE_MAX)
        return LIBERA_INVALID_ARGUMENT;
    auto view = FrameView{};
    if (liberafx::livepreview::decodeFrame(data, static_cast<std::size_t>(byteCount), view) !=
        liberafx::livepreview::DecodeResult::Ok)
        return LIBERA_INVALID_BINARY;
    auto full = LiberaPreviewFrame{};
    full.structSize = sizeof(full);
    full.kind = static_cast<uint32_t>(view.kind);
    full.sequence = view.sequence;
    full.baseSequence = view.baseSequence;
    full.timeSeconds = view.timeSeconds;
    full.playbackRate = view.playbackRate;
    full.flags = view.flags;
    full.payload = view.payload;
    full.payloadLength = view.payloadLength;
    *outFrame = full;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_create(LiberaPreviewCursorHandle* outCursor)
{
    if (!outCursor) return LIBERA_INVALID_ARGUMENT;
    *outCursor = 0;
    try {
        auto lock = std::lock_guard<std::mutex>(cursorMutex);
        cursors.emplace(nextCursor, SequenceCursor{});
        *outCursor = nextCursor++;
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_release(LiberaPreviewCursorHandle cursor)
{
    auto lock = std::lock_guard<std::mutex>(cursorMutex);
    return cursors.erase(cursor) ? LIBERA_OK : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_validate(LiberaPreviewCursorHandle cursor,
    const LiberaPreviewFrame* frame, uint32_t* outVerdict)
{
    auto view = FrameView{};
    if (!outVerdict || !toView(frame, view)) return LIBERA_INVALID_ARGUMENT;
    return withCursor(cursor, [&](SequenceCursor& value) {
        *outVerdict = verdict(value.validate(view));
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_commit(LiberaPreviewCursorHandle cursor,
    const LiberaPreviewFrame* frame, uint32_t* outVerdict)
{
    auto view = FrameView{};
    if (!outVerdict || !toView(frame, view)) return LIBERA_INVALID_ARGUMENT;
    return withCursor(cursor, [&](SequenceCursor& value) {
        *outVerdict = verdict(value.commit(view));
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_reset(LiberaPreviewCursorHandle cursor)
{
    return withCursor(cursor, [](SequenceCursor& value) {
        value.reset();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_state(LiberaPreviewCursorHandle cursor, uint64_t* outSequence,
    uint32_t* outHasProgram)
{
    if (!outSequence || !outHasProgram) return LIBERA_INVALID_ARGUMENT;
    return withCursor(cursor, [&](SequenceCursor& value) {
        *outSequence = value.sequence();
        *outHasProgram = value.hasProgram() ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_dispatch(const LiberaPreviewFrame* frame,
    const LiberaPreviewAdapter* adapter)
{
    auto view = FrameView{};
    if (!toView(frame, view) || !adapter || adapter->structSize < sizeof(LiberaPreviewAdapter) || adapter->reserved)
        return LIBERA_INVALID_ARGUMENT;
    try {
        auto callbacks = CallbackAdapter(*adapter, view);
        const auto result = liberafx::host::dispatchPackagePreviewFrame(view, callbacks);
        return callbacks.failure != LIBERA_OK ? callbacks.failure : liberafx::interop_detail::toLiberaResult(result);
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_create(LiberaPreviewClockHandle* outClock)
{
    if (!outClock) return LIBERA_INVALID_ARGUMENT;
    *outClock = 0;
    try {
        auto lock = std::lock_guard<std::mutex>(clockMutex);
        clocks.emplace(nextClock, PreviewClock{});
        *outClock = nextClock++;
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_release(LiberaPreviewClockHandle clock)
{
    auto lock = std::lock_guard<std::mutex>(clockMutex);
    return clocks.erase(clock) ? LIBERA_OK : LIBERA_INVALID_HANDLE;
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_set_time(LiberaPreviewClockHandle clock, double seconds)
{
    return withClock(clock, [&](PreviewClock& value) { value.setTime(seconds); });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_next(LiberaPreviewClockHandle clock, double effectTimeSeconds,
    uint32_t steps, double milliseconds, uint32_t* outOrder, double* outDelta)
{
    if (!outOrder || !outDelta) return LIBERA_INVALID_ARGUMENT;
    return withClock(clock, [&](PreviewClock& value) {
        *outOrder = static_cast<uint32_t>(value.next(effectTimeSeconds, steps, milliseconds, *outDelta));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_is_behind(LiberaPreviewClockHandle clock, double effectTimeSeconds,
    uint32_t* outBehind)
{
    if (!outBehind) return LIBERA_INVALID_ARGUMENT;
    return withClock(clock, [&](PreviewClock& value) { *outBehind = value.isBehind(effectTimeSeconds) ? 1u : 0u; });
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_parse_invitation(const char* json, uint64_t length,
    LiberaPreviewInvitation* outInvitation, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!json || !outInvitation || outInvitation->structSize < sizeof(LiberaPreviewInvitation) || length > SIZE_MAX)
        return LIBERA_INVALID_ARGUMENT;
    try {
        auto invitation = liberafx::host::PreviewConnectionInvitation{};
        auto error = std::string{};
        if (!liberafx::host::parsePreviewConnectionInvitation(json, static_cast<std::size_t>(length), invitation,
                error) ||
            invitation.host.size() >= sizeof(outInvitation->host) ||
            invitation.accessToken.size() >= sizeof(outInvitation->accessToken) ||
            invitation.certificateFingerprint.size() >= sizeof(outInvitation->certificateFingerprint)) {
            if (message && messageCapacity) copyText(error, message, static_cast<std::size_t>(messageCapacity));
            return LIBERA_INVALID_ARGUMENT;
        }
        auto full = LiberaPreviewInvitation{};
        full.structSize = sizeof(full);
        full.port = invitation.port;
        copyText(invitation.host, full.host, sizeof(full.host));
        copyText(invitation.accessToken, full.accessToken, sizeof(full.accessToken));
        copyText(invitation.certificateFingerprint, full.certificateFingerprint, sizeof(full.certificateFingerprint));
        *outInvitation = full;
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_preview_validate_live_restart(const uint8_t* bytes, uint64_t byteCount)
{
    if (!bytes || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    try {
        return liberafx::interop_detail::toLiberaResult(
            liberafx::host::validateLiveRestart(bytes, static_cast<std::size_t>(byteCount)));
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

} // extern "C"
