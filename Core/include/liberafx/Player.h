#ifndef LIBERAFX_PLAYER_H
#define LIBERAFX_PLAYER_H

/* LIBERA FX C interface: the playback of a running game: what start, stop, restart, finish, pause and an error do, the frame
   of all effects, and the order in which the game hears of them (docs/design/playback-object.md).

   A frame, on the thread that made the stage:
     libera_stage_add          for each player that ticks, with the seconds that are right for it
     libera_stage_begin_frame  gives the players that advance now; write their inputs to their hosts
     libera_stage_advance
     libera_stage_scopes       make and remove what you draw for Spawnable instances, then draw
     libera_stage_next_event   until there is none; call the game for each one. A handler may call everything here
     libera_stage_end_frame    also when a handler threw
   Do this in every frame of the game, also when nothing plays or the game is paused.

   Without these functions an engine can still advance hosts by itself (Playback.h), and then decides all this alone. */

#include "liberafx/Base.h"
#include "liberafx/GameIo.h"
#include "liberafx/GlobalGameIo.h"
#include "liberafx/Playback.h"
#include "liberafx/StateSignals.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* One for each running game: two games in one process have two. Its worlds (levels) are parts of its frames. */
typedef uint64_t LiberaStageHandle;
/* One for each component that plays effects. */
typedef uint64_t LiberaPlayerHandle;

enum {
    LIBERA_PLAY_IDLE = 0,     /* nothing plays */
    LIBERA_PLAY_LOADING = 1,  /* started, and libera_player_begin has not come yet */
    LIBERA_PLAY_PLAYING = 2,
    LIBERA_PLAY_ENDING = 3,   /* nothing new is emitted, what lives goes on */
    LIBERA_PLAY_FINISHED = 4, /* over by itself; the last values can be read */
    LIBERA_PLAY_FAILED = 5
};
/* There may be more later: ignore a kind that you do not know. */
enum {
    LIBERA_PLAYER_EVENT_STATE = 0,         /* state, reason: as LiberaStateSignal; needs somebody who listens there */
    LIBERA_PLAYER_EVENT_INSTANCE = 1,      /* lifecycle: a Spawnable instance began or ended */
    LIBERA_PLAYER_EVENT_SIGNAL = 2,        /* gameIo: an Output Signal */
    LIBERA_PLAYER_EVENT_PROPERTY = 3,      /* gameIo: a changed Output Property */
    LIBERA_PLAYER_EVENT_GLOBAL_SIGNAL = 4, /* global */
    LIBERA_PLAYER_EVENT_ERROR = 5,         /* result; libera_stage_event_message */
    LIBERA_PLAYER_EVENT_FINISHED = 6       /* reason: LIBERA_FINISHED_* */
};
enum { LIBERA_FINISHED_ENDED = 0, LIBERA_FINISHED_STOPPED = 1, LIBERA_FINISHED_FAILED = 2 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPlayerState {
    uint32_t structSize;
    uint32_t state;                 /* LIBERA_PLAY_* */
    uint32_t paused;
    uint32_t play;                  /* counts the plays of this player: 1 for the first */
    uint64_t effectId;              /* as libera_spawnable_host_effect_id: of the play that runs or ended last */
    LiberaSpawnableHostHandle host; /* that plays, or has finished and keeps its last values; 0: none */
    double effectTime;              /* stays after an end and an error; 0 after a stop */
    double realTime;
    LiberaResult lastResult;            /* of the last error; OK when the last play began without one */
    uint32_t reserved;
    uint64_t reserved2;
} LiberaPlayerState;

enum { LIBERA_GAME_CALL_SET_PROPERTY = 0, LIBERA_GAME_CALL_CLEAR_PROPERTY = 1, LIBERA_GAME_CALL_SEND_SIGNAL = 2 };
/* A call of the game with the name of an Input Property or an Input Signal. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGameCall {
    uint32_t structSize;
    uint32_t kind;          /* LIBERA_GAME_CALL_* */
    uint64_t name;          /* libera_name_id */
    const char* text;       /* of the name, UTF-8; NULL: the game gave the number alone */
    const double* values;   /* NULL without a value */
    uint32_t width;
    int32_t space;          /* the kind of a spatial value (libera_spawnable_host_fire_game_signal_value); -1: plain numbers */
    const uint8_t* package; /* that the component plays; NULL: none */
    uint64_t packageBytes;
} LiberaGameCall;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaStageOptions {
    uint32_t structSize;
    uint32_t withoutScopes;            /* 1: libera_stage_scopes is never called */
    LiberaStateSignalsHandle signals;  /* 0: nothing is told of Gone, Hidden, Shown, Paused, Resumed */
    LiberaGlobalIoHandle globals;      /* 0: global Signals are not told here. begin gives it to the hosts; the worlds need it by themselves */
} LiberaStageOptions;

