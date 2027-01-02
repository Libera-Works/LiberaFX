#ifndef LIBERAFX_LIVE_PREVIEW_H
#define LIBERAFX_LIVE_PREVIEW_H

/* LIBERA FX C interface: the live preview library, liberafx_live_preview. It finds the LIBERA FX editor, checks it, connects,
   and brings what the author does into the engine. It is a library of its own, for an engine's editor and its development
   builds: a shipped game does not link it, and liberafx/LiberaFX.h does not include it.

   The engine keeps its own WebSocket with TLS. One session shows one effect:

     create -> discover (or connect_invitation) -> tick once a frame -> destroy

   Everything is called on one thread, and the callbacks run inside tick, disconnect and destroy, on that thread.
   Only check_certificate, socket_opened, socket_received and socket_closed may come from any thread. */

#include "liberafx/Base.h"

#ifndef LIBERA_LIVE_PREVIEW_API
#define LIBERA_LIVE_PREVIEW_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef struct LiberaLivePreview* LiberaLivePreviewHandle;

enum {
    LIBERA_LIVE_PREVIEW_DISCONNECTED = 0,
    LIBERA_LIVE_PREVIEW_SEARCHING = 1,
    LIBERA_LIVE_PREVIEW_CHOOSE = 2,       /* several editors run: show libera_live_preview_candidate, then select */
    LIBERA_LIVE_PREVIEW_CONNECTING = 3,
    LIBERA_LIVE_PREVIEW_CONNECTED = 4,
    LIBERA_LIVE_PREVIEW_RECONNECTING = 5  /* the connection was lost: waits, then asks the same editor again */
};

/* Why it is disconnected, or what the last attempt met. The engine words it for its user. */
enum {
    LIBERA_LIVE_PREVIEW_NO_PROBLEM = 0,
    LIBERA_LIVE_PREVIEW_NO_EDITOR = 1,           /* none runs on this PC */
    LIBERA_LIVE_PREVIEW_TOO_MANY_EDITORS = 2,    /* paste the connection of one instead */
    LIBERA_LIVE_PREVIEW_NO_DISCOVERY = 3,        /* only Windows can search: paste the connection */
    LIBERA_LIVE_PREVIEW_BAD_TEST_PIPE = 4,
    LIBERA_LIVE_PREVIEW_BAD_INVITATION = 5,
    LIBERA_LIVE_PREVIEW_OTHER_COMPUTER = 6,      /* the engine connects to this PC only */
    LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE = 7,   /* not the invited editor; never tried again by itself */
    LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT = 8,
    LIBERA_LIVE_PREVIEW_CONNECTION_LOST = 9,
    LIBERA_LIVE_PREVIEW_BAD_MESSAGE = 10         /* the editor sent something this version does not take */
};

enum {
    /* The engine's socket cannot show the certificate of its connection. The library then fetches the certificate from the
       editor and gives it to open, which must trust this one and no other. Without discovery the user pastes it too. */
    LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE = 1u,
    /* Refuse an invitation to another computer. */
    LIBERA_LIVE_PREVIEW_THIS_COMPUTER_ONLY = 2u
};

/* The longest message of the editor in bytes. The engine's socket must take one of this size and never needs room for more: what
   is longer comes in several messages, and the library puts them together. It refuses a longer one and ends the connection. */
enum { LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE = 1024 * 1024 };

/* Texts are UTF-8 with a NUL and are copied. */
typedef struct LiberaLivePreviewSettings {
    uint32_t structSize;
    uint32_t flags;                   /* LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE, _THIS_COMPUTER_ONLY */
    const char* engine;               /* the name in the hello: "Unreal" */
    /* How the editor sends packages to this engine: "unrealPackagePreview". NULL: it sends none, and the connection only answers
       questions (answerRequest). */
    const char* previewCapability;
    const char* const* capabilities;  /* what else it can do: "values", "statistics", "assets" ... */
    uint32_t capabilityCount;
    uint32_t reserved;
    const char* role;                 /* NULL: "editor"; "runtime" for a development build of the game */
    /* The next five may be NULL: left out of the hello. */
    const char* viewerName;
    const char* viewerId;             /* a UUID that stays the same for this viewer */
    const char* engineVersion;
    const char* platform;
    const char* renderer;             /* the engine's renderer id, as in its engine definition */
} LiberaLivePreviewSettings;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewValue {
    uint32_t componentCount; /* 0: this node has no value now */
    uint32_t reserved;
    double components[4];
} LiberaLivePreviewValue;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewCounter {
    const char* id; /* the counter ids of liberafx/engine/Host/LbStatistics.h */
    uint64_t value;
} LiberaLivePreviewCounter;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewGroup {
    const char* id;   /* the UUID of the Spawnable Group */
    const char* name;
    uint64_t rejected, limit;
    uint32_t memory; /* 1: left out for memory */
    uint32_t reserved;
} LiberaLivePreviewGroup;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewBox {
    const char* node; /* the UUID of the renderer's node */
    const char* renderer;
    uint32_t camera;
    uint32_t reserved;
    double minimum[3], maximum[3], nearMinimum[3], nearMaximum[3]; /* metres */
} LiberaLivePreviewBox;
/* Entries of several instances of the effect may follow each other: the library adds up counters and groups with the same id. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewStatistics {
    uint32_t structSize;
    uint32_t playing;                    /* 0: nothing plays; only the reports are read */
    uint32_t signalValuesPerFrame;       /* the largest limit of the instances */
    uint32_t counterCount, groupCount, boxCount, reportCount;
    uint32_t reserved;
    const LiberaLivePreviewCounter* counters;
    const LiberaLivePreviewGroup* groups;
    const LiberaLivePreviewBox* boxes;
    const char* const* reports;          /* the preview report of each instance, JSON as Core gives it */
} LiberaLivePreviewStatistics;

