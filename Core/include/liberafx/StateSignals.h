#ifndef LIBERAFX_STATE_SIGNALS_H
#define LIBERAFX_STATE_SIGNALS_H

/* LIBERA FX C interface: the State Signal: the game learns that an effect is gone, hidden, shown, paused or goes on, with
   the ID that every Signal of the effect carries. No node sends it. */

#include "liberafx/Base.h"
#include "liberafx/Math.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* One per running game. Owner thread, between advances. */
typedef uint64_t LiberaStateSignalsHandle;

/* There may be more later: ignore a type or a reason that you do not know. */
enum {
    LIBERA_STATE_GONE = 0,   /* the only one with a reason; nothing with this ID comes after it */
    LIBERA_STATE_HIDDEN = 1, /* the whole effect is not drawn: by the game or by the budget */
    LIBERA_STATE_SHOWN = 2,
    LIBERA_STATE_PAUSED = 3, /* the effect's own time stands still: paused, or frozen by game tag */
    LIBERA_STATE_RESUMED = 4
};
enum {
    LIBERA_GONE_NONE = 0,
    LIBERA_GONE_ENDED = 1,       /* it ran out by itself, also after a Finish or a Stop with a Signal */
    LIBERA_GONE_STOPPED = 2,     /* a Stop, a Force, a Restart, another package */
    LIBERA_GONE_OWNER = 3,       /* the object, the level or the scene it was on */
    LIBERA_GONE_FAILED = 4,      /* it cannot go on */
    LIBERA_GONE_SWITCHED_OFF = 5 /* an instance only: quality, distance or the budget */
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaStateSignal {
    uint32_t structSize;
    uint32_t type;     /* LIBERA_STATE_* */
    uint32_t reason;   /* LIBERA_GONE_* */
    uint32_t reserved; /* 0 */
    uint64_t effectId;
    uint64_t instanceNumber; /* the instance that is gone, as in LiberaGameIoEvent; 0: the effect, with everything in it */
} LiberaStateSignal;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_create(LiberaStateSignalsHandle* outSignals);
/* Effects that still have it tell nothing more. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_release(LiberaStateSignalsHandle signals);
/* Whether somebody listens (not at first). Nothing is made while nobody does. Who comes later hears of a state that holds. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_set_heard(LiberaStateSignalsHandle signals, uint32_t heard);
/* Once per frame, after the advances, also in a paused game: finds what changed. Then give the game, in this order, all of
   next_state, the Signals of the effects (their own and the global ones) and all of next_gone. An effect that ends in a
   handler comes with the next call. OUT_OF_MEMORY or INSUFFICIENT_WORK: what is missing comes with the next call. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_collect(LiberaStateSignalsHandle signals);
/* The next Hidden, Shown, Paused or Resumed. Set structSize. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_next_state(
    LiberaStateSignalsHandle signals, LiberaStateSignal* outSignal, uint32_t* outHasSignal);
/* The next Gone. Set structSize. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_next_gone(
    LiberaStateSignalsHandle signals, LiberaStateSignal* outSignal, uint32_t* outHasSignal);
/* The effect with this ID; 0 once its Play is over. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_state_signals_find(
    LiberaStateSignalsHandle signals, uint64_t effectId, LiberaSpawnableHostHandle* outHost);

/* The ID of this Play. It is not used again while the program runs; a prepared host has a new one for each Play. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_effect_id(LiberaSpawnableHostHandle host, uint64_t* outId);
/* When a Play begins. 0: nowhere from now on, and nothing says so. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_state_signals(
    LiberaSpawnableHostHandle host, LiberaStateSignalsHandle signals);
/* What only the engine knows: the object that the effect is on is hidden; the engine does not advance the effect because the
   game paused it. They are told and change nothing else. Hidden or frozen by the game and hidden by the budget are known. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_owner_state(
    LiberaSpawnableHostHandle host, uint32_t ownerHidden, uint32_t paused);
/* The Play is over; for this LIBERA_GONE_* reason, if the host still runs: one that has stopped, ended or failed keeps that
   reason. Release or return the host after it. Without this call a host that still ran is LIBERA_GONE_OWNER. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_end_play(LiberaSpawnableHostHandle host, uint32_t reason);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaStateSignal) == 32 && offsetof(LiberaStateSignal, effectId) == 16);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_STATE_SIGNALS_H */
