#ifndef LIBERAFX_LIVE_H
#define LIBERAFX_LIVE_H

/* LIBERA FX C interface: Live Game, the preview connection and the execution debugger. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
// The invitation is exactly 32 lower-case ASCII hex digits plus NUL. Never
// persist it. Only standalone instances are supported by this adapter.
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_attach(LiberaInstance instance, const char* invitation);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_schedule(LiberaInstance instance, double time);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_finish(LiberaInstance instance,
    const LiberaBinding* bindings, uint32_t count, LiberaValue values[]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_debug_detach(LiberaInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_generation(LiberaSpawnableHostHandle host, uint64_t* outGeneration);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_attach(LiberaSpawnableHostHandle host,
    uint64_t generation, const uint8_t* container, LiberaGeneratorInstance instance, const char* invitation);
// 0: advance, 1: signal, 2: named signal, 3: Finish (time = its seconds), 4: notify end.
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_submit(LiberaSpawnableHostHandle host,
    uint8_t operation, double time, double frameDelta, const uint8_t* container,
    LiberaGeneratorInstance instance, const uint8_t* node, const char* name);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_poll(LiberaSpawnableHostHandle host, LiberaResult* outResult);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_debug_detach(LiberaSpawnableHostHandle host);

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
    LiberaResult(LIBERA_INTEROP_CALL* create)(void* user, const uint8_t* bytes, uint64_t count, uint32_t debugDraw,
        uint64_t* outPlayback, char* error, uint64_t errorCapacity);
    /* The playback joined the session or replaced another: show it. May be NULL. */
    void(LIBERA_INTEROP_CALL* commit)(void* user, uint64_t playback);
    /* seconds: the latest end from now; negative: no limit (libera_spawnable_host_finish). */
    LiberaResult(LIBERA_INTEROP_CALL* finish)(void* user, uint64_t playback, double seconds);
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
    LiberaResult result;       /* of the request */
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
    uint64_t request, LiberaLiveGameCompletion* out, uint8_t error[], uint64_t errorCapacity, uint64_t* outErrorBytes);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_process(LiberaLiveGameHandle game,
    uint32_t limit);
/* Live instances: count, then each by index (0 .. count-1, valid until the next process/pump), and its label. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_instance_count(LiberaLiveGameHandle game,
    uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_instance(LiberaLiveGameHandle game,
    uint32_t index, LiberaLiveGameInstance* out, uint8_t label[], uint64_t labelCapacity, uint64_t* outLabelBytes);
/* The engine playback of a live target; NODE_NOT_FOUND when it is not live. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_find(LiberaLiveGameHandle game,
    LiberaLiveGameTarget target, uint64_t* outPlayback);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_attach_debug_draw(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_disconnect_debug_draw(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_close(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_shutdown(LiberaLiveGameHandle game);

/* The isolated spool endpoint: <root>/<engine in lower case>-<session>/. Its "asset-override" operation (#141)
   registers transferred packages in the process's asset override registry (liberafx/Package.h);
   engine must be the engine id the packages are exported for. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_open(LiberaLiveGameHandle game,
    const uint8_t* root, uint64_t rootLength, const uint8_t* engine, uint64_t engineLength, uint32_t processId);
/* Each frame: processes the session, answers the finished command, reads and submits the next. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_pump(LiberaLiveGameHandle game);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_close(LiberaLiveGameHandle game);
/* which: 0 the endpoint directory, 1 the last error. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_text(LiberaLiveGameHandle game,
    uint32_t which, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);

enum {
    LIBERA_PREVIEW_FRAME_PROGRAM = 1,       /* payload: the package bytes */
    LIBERA_PREVIEW_FRAME_PLAYBACK = 2,      /* no payload; play state and rate */
    LIBERA_PREVIEW_FRAME_COMPILE_ERROR = 3, /* payload: UTF-8 message */
    LIBERA_PREVIEW_FRAME_CONTROL = 4,       /* payload: UTF-8 JSON, engine-defined */
    LIBERA_PREVIEW_FRAME_SCENE = 5          /* payload: UTF-8 parameter delta JSON */
};
enum { LIBERA_PREVIEW_FLAG_PLAYING = 1u };
enum { LIBERA_PREVIEW_ACCEPT = 0, LIBERA_PREVIEW_STALE = 1, LIBERA_PREVIEW_RESYNC = 2 };

/* payload points into the decoded buffer: valid while that buffer lives. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPreviewFrame {
    uint32_t structSize;
    uint32_t kind;  /* LIBERA_PREVIEW_FRAME_* */
    uint64_t sequence, baseSequence;
    double timeSeconds, playbackRate;
    uint32_t flags; /* LIBERA_PREVIEW_FLAG_* */
    uint32_t reserved;
    const uint8_t* payload;
    uint64_t payloadLength;
} LiberaPreviewFrame;