/* What the engine does. socket numbers one connection: it never comes twice. Every pointer is valid during the call only;
   what statistics points to must stay valid until that callback is called again. Members marked optional may be NULL. */
typedef struct LiberaLivePreviewEngine {
    uint32_t structSize;
    uint32_t reserved;
    void* user;

    /* Opens wss://host:port<path> without waiting. TLS 1.2 or later, no redirect. The upgrade request carries the header
       X-LiberaFx-Preview-Token with the token from check_certificate. certificatePem is NULL without NEEDS_CERTIFICATE. */
    LiberaResult(LIBERA_INTEROP_CALL* open)(void* user, uint64_t socket, const char* host, uint32_t port, const char* path,
        const char* certificatePem);
    /* Queues one text message. Anything but LIBERA_OK ends the connection. */
    LiberaResult(LIBERA_INTEROP_CALL* send)(void* user, uint64_t socket, const char* text, uint64_t length);
    /* After this the socket may still report; the library does not listen any more. */
    void(LIBERA_INTEROP_CALL* close)(void* user, uint64_t socket);

    /* Replaces the effect and plays it from the start to timeSeconds. When it cannot, it returns why and writes a message
       (NUL-terminated) to error; the connection stays, and the next package comes when the author changes something. */
    LiberaResult(LIBERA_INTEROP_CALL* acceptPackage)(void* user, const uint8_t* bytes, uint64_t byteCount, uint32_t playing,
        double playbackRate, double timeSeconds, char* error, uint64_t errorCapacity);
    /* The editor's play state and time, for libera_preview_clock_set_time. */
    LiberaResult(LIBERA_INTEROP_CALL* setPlayback)(void* user, uint32_t playing, double playbackRate, double timeSeconds);
    /* For libera_spawnable_host_apply_parameter_delta of every instance. */
    LiberaResult(LIBERA_INTEROP_CALL* applyParameters)(void* user, const char* json, uint64_t length);
    /* The author opened another effect: show nothing until the next package. */
    void(LIBERA_INTEROP_CALL* reset)(void* user);
    /* The connection is over: put back what the preview changed. Also called when a lost connection is not tried again. */
    void(LIBERA_INTEROP_CALL* ended)(void* user);

    /* One owner matrix for each instance to show, at most 64: 4x4, rows first, column vectors, effect space, metres. */
    LiberaResult(LIBERA_INTEROP_CALL* setInstances)(void* user, const double* matrices, uint32_t count);
    /* -1: as the game chooses. */
    void(LIBERA_INTEROP_CALL* setQuality)(void* user, int32_t tier);
    /* Metres for every camera; -1: each camera's own. */
    void(LIBERA_INTEROP_CALL* setLodDistance)(void* user, double metres);
    /* The Send button: fires these Signal nodes (16 bytes each) in every instance, at the editor's timeSeconds (-1: it did not
       say). */
    void(LIBERA_INTEROP_CALL* sendSignals)(void* user, const uint8_t* nodeIds, uint32_t count, double timeSeconds);

    /* Optional. The author's effect does not compile; the last package keeps playing. text has no NUL. */
    void(LIBERA_INTEROP_CALL* compileError)(void* user, const char* text, uint64_t length);
    /* Optional. The values the author watches: one entry for each node, and the time they are from. */
    void(LIBERA_INTEROP_CALL* readValues)(void* user, const uint8_t* nodeIds, uint32_t count, double* outTimeSeconds,
        LiberaLivePreviewValue outValues[]);
    /* Optional. */
    void(LIBERA_INTEROP_CALL* readStatistics)(void* user, LiberaLivePreviewStatistics* out);
    /* Optional. A question of the editor about the engine's assets, as JSON; answer now or later with libera_live_preview_send. */
    void(LIBERA_INTEROP_CALL* answerRequest)(void* user, const char* json, uint64_t length);
} LiberaLivePreviewEngine;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewStatus {
    uint32_t structSize;
    uint32_t state;           /* LIBERA_LIVE_PREVIEW_DISCONNECTED ... */
    uint32_t problem;         /* LIBERA_LIVE_PREVIEW_NO_PROBLEM ... */
    uint32_t candidateCount;  /* while state is CHOOSE */
    uint32_t attempt;         /* while state is RECONNECTING: the coming one, from 1 */
    uint32_t attemptCount;
    double secondsToAttempt;
    uint64_t programSequence; /* of the package that plays; 0 for none */
    uint64_t messageSequence; /* of the last package, time, parameters or compile error; in a callback: of this one */
} LiberaLivePreviewStatus;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLivePreviewCandidate {
    uint32_t structSize;
    uint32_t processId; /* 0 for a pipe of a test */
    char pipeName[104]; /* for select */
} LiberaLivePreviewCandidate;

