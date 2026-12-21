#ifndef LIBERAFX_INTEROP_SESSION_H
#define LIBERAFX_INTEROP_SESSION_H

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bounded validation for a host's transactional restart of current root-only LFXP packages (Unity uses it). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_session_validate_live_restart(
    const uint8_t* bytes, uint64_t byteCount);

#ifdef __cplusplus
}
#endif
#endif