/* INVALID_BINARY for a malformed frame (bad header, length, UTF-8 or a field its kind does not allow). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_decode_frame(const uint8_t* data,
    uint64_t byteCount, LiberaPreviewFrame* outFrame);

/* Which frames to take: stale ones are dropped, resync means ask the editor for a fresh program. */
typedef uint64_t LiberaPreviewCursorHandle;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_create(LiberaPreviewCursorHandle* outCursor);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_release(LiberaPreviewCursorHandle cursor);
/* *outVerdict: LIBERA_PREVIEW_ACCEPT, _STALE or _RESYNC. validate changes nothing; commit records an accepted frame
   (call it after the adapter accepted the frame) and returns the same verdict. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_validate(LiberaPreviewCursorHandle cursor,
    const LiberaPreviewFrame* frame, uint32_t* outVerdict);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_commit(LiberaPreviewCursorHandle cursor,
    const LiberaPreviewFrame* frame, uint32_t* outVerdict);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_reset(LiberaPreviewCursorHandle cursor);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_cursor_state(LiberaPreviewCursorHandle cursor,
    uint64_t* outSequence, uint32_t* outHasProgram);

/* The engine side of a preview. Callbacks run on the calling thread with no library lock held, so they may call any
   libera_* function (a scene frame is usually libera_spawnable_host_apply_parameter_delta(json)). Return
   LIBERA_OK to accept the frame. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaPreviewLoadPackage)(void* context, const uint8_t* bytes,
    uint64_t byteCount, uint32_t playing, double playbackRate);
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaPreviewSetPlayback)(void* context, uint32_t playing,
    double playbackRate);
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaPreviewApplyParameterDelta)(void* context, const char* json,
    uint64_t length, uint32_t updateCount);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPreviewAdapter {
    uint32_t structSize;
    uint32_t supportsCurveDeltas;       /* 0: a scene frame with a curve is refused (UNSUPPORTED_BINARY) */
    uint32_t hasBuiltinSpriteMaterials; /* 0: program frames return NOT_READY until the materials exist */
    uint32_t reserved;
    LiberaPreviewLoadPackage loadPackage;
    LiberaPreviewSetPlayback setPlayback;
    LiberaPreviewApplyParameterDelta applyParameterDelta;
    void* context;
} LiberaPreviewAdapter;

/* Program, playback and scene frames go to the adapter (a scene frame's JSON is parsed and checked against the frame
   sequence first); compile-error and control frames are the engine's own: UNSUPPORTED_BINARY. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_dispatch(const LiberaPreviewFrame* frame,
    const LiberaPreviewAdapter* adapter);

/* The preview clock: a previewed effect follows the editor's times and nothing else. Each time that the editor sends ends a step of
   its own. Times are seconds since the start of the effect; the effect's is what it has stepped, also while a Fixed Step fills up. */
typedef uint64_t LiberaPreviewClockHandle;
enum {
    LIBERA_PREVIEW_CLOCK_DONE = 0,    /* nothing more in this engine frame */
    LIBERA_PREVIEW_CLOCK_RESTART = 1, /* the editor went back: start the effect again, then ask again with time 0 */
    LIBERA_PREVIEW_CLOCK_STEP = 2     /* advance by *outDelta, then ask again */
};
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_create(LiberaPreviewClockHandle* outClock);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_release(LiberaPreviewClockHandle clock);
/* The editor's time now. An earlier one than the last wins at once over what has not been played. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_set_time(LiberaPreviewClockHandle clock, double seconds);
/* steps, milliseconds: what this engine frame has done and spent so far. A long way is spread over several engine frames. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_next(LiberaPreviewClockHandle clock,
    double effectTimeSeconds, uint32_t steps, double milliseconds, uint32_t* outOrder, double* outDelta);
/* *outBehind: 1 while the effect has not reached the editor's time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_clock_is_behind(LiberaPreviewClockHandle clock,
    double effectTimeSeconds, uint32_t* outBehind);

/* A connection invitation copied from the tool's Connections panel. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaPreviewInvitation {
    uint32_t structSize;
    int32_t port;
    char host[256];                  /* NUL-terminated */
    char accessToken[65];            /* 64 hex digits */
    char certificateFingerprint[65]; /* 64 hex digits (SHA-256) */
    uint8_t reserved[2];
} LiberaPreviewInvitation;
/* INVALID_ARGUMENT with the reason in message (NUL-terminated, may be NULL) when it is not a valid invitation. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_parse_invitation(const char* json, uint64_t length,
    LiberaPreviewInvitation* outInvitation, char* message, uint64_t messageCapacity);

/* Whether a program can replace a playing root in place (live restart): OK, or UNSUPPORTED_BINARY when it has
   children, signals, destroy routes or Game I/O (create a new host then). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_validate_live_restart(const uint8_t* bytes,
    uint64_t byteCount);

/* Bounded validation for a host's transactional restart of current root-only LFXP packages (Unity uses it). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_session_validate_live_restart(
    const uint8_t* bytes, uint64_t byteCount);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_LIVE_H */