/* The settings and the table are copied. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_create(const LiberaLivePreviewSettings* settings,
    const LiberaLivePreviewEngine* engine, LiberaLivePreviewHandle* out);
/* Disconnects first. Not from a callback, and no thread may still use the handle. */
LIBERA_LIVE_PREVIEW_API void LIBERA_INTEROP_CALL libera_live_preview_destroy(LiberaLivePreviewHandle preview);

/* Ends what runs and looks for the editors of this PC, in the next calls of tick. With one it connects. testPipe: NULL, or the pipe of
   a test, which need not be served by LiberaFx.exe; never take it from a project or a setting. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_discover(LiberaLivePreviewHandle preview,
    const char* testPipe);
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_candidate(LiberaLivePreviewHandle preview,
    uint32_t index, LiberaLivePreviewCandidate* out);
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_select(LiberaLivePreviewHandle preview,
    const char* pipeName);
/* What the user copied from the editor's Connections window. certificatePem: NULL, or the text of its certificate with
   NEEDS_CERTIFICATE. INVALID_ARGUMENT when it is not valid; what runs goes on then, and the status has the problem. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_connect_invitation(
    LiberaLivePreviewHandle preview, const char* invitation, uint64_t length, const char* certificatePem);
/* The user's own wish: ends everything, and nothing connects again by itself. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_disconnect(LiberaLivePreviewHandle preview);

/* Once a frame, with the seconds since the last call. Never waits. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_tick(LiberaLivePreviewHandle preview,
    double seconds);
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_status(LiberaLivePreviewHandle preview,
    LiberaLivePreviewStatus* out);
/* Sends an answer of the engine's own. NOT_READY without a connection. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_send(LiberaLivePreviewHandle preview,
    const char* text, uint64_t length);
/* Asks the editor for the whole package again. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_request_package(LiberaLivePreviewHandle preview);
/* The effect stopped with an error while it played: its report goes to the editor now, not within a second. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_effect_stopped(LiberaLivePreviewHandle preview);

/* ---- What the engine's socket reports, from any thread. A socket that is no longer the current one is INVALID_HANDLE. ---- */

/* During the TLS handshake: is this the certificate of the invited editor? DER, or the text that open got. Only then
   outToken gets the access token (64 characters and a NUL). Anything else: end the handshake and send nothing. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_check_certificate(LiberaLivePreviewHandle preview,
    uint64_t socket, const uint8_t* certificate, uint64_t byteCount, char outToken[65]);
/* The WebSocket is open. INVALID_ARGUMENT, and the connection ends, when no certificate was checked before. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_socket_opened(LiberaLivePreviewHandle preview,
    uint64_t socket);
/* One whole message of the socket; it is copied. BUSY: the queue is full, give the same message again later and read no further. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_socket_received(LiberaLivePreviewHandle preview,
    uint64_t socket, const uint8_t* bytes, uint64_t byteCount, uint32_t isText);
/* It could not be opened, or it is over. */
LIBERA_LIVE_PREVIEW_API LiberaResult LIBERA_INTEROP_CALL libera_live_preview_socket_closed(LiberaLivePreviewHandle preview,
    uint64_t socket);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_LIVE_PREVIEW_H */
