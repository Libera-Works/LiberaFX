// Package-only validation for a C ABI host's transactional LFXP restart (Unity uses it).
#if defined(LIBERA_INTEROP_BUILD)
#include "liberafx/LbInteropSession.h"
#include "liberafx/host/LbLivePackage.h"
#include <cstddef>

LiberaResult LIBERA_INTEROP_CALL libera_session_validate_live_restart(
    const uint8_t* bytes, uint64_t byteCount)
{
    if (!bytes || byteCount > 16 * 1024 * 1024 || byteCount > SIZE_MAX) {
        return LIBERA_INVALID_ARGUMENT;
    }
    return static_cast<LiberaResult>(liberafx::host::validateLiveRestart(
        bytes, static_cast<std::size_t>(byteCount)));
}
#endif
