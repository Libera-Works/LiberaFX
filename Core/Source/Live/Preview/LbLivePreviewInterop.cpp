// liberafx/LivePreview.h: the live preview session through the C ABI.
#include "LbLivePreviewSession.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <exception>
#include <new>

struct LiberaLivePreview final {
    LiberaLivePreview(const LiberaLivePreviewSettings& settings, const LiberaLivePreviewEngine& engine) : session(settings, engine) {}
    liberafx::livepreview::LivePreviewSession session;
};

namespace interop_live_preview_detail {

/// No exception leaves the library.
template<typename Call> auto guarded(Call&& call) noexcept -> LiberaResult
{
    try { return call(); }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
    catch (const std::exception&) { return LIBERA_INTERNAL_ERROR; }
}

auto complete(const LiberaLivePreviewSettings* settings) noexcept -> bool
{
    if (!settings || settings->structSize < sizeof(*settings) || !settings->engine ||
        (settings->previewCapability && !*settings->previewCapability) || (settings->capabilityCount && !settings->capabilities) || settings->capabilityCount > 64 ||
        settings->maximumMessage < 64 * 1024 || settings->maximumMessage > SIZE_MAX / 4) return false;
    for (auto letter = settings->previewCapability; letter && *letter; ++letter) // it goes into the address
        if (!((*letter >= 'a' && *letter <= 'z') || (*letter >= 'A' && *letter <= 'Z') || (*letter >= '0' && *letter <= '9'))) return false;
    for (auto index = 0u; index < settings->capabilityCount; ++index)
        if (!settings->capabilities[index]) return false;
    return true;
}

auto complete(const LiberaLivePreviewEngine* engine) noexcept -> bool
{
    return engine && engine->structSize >= sizeof(*engine) && engine->open && engine->send && engine->close && engine->acceptPackage &&
        engine->setPlayback && engine->applyParameters && engine->reset && engine->ended && engine->setInstances &&
        engine->setQuality && engine->setLodDistance && engine->sendSignals;
}

} // namespace interop_live_preview_detail
using namespace interop_live_preview_detail;

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_create(const LiberaLivePreviewSettings* settings,
    const LiberaLivePreviewEngine* engine, LiberaLivePreviewHandle* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = nullptr;
    if (!complete(settings) || !complete(engine)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&] { *out = new LiberaLivePreview(*settings, *engine); return LIBERA_OK; });
}

void LIBERA_INTEROP_CALL libera_live_preview_destroy(LiberaLivePreviewHandle preview) { delete preview; }

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_discover(LiberaLivePreviewHandle preview, const char* testPipe)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    return guarded([&] { preview->session.discover(testPipe ? testPipe : ""); return LIBERA_OK; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_candidate(LiberaLivePreviewHandle preview, uint32_t index,
    LiberaLivePreviewCandidate* out)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    const auto* candidate = preview->session.candidate(index);
    if (!candidate || !out || out->structSize < sizeof(*out) || candidate->pipeName.size() >= sizeof(out->pipeName))
        return LIBERA_INVALID_ARGUMENT;
    out->processId = liberafx::livepreview::previewPipeProcess(candidate->pipeName);
    std::memcpy(out->pipeName, candidate->pipeName.c_str(), candidate->pipeName.size() + 1);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_select(LiberaLivePreviewHandle preview, const char* pipeName)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if (!pipeName) return LIBERA_INVALID_ARGUMENT;
    return guarded([&] { return preview->session.select(pipeName) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_connect_invitation(LiberaLivePreviewHandle preview, const char* invitation,
    uint64_t length, const char* certificatePem)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if (!invitation || length > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    // More than an invitation can have is refused as one that is not valid, without a copy of all of it.
    const auto size = static_cast<std::size_t>(length < 8192 ? length : 8192);
    return guarded([&] {
        return preview->session.connectInvitation({invitation, size}, certificatePem ? certificatePem : "") ? LIBERA_OK :
            LIBERA_INVALID_ARGUMENT;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_disconnect(LiberaLivePreviewHandle preview)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    return guarded([&] { preview->session.disconnect(); return LIBERA_OK; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_tick(LiberaLivePreviewHandle preview, double seconds)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if (!std::isfinite(seconds) || seconds < 0) return LIBERA_INVALID_ARGUMENT;
    if (preview->session.inTick()) return LIBERA_BUSY;
    return guarded([&] { preview->session.tick(seconds); return LIBERA_OK; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_status(LiberaLivePreviewHandle preview, LiberaLivePreviewStatus* out)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if (!out || out->structSize < sizeof(*out)) return LIBERA_INVALID_ARGUMENT;
    *out = preview->session.status();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_send(LiberaLivePreviewHandle preview, const char* text, uint64_t length)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if (!text || length == 0 || length > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return guarded([&] { return preview->session.send({text, static_cast<std::size_t>(length)}) ? LIBERA_OK : LIBERA_NOT_READY; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_request_package(LiberaLivePreviewHandle preview)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    return guarded([&] { preview->session.requestPackage(); return LIBERA_OK; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_effect_stopped(LiberaLivePreviewHandle preview)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    return guarded([&] { preview->session.effectStopped(); return LIBERA_OK; });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_check_certificate(LiberaLivePreviewHandle preview, uint64_t socket,
    const uint8_t* certificate, uint64_t byteCount, char outToken[65])
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if (!outToken) return LIBERA_INVALID_ARGUMENT;
    outToken[0] = '\0';
    if (!certificate || byteCount > liberafx::livepreview::kMaximumCertificateBytes) byteCount = 0; // refused as a wrong one
    return guarded([&] {
        auto token = std::string{};
        const auto result = preview->session.checkCertificate(socket, certificate, static_cast<std::size_t>(byteCount), token);
        if (result == LIBERA_OK) std::memcpy(outToken, token.c_str(), 65);
        return result;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_socket_opened(LiberaLivePreviewHandle preview, uint64_t socket)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    return guarded([&] { return preview->session.socketOpened(socket); });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_socket_received(LiberaLivePreviewHandle preview, uint64_t socket,
    const uint8_t* bytes, uint64_t byteCount, uint32_t isText)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    if ((!bytes && byteCount) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return guarded([&] { return preview->session.socketReceived(socket, bytes, static_cast<std::size_t>(byteCount), isText != 0); });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_preview_socket_closed(LiberaLivePreviewHandle preview, uint64_t socket)
{
    if (!preview) return LIBERA_INVALID_HANDLE;
    return guarded([&] { return preview->session.socketClosed(socket); });
}
