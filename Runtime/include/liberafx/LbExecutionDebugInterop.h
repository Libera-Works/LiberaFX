#pragma once
#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif
// The invitation is exactly 32 lower-case ASCII hex digits plus NUL. Never
// persist it. Only standalone instances are supported by this adapter.
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_attach(LiberaInstance, const char* invitation);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_schedule(LiberaInstance, double time);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_finish(LiberaInstance,
    const LiberaBinding*, uint32_t count, LiberaValue*);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_detach(LiberaInstance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_generation(LiberaSpawnableHostHandle, uint64_t*);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_attach(LiberaSpawnableHostHandle,
    uint64_t generation, const uint8_t* container, LiberaGeneratorInstance instance, const char* invitation);
// 0: advance, 1: signal, 2: named signal, 3: Finish (time = its seconds), 4: notify end.
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_submit(LiberaSpawnableHostHandle,
    uint8_t operation, double time, double frameDelta, const uint8_t* container,
    LiberaGeneratorInstance instance, const uint8_t* node, const char* name);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_poll(LiberaSpawnableHostHandle, LiberaResult*);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_detach(LiberaSpawnableHostHandle);
#ifdef __cplusplus
}
#endif
