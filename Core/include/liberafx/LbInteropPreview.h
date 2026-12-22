#ifndef LIBERAFX_INTEROP_PREVIEW_H
#define LIBERAFX_INTEROP_PREVIEW_H

/* #139 the live preview protocol through the C ABI: the C view of liberafx/LbLivePreview.h (frame decoding and the
   sequence cursor) and liberafx/host/LbPackagePreviewContract.h (frame dispatch, the preview clock),
   liberafx/host/LbPreviewConnectionInvitation.h and Core/Source/Live/LbLivePackage.h (live restart).

   An engine preview reads WebSocket messages, decodes each into a frame, asks the cursor whether to take it,
   dispatches it to its adapter callbacks and commits it once the adapter accepted it. The transport stays the
   engine's. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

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

/* The preview clock: how to step a host toward the editor's time. Zero-initialize once per preview. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPreviewClock {
    double lastEditorTime;
    uint32_t hasEditorTime, reserved;
} LiberaPreviewClock;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPreviewStep {
    uint32_t structSize;
    uint32_t needsRestart; /* the editor went back in time: restart the host, then step */
    double stepDelta;
    uint32_t stepCount;    /* steps of stepDelta to take now (at most 120) */
    uint32_t reserved;
} LiberaPreviewStep;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_preview_time_step(LiberaPreviewClock* clock,
    double targetTimeSeconds, double currentHostTimeSeconds, uint32_t playing, LiberaPreviewStep* outStep);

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

#ifdef __cplusplus
}
#endif

#endif