/* How one player advances in this frame. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaStageAdd {
    LiberaPlayerHandle player;
    double delta;     /* its seconds: global slow motion, that of its object, or real time, as the engine has it */
    double timeScale; /* the speed of the component. Not finite or negative, as delta: the play fails */
    uint64_t scene;   /* reserved for an engine whose world has several scenes; else 0 */
    uint32_t flags;   /* LIBERA_FRAME_* */
    uint32_t reserved;
} LiberaStageAdd;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaStageItem {
    LiberaPlayerHandle player;
    uint64_t user;
    LiberaSpawnableHostHandle host;
    double time, delta; /* real seconds of the play after this frame, and of the frame */
    LiberaResult result; /* after advance. Not OK: the play has failed, except BUSY and NOT_READY: it goes on in the next frame */
    uint32_t play;
} LiberaStageItem;
/* A Spawnable instance that began or ended. slot: a small number for your array of what you draw; it is used again later. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaStageScope {
    LiberaPlayerHandle player;
    uint64_t user;
    uint32_t play, slot;
    uint32_t began;    /* 0: ended */
    uint32_t reserved;
    LiberaSpawnableHostEvent event;
} LiberaStageScope;

/* host is good until the next libera_stage_begin_frame with the same world, also when the handler or an error has ended the play, or
   the player is released; it is not yours. In the next frame ask the new event. An ERROR has none: libera_stage_event_message. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPlayerEvent {
    uint32_t structSize;
    uint32_t kind;             /* LIBERA_PLAYER_EVENT_* */
    LiberaPlayerHandle player; /* 0: released since, or a host that no player has */
    uint64_t user;             /* what libera_player_create got; 0 with player 0 */
    uint64_t effectId, instanceNumber; /* as LiberaGameIoEvent has them */
    uint32_t play;             /* the play that the event belongs to */
    uint32_t state, reason;    /* STATE: LIBERA_STATE_*, LIBERA_GONE_*. FINISHED: reason */
    uint32_t playsAgain;       /* FINISHED: a handler has started it again, so do not hide or destroy the object */
    LiberaResult result;       /* ERROR */
    uint32_t reserved;
    LiberaSpawnableHostHandle host;     /* SIGNAL, PROPERTY: who sent it, for the names of its ports; see below */
    LiberaGameIoEvent gameIo;           /* SIGNAL, PROPERTY. Only the member of the kind is written */
    LiberaGlobalSignal global;          /* GLOBAL_SIGNAL */
    LiberaSpawnableHostEvent lifecycle; /* INSTANCE */
} LiberaPlayerEvent;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_create(const LiberaStageOptions* options, LiberaStageHandle* outStage);
/* The globals, for a game that makes them only for its first effect with one: before the begin of that effect. 0: none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_set_globals(LiberaStageHandle stage, LiberaGlobalIoHandle globals);
/* Whose play has this effectId. 0: nobody's, or the play is over. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_find_player(
    LiberaStageHandle stage, uint64_t effectId, LiberaPlayerHandle* outPlayer);
/* Release its players first (BUSY). Also allowed inside a handler: the calls after it return INVALID_HANDLE. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_release(LiberaStageHandle stage);

/* user: what you know the component by; it comes back with every event. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_create(
    LiberaStageHandle stage, uint64_t user, LiberaPlayerHandle* outPlayer);
/* The object is gone. Its Gone comes with the next frame or the end of this one; nothing else is told of it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_release(LiberaPlayerHandle player);
/* Whom the game listens to: 1 << LIBERA_PLAYER_EVENT_* for INSTANCE, SIGNAL, PROPERTY, ERROR and FINISHED. The others are not
   made. Nothing is heard at first. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_set_heard(LiberaPlayerHandle player, uint32_t kinds);

/* Start: what plays goes on, and a pause ends. needsHost 1: a new play has begun and is Loading. Make its host, set what it needs
   before its first step, and call libera_player_begin; or call libera_player_fail; or come back later, when a library is there.
   Restart: libera_player_stop, then this. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_play(LiberaPlayerHandle player, uint32_t* outNeedsHost);
/* Gives the player its host, for good, also when the call fails: do not release it. The effect takes its first step here, without
   time; what it sends comes with the next frame. While another effect plays, this one takes its place as a new play.
   INVALID_HANDLE: no such player or host; the host stays yours. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_begin(LiberaPlayerHandle player, LiberaSpawnableHostHandle host);
/* What only the engine finds wrong, also while it plays. The error and the end come with the frame. Returns why. message: UTF-8,
   or NULL for the name of the result; NOT_READY without one: the effect has no package. INVALID_ARGUMENT: nothing plays. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_fail(LiberaPlayerHandle player, LiberaResult why, const char* message);
/* signalName NULL or empty, or a Signal that nothing in the effect hears: over at once, and its waiting Signals are dropped. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_stop(LiberaPlayerHandle player, const char* signalName);
/* As libera_spawnable_host_finish. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_finish(LiberaPlayerHandle player, double seconds);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_set_paused(LiberaPlayerHandle player, uint32_t paused);
/* The game has marked the object for deletion: nothing more is told of it but its Gone, after libera_player_release. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_drop_events(LiberaPlayerHandle player);
/* 1: a debugger holds the host and steps it by itself; the player stays out of the frames until 0, and libera_stage_gather takes out
   what those steps bring. The steps take the values and Signals of the Global Game I/O. 0: the play goes on from the time that the
   host has reached; it hears no Signal twice. BUSY while the host is in an advance or a debug job runs. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_hold(LiberaPlayerHandle player, uint32_t on);
/* Set structSize. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_state(LiberaPlayerHandle player, LiberaPlayerState* outState);
/* UTF-8 with a trailing NUL, cut to capacity; outByteCount: its whole length without the NUL. Empty: the last play had no error. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_last_error(
    LiberaPlayerHandle player, char* destination, uint64_t capacity, uint64_t* outByteCount);

/* The result that a playing effect would give, for a call that comes before: a name the effect does not have, a value it cannot take.
   Without a package the effect is not known yet, and only the value is looked at. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_call_check(const LiberaGameCall* call);
/* A call of the game returned why. If that is a mistake in the call, here is the text for the log, once per play, call, name and result;
   put the object and the effect before it. Else it is empty: the log has it already, nothing plays, or a limit is reached. Such a mistake ends nothing and raises no ERROR. player 0: the
   component has not played yet, so there is always a sentence. UTF-8 with a trailing NUL, cut to capacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_player_refused(LiberaPlayerHandle player, const LiberaGameCall* call,
    LiberaResult why, char* destination, uint64_t capacity, uint64_t* outByteCount);

/* NOT_READY: it does not advance now: nothing plays, it loads, it is paused or held, or it is in this frame already. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_add(
    LiberaStageHandle stage, LiberaEffectWorldHandle world, const LiberaStageAdd* add);
/* worldDelta: the seconds by which the World Fields age. The items stand in the order in which the plays began, belong to the
   library and hold until the next begin_frame or begin_step. A frame that was not ended is ended first; what it had still to tell
   comes before everything else. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_begin_frame(LiberaStageHandle stage, LiberaEffectWorldHandle world,
    double worldDelta, const LiberaStageItem** outItems, uint32_t* outCount);
/* Steps by hand: only these players, also paused ones, each once; then the same calls as in a frame. Inside a handler too: then
   next_event has nothing until that handler has returned, and what the step brings comes at the end of the list. BUSY: also from
   begin_frame or begin_step until the engine asks for events, as it still reads those items. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_begin_step(LiberaStageHandle stage, LiberaEffectWorldHandle world,
    const LiberaPlayerHandle* players, uint32_t playerCount, double delta, uint32_t flags,
    const LiberaStageItem** outItems, uint32_t* outCount);
/* On any thread that owns the world (libera_effect_world_claim_owner_thread). Other calls of the library wait meanwhile.
   Not OK: the world took none of the players, and no play has changed. Once for each begin_frame or begin_step; NOT_READY: again. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_advance(LiberaStageHandle stage);
/* For a player on hold, after each step that its debugger has made: takes out what the host has to tell, with the Output Properties of
   its Signals, and moves the clock of the player. It is told by the next list of events, before the Signals of that frame; from a
   handler, by the list that is told now. An effect that this step has ended is over, and its end is told, with that list too. No time
   passes in a world. Then ask for the scopes of the player. An error of the step is yours to say: libera_player_fail, after this call.
   Do not begin such a step inside a handler: the Signals that wait there still read the host.
   NOT_READY: not on hold, or nothing plays. BUSY: the stage advances, or a debug job still runs (libera_spawnable_debug_poll). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_gather(LiberaStageHandle stage, LiberaPlayerHandle player);
/* The Spawnable instances that began and ended since the last call, in this order; one that did both is left out. player: also
   what a call of the game has ended just now (a Force); else 0. They belong to the library until the next call of the stage. When
   a play is over, all its scopes are, without a word here. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_scopes(
    LiberaStageHandle stage, LiberaPlayerHandle player, const LiberaStageScope** outScopes, uint32_t* outCount);
/* Set structSize. In this order, each line through the players in the order in which their plays began: plays that were over before
   the frame (ERROR, Gone, FINISHED); Hidden, Shown, Paused, Resumed; INSTANCE, then SIGNAL and PROPERTY of each player;
   GLOBAL_SIGNAL; plays that ended in this frame or in a handler, and single instances that are gone. What a handler of ERROR, Gone
   or FINISHED ends comes in the next frame. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_next_event(
    LiberaStageHandle stage, LiberaPlayerEvent* outEvent, uint32_t* outHasEvent);
/* Of the SIGNAL or GLOBAL_SIGNAL that next_event gave last: an Output Property as it was then; as
   libera_spawnable_host_game_io_event_property. The second takes the number of the name (libera_name_id). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_event_property(
    LiberaStageHandle stage, const char* name, double values[16], uint32_t* outWidth);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_event_property_by_id(
    LiberaStageHandle stage, uint64_t name, double values[16], uint32_t* outWidth);
/* The text of the ERROR that next_event gave last; as libera_player_last_error. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_event_message(
    LiberaStageHandle stage, char* destination, uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_stage_end_frame(LiberaStageHandle stage);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaPlayerState) == 64 && offsetof(LiberaPlayerState, effectId) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaStageOptions) == 24 && sizeof(LiberaStageAdd) == 40 && sizeof(LiberaStageItem) == 48);
LIBERA_INTEROP_ASSERT(sizeof(LiberaStageScope) == 104 && offsetof(LiberaStageScope, event) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaPlayerEvent) == 568 && offsetof(LiberaPlayerEvent, gameIo) == 72 &&
    offsetof(LiberaPlayerEvent, global) == 280 && offsetof(LiberaPlayerEvent, lifecycle) == 496);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_PLAYER_H */
