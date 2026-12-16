#ifndef LIBERAFX_INTEROP_PROFILE_H
#define LIBERAFX_INTEROP_PROFILE_H

/* #109 platform profiles (docs/design/scalability.md). The engines read a .lfxprofile file, parse it here, and pass
   the limits to host and world creation. Keys are the LiberaProfileLimit values (same order as the file's keys). */

#include "liberafx/LbInterop.h"
#include "liberafx/LbInteropPlayback.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t LiberaRuntimeProfileHandle;

enum {
    LIBERA_PROFILE_MAX_EFFECTS = 0,
    LIBERA_PROFILE_MAX_ACTIVE_PER_TEMPLATE = 1,
    LIBERA_PROFILE_MEMORY_PER_TEMPLATE_KIB = 2,
    LIBERA_PROFILE_PREPARED_HOST_POOL = 3,
    LIBERA_PROFILE_MAX_CPU_PARTICLES = 4,
    LIBERA_PROFILE_MAX_GPU_PARTICLES = 5,
    LIBERA_PROFILE_FLUID_MEMORY_MIB = 6,
    LIBERA_PROFILE_FIELD_MEMORY_MIB = 7,
    LIBERA_PROFILE_CONSTRAINT_ITERATIONS = 8,
    LIBERA_PROFILE_PREPARED_POOL_MEMORY_MIB = 9, /* #153: budget for every prepared host of a world's cache */
    LIBERA_PROFILE_PREPARED_POOL_IDLE_TRIM_SECONDS = 10, /* #153: automatic shrinking after idle seconds; unset = off */
    LIBERA_PROFILE_BUDGET_EFFECTS = 11, /* #233: live instances a world lets Run */
    LIBERA_PROFILE_SIGNAL_VALUES_PER_FRAME = 12, /* #257: valued signal firings an effect accepts per frame, 1 to 65536 */
    LIBERA_PROFILE_LIMIT_COUNT = 13
};

/* Parses UTF-8 text (at most 64 KiB). On LIBERA_INVALID_ARGUMENT, error (if given) receives "line N: …",
   NUL-terminated and truncated to errorCapacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_parse(
    const char* text, uint32_t length, LiberaRuntimeProfileHandle* outProfile, char* error, uint32_t errorCapacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_release(LiberaRuntimeProfileHandle profile);
/* The limit for a tier (0 Low … 4 Cinematic): *found = 0 when the profile leaves it at the built-in default. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_limit(
    LiberaRuntimeProfileHandle profile, uint32_t limit, uint8_t tier, uint64_t* value, uint8_t* found);
/* *found = 0 when the profile names no default tier. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_default_tier(
    LiberaRuntimeProfileHandle profile, uint8_t* tier, uint8_t* found);
/* The profile name, NUL-terminated; *bytes = length without the NUL (the needed capacity is bytes + 1). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_name(
    LiberaRuntimeProfileHandle profile, char* buffer, uint32_t capacity, uint32_t* bytes);
/* Warnings (unknown sections or keys), one per line, NUL-terminated; *bytes as for the name. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_warnings(
    LiberaRuntimeProfileHandle profile, char* buffer, uint32_t capacity, uint32_t* bytes);

/* #139: writes the profile's limits for a tier into host / world creation options (libera_spawnable_host_create_ex,
   libera_prepared_cache_*, libera_effect_world_create_ex). Options the profile does not set are left as they are;
   zero still means the built-in default. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_apply_host(
    LiberaRuntimeProfileHandle profile, uint8_t tier, LiberaSpawnableHostOptions* options);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_apply_world(
    LiberaRuntimeProfileHandle profile, uint8_t tier, LiberaEffectWorldOptions* options);

/* #109 counted drops: CPU particle spawns beyond capacity and events/signals beyond their queues since the host
   started. The effect keeps running; engines report a warning when a count grows. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_drops(
    LiberaSpawnableHostHandle host, uint64_t* spawns, uint64_t* events, uint64_t* signals);

#ifdef __cplusplus
}
#endif

#endif
