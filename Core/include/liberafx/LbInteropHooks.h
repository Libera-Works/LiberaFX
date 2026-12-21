#ifndef LIBERAFX_INTEROP_HOOKS_H
#define LIBERAFX_INTEROP_HOOKS_H

/* #139 execution debug hooks and profiling hooks through the C ABI: the C view of liberafx/LbExecutionDebugHooks.h
   and liberafx/platform/LbProfiler.h, on every platform. An engine builds its own debugger or profiler markers on
   them (libera_spawnable_debug_* stays the Windows client of the LIBERA FX debugger).

   Hooks run inside evaluation (libera_*_advance and friends) on the evaluating thread, with the library lock held:
   they must return quickly and must not call any libera_* function. */

#include "liberafx/LbExecutionDebugInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Execution debug hooks: called before each node evaluates ---- */

enum {
    LIBERA_DEBUG_VALUE_NUMERIC = 0, LIBERA_DEBUG_VALUE_COLOR = 1, LIBERA_DEBUG_VALUE_INT32 = 2,
    LIBERA_DEBUG_VALUE_UNAVAILABLE = 3
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDebugInputValue {
    uint8_t slot, width;
    uint8_t kind;      /* LIBERA_DEBUG_VALUE_* */
    uint8_t connected;
    uint32_t reserved;
    double components[16];    /* width words: 1-4, or 9/12/16 for a 3x3/3x4/4x4 matrix, row-major */
    uint8_t sourceNodeId[16]; /* zero for a default or an unknown source */
} LiberaDebugInputValue;

/* Valid only during the call. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDebugNodeVisit {
    uint32_t structSize;
    uint32_t reserved;
    const uint8_t* nodeId;             /* 16 bytes */
    const LiberaDebugInputValue* inputs;
    uint64_t inputCount;
    double time;
    const uint8_t* signalSourceNodeId; /* the selected signal edge when this visit dispatches a signal; else NULL */
} LiberaDebugNodeVisit;

/* Return LIBERA_OK to evaluate the node; any other result stops the evaluation with it. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaDebugBeforeNode)(void* context, const LiberaDebugNodeVisit* visit);

/* Hooks one scope of a spawnable host (container NULL = the root effect). generation: libera_spawnable_debug_generation;
   a stale generation is INVALID_HANDLE. beforeNode NULL removes the hook. BUSY while the Windows debugger is
   attached. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_debug_hook(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t* container, LiberaGeneratorInstance instance,
    LiberaDebugBeforeNode beforeNode, void* context);
/* The same for a standalone instance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_debug_hook(LiberaInstance instance,
    LiberaDebugBeforeNode beforeNode, void* context);

/* ---- Profiling hooks: begin / end markers around runtime work ---- */

enum {
    LIBERA_PROFILE_EVENT_LOAD = 0, LIBERA_PROFILE_EVENT_INITIALIZE = 1, LIBERA_PROFILE_EVENT_CLEANUP = 2,
    LIBERA_PROFILE_EVENT_SCHEDULE = 3, LIBERA_PROFILE_EVENT_EVALUATE = 4, LIBERA_PROFILE_EVENT_NODE = 5,
    LIBERA_PROFILE_EVENT_SIGNAL = 6, LIBERA_PROFILE_EVENT_BIND = 7, LIBERA_PROFILE_EVENT_READ_VALUE = 8,
    LIBERA_PROFILE_EVENT_READ_PARAMETER = 9, LIBERA_PROFILE_EVENT_WRITE_PARAMETER = 10,
    LIBERA_PROFILE_EVENT_RENDER_SUBMIT = 11, LIBERA_PROFILE_EVENT_COUNT = 12
};
enum { LIBERA_PROFILE_NO_NODE = 0xffffffffu };

/* begin returns a token (0 = not traced: end is not called); a traced begin is ended on the same thread. */
typedef uint64_t (LIBERA_INTEROP_CALL *LiberaProfileBegin)(void* context, uint32_t event, uint32_t nodeIndex);
typedef void (LIBERA_INTEROP_CALL *LiberaProfileEnd)(void* context, uint64_t token);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProfilingHooks {
    uint32_t structSize;
    uint32_t nodes;     /* 1: a NODE event per node evaluation */
    uint32_t accessors; /* 1: BIND / READ_* / WRITE_PARAMETER events */
    uint32_t reserved;
    LiberaProfileBegin begin; /* begin and end both set, or both NULL (removes the hooks) */
    LiberaProfileEnd end;
    void* context;
} LiberaProfilingHooks;

/* The event's marker name ("Libera.Evaluate", ...), a static NUL-terminated string. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_profile_event_name(uint32_t event);
/* Profiles a standalone instance. BUSY while it evaluates. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_profiling(LiberaInstance instance,
    const LiberaProfilingHooks* hooks);

#ifdef __cplusplus
}
#endif

#endif
