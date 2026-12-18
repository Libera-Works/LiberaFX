#ifndef LIBERAFX_INTEROP_LIVE_GAME_H
#define LIBERAFX_INTEROP_LIVE_GAME_H

/* #139 Live Game through the C ABI: the C view of liberafx/host/LbLiveGame.h. A Live Game object is one session
   (slots, generations, bounded requests, completions, debug draw transfer) plus its optional isolated spool endpoint.
   The engine supplies callbacks that make, end and count playbacks; Core calls them only from
   libera_live_game_process / libera_live_game_endpoint_pump and the shutdown calls, on the owner thread, without
   holding any library lock (they may call other functions here or in LbInterop.h).

   Threads: submit and take_completion from any thread; everything else on the owner (game) thread.
   Strings are UTF-8 with an explicit length; copies out follow the usual rule (destination NULL / capacity 0 queries
   the byte count; a short buffer returns LIBERA_INSUFFICIENT_WORK and writes nothing). */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaLiveGame* LiberaLiveGameHandle;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLiveGameLimits {
    uint32_t structSize;
    uint32_t instanceCapacity; /* 1..256 */
    uint32_t requestCapacity;  /* 1..1024 */
    uint32_t reserved;
    uint64_t maxOwnedBytes;    /* at least 16 MiB */
} LiberaLiveGameLimits;

/* playback: a nonzero value the engine chooses for each playback it made. */
typedef struct LiberaLiveGameEngine {
    uint32_t structSize;
    uint32_t reserved;
    void* user;
    /* Make and start a playback from package bytes, not yet visible. debugDraw 0: keep its preview debug draw cleared.
       Returns a LiberaResult; on failure may write a UTF-8 message (NUL-terminated, truncated) to error. */
    int32_t(LIBERA_INTEROP_CALL* create)(void* user, const uint8_t* bytes, uint64_t count, uint32_t debugDraw,
        uint64_t* outPlayback, char* error, uint64_t errorCapacity);
    /* The playback joined the session or replaced another: show it. May be NULL. */
    void(LIBERA_INTEROP_CALL* commit)(void* user, uint64_t playback);
    /* seconds: the latest end from now; negative: no limit (libera_spawnable_host_finish). */
    int32_t(LIBERA_INTEROP_CALL* finish)(void* user, uint64_t playback, double seconds);
    uint32_t(LIBERA_INTEROP_CALL* finished)(void* user, uint64_t playback);
    uint32_t(LIBERA_INTEROP_CALL* renderCount)(void* user, uint64_t playback);
    /* May be NULL. */
    void(LIBERA_INTEROP_CALL* clearDebugDraw)(void* user, uint64_t playback);
    /* Stop and destroy the playback (replaced, destroyed, or the session shut down). */
    void(LIBERA_INTEROP_CALL* release)(void* user, uint64_t playback);
    /* 0 while the engine cannot make playbacks (its owner object is gone). May be NULL (always ready). */
    uint32_t(LIBERA_INTEROP_CALL* ready)(void* user);
    /* #141: nonzero when the game project has the engine asset an asset override references: kind is a
       LIBERA_ENGINE_ASSET_* value, path the UTF-8 identity as the package names it (not NUL-terminated). An override
       naming a missing asset is refused at transfer time. Called from libera_live_game_endpoint_pump on the owner
       thread without any library lock. May be NULL (every asset accepted), and an engine table whose structSize ends
       before this member is accepted as if it were NULL. */
    uint32_t(LIBERA_INTEROP_CALL* hasAsset)(void* user, uint32_t kind, const uint8_t* path, uint64_t pathLength);
} LiberaLiveGameEngine;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLiveGameTarget {
    uint64_t generation, slot;
} LiberaLiveGameTarget;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLiveGameCompletion {
    uint32_t structSize;
    int32_t result;            /* LiberaResult of the request */
    LiberaLiveGameTarget instance;
} LiberaLiveGameCompletion;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLiveGameInstance {
    uint32_t structSize;
    uint32_t finished;
    uint32_t renderCount;
    uint32_t reserved;
    LiberaLiveGameTarget id;
    uint64_t playback;
} LiberaLiveGameInstance;

/* NULL limits: 32 instances, 64 requests, 64 MiB. The engine table is copied. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_create(const LiberaLiveGameLimits* limits,
    const LiberaLiveGameEngine* engine, LiberaLiveGameHandle* out);
/* Shuts the session down (playbacks released) and frees it. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_live_game_destroy(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_session_id(LiberaLiveGameHandle game,
    uint64_t* outHigh, uint64_t* outLow);

/* Requests are numbered by *outRequest (the session is implied). Submission is acceptance only. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_create(LiberaLiveGameHandle game,
    const uint8_t* bytes, uint64_t count, const uint8_t* label, uint64_t labelLength, uint64_t* outRequest);
/* restart: 1 for the Restart policy (the only one applied); 0 asks to preserve state and is refused when applied. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_replace(LiberaLiveGameHandle game,
    LiberaLiveGameTarget target, const uint8_t* bytes, uint64_t count, uint32_t restart, uint64_t* outRequest);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_destroy(LiberaLiveGameHandle game,
    LiberaLiveGameTarget target, uint64_t* outRequest);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_finish(LiberaLiveGameHandle game,
    LiberaLiveGameTarget target, double seconds, uint64_t* outRequest);
/* NOT_READY until applied. The error text, if any, is copied to error (same copy rule) only when the completion is
   taken; pass a buffer large enough (256 bytes suffice for Core's messages; longer engine messages are cut). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_take_completion(LiberaLiveGameHandle game,
    uint64_t request, LiberaLiveGameCompletion* out, uint8_t* error, uint64_t errorCapacity, uint64_t* outErrorBytes);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_process(LiberaLiveGameHandle game,
    uint32_t limit);
/* Live instances: count, then each by index (0 .. count-1, valid until the next process/pump), and its label. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_instance_count(LiberaLiveGameHandle game,
    uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_instance(LiberaLiveGameHandle game,
    uint32_t index, LiberaLiveGameInstance* out, uint8_t* label, uint64_t labelCapacity, uint64_t* outLabelBytes);
/* The engine playback of a live target; NODE_NOT_FOUND when it is not live. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_find(LiberaLiveGameHandle game,
    LiberaLiveGameTarget target, uint64_t* outPlayback);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_attach_debug_draw(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_disconnect_debug_draw(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_close(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_shutdown(LiberaLiveGameHandle game);

/* The isolated spool endpoint: <root>/<engine in lower case>-<session>/. Its "asset-override" operation (#141)
   registers transferred packages in the process's asset override registry (liberafx/LbInteropAssetOverrides.h);
   engine must be the engine id the packages are exported for. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_open(LiberaLiveGameHandle game,
    const uint8_t* root, uint64_t rootLength, const uint8_t* engine, uint64_t engineLength, uint32_t processId);
/* Each frame: processes the session, answers the finished command, reads and submits the next. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_pump(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_close(LiberaLiveGameHandle game);
/* which: 0 the endpoint directory, 1 the last error. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_text(LiberaLiveGameHandle game,
    uint32_t which, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);

#ifdef __cplusplus
}
#endif

#endif
