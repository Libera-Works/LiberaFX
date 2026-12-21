#ifndef LIBERAFX_INTEROP_GAME_TAGS_H
#define LIBERAFX_INTEROP_GAME_TAGS_H

/* #289 game tags (docs/design/instance-tags-and-time.md). Game tags are the team's game rules, never the effect tags of
   World Fields: plain UTF-8 strings, no list; "Battle.Enemy" matches a query tag "Battle". An instance's tags are the
   package's "gameTags" plus the tags given when it is created. The shared effect world keeps every host it advanced
   (until the host is released to its pool or destroyed) and acts on the ones a query matches. LIBERA FX makes no game
   judgment: the game picks the operation per tag. Owner thread, between advances. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaTagContainer {
    const char* const* tags; /* may be NULL when count is 0 */
    uint32_t count;
} LiberaTagContainer;

/* size: sizeof(LiberaInstanceOptions), for fields added later (#290). gameTags is required (count may be 0). */
typedef struct LiberaInstanceOptions {
    uint32_t size;
    LiberaTagContainer gameTags;
} LiberaInstanceOptions;

/* tags match any (matchAll 0, the default) or all (1); an empty list matches every instance. An instance that matches
   any exclude tag is never taken. */
typedef struct LiberaTagQuery {
    LiberaTagContainer tags;
    uint32_t matchAll;
    LiberaTagContainer exclude;
} LiberaTagQuery;

enum {
    LIBERA_GAME_TAG_HIDE = 0,            /* build and draw nothing; the simulation goes on */
    LIBERA_GAME_TAG_HIDE_AND_FREEZE = 1, /* hidden, and its effect time stands still */
    LIBERA_GAME_TAG_SHOW = 2,            /* undoes both */
    LIBERA_GAME_TAG_STOP = 3             /* see libera_spawnable_host_stop_with_signal */
};
enum {
    LIBERA_STOP_KILLED = 0,
    LIBERA_STOP_SIGNALLED = 1,
    LIBERA_STOP_ALREADY_SIGNALLED = 2
};

typedef struct LiberaGameTagResult {
    uint32_t matched, killed, signalled;
} LiberaGameTagResult;

/* libera_spawnable_host_pool_acquire, then the instance's creation game tags. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_acquire_with_options(
    LiberaSpawnableHostPoolHandle pool, const LiberaInstanceOptions* options, LiberaSpawnableHostHandle* outHost);
/* Replaces the creation tags (the package's stay). At most 64 tags in all, each 1 .. 255 bytes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_tags(
    LiberaSpawnableHostHandle host, const LiberaTagContainer* tags);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_tag_count(
    LiberaSpawnableHostHandle host, uint32_t* outCount);
/* The tag's bytes (no terminator written when capacity is too small: outLength is the length). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_tag(
    LiberaSpawnableHostHandle host, uint32_t index, char* buffer, uint32_t capacity, uint32_t* outLength);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_hidden(
    LiberaSpawnableHostHandle host, uint32_t hidden);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_frozen(
    LiberaSpawnableHostHandle host, uint32_t frozen);
/* flags: bit 0 hidden by the game, bit 1 frozen, bit 2 display hidden (by the game or the budget: build and draw
   nothing), bit 3 stopped (Stop, or a Stop that killed it: release its engine resources). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_state(
    LiberaSpawnableHostHandle host, uint32_t* outFlags);
/* signal NULL or "": kill at once. Otherwise: the effect has an input Signal of that name (without a value) -> it is
   sent once (LIBERA_STOP_SIGNALLED; again while it ends: LIBERA_STOP_ALREADY_SIGNALLED) and the effect decides; no
   such Signal -> killed. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_stop_with_signal(
    LiberaSpawnableHostHandle host, const char* signal, uint32_t* outOutcome);
/* Whether this instance matches the query (an engine that keeps its own list of instances asks each). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_matches_game_tags(
    LiberaSpawnableHostHandle host, const LiberaTagQuery* query, uint32_t* outMatches);
/* One operation (LIBERA_GAME_TAG_*) on this instance, as libera_effect_world_apply_game_tags does to each match: Stop
   on a stopped or finished instance does nothing (outcome LIBERA_STOP_ALREADY_SIGNALLED). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_apply_game_tag_operation(
    LiberaSpawnableHostHandle host, uint32_t operation, const char* signal, uint32_t* outOutcome);
/* Writes up to capacity handles; outCount = every match. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_find_by_game_tags(
    LiberaEffectWorldHandle world, const LiberaTagQuery* query, LiberaSpawnableHostHandle* outHosts, uint32_t capacity,
    uint32_t* outCount);
/* operation: LIBERA_GAME_TAG_*; signal: the Stop's Signal name (ignored otherwise). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_apply_game_tags(
    LiberaEffectWorldHandle world, const LiberaTagQuery* query, uint32_t operation, const char* signal,
    LiberaGameTagResult* outResult);

#ifdef __cplusplus
}
#endif

#endif
