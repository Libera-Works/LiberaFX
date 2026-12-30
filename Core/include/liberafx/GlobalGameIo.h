#ifndef LIBERAFX_GLOBAL_GAME_IO_H
#define LIBERAFX_GLOBAL_GAME_IO_H

/* LIBERA FX C interface: Global Game I/O: values and Signals the game gives to every effect at once, and Signals every
   effect sends to one place. */

#include "liberafx/Base.h"
#include "liberafx/GameIo.h"
#include "liberafx/Math.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* One store per running game. An effect world takes from it what the game did, once at the start of each advance.
   Threads: every libera_global_io_* function may be called from any thread at any time and never waits for an advance.
   All effects of one advance see the same values: those that held when it began. What is set or fired while effects are
   advancing belongs to the next advance.
   ids: 16 bytes in big-endian order, as every id here; the generated files of the project name them. */
typedef uint64_t LiberaGlobalIoHandle;

enum { LIBERA_GLOBAL_INPUT_PROPERTY = 0, LIBERA_GLOBAL_INPUT_SIGNAL = 1, LIBERA_GLOBAL_OUTPUT_SIGNAL = 2 };

/* A Signal an effect sent. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGlobalSignal {
    uint32_t structSize;
    uint32_t width;                 /* values used: 0 (a Signal without a value), 1, 2, 3, 4 or 16 */
    uint8_t id[16];
    LiberaSpawnableHostHandle host; /* 0: released since */
    double effectTime;
    double values[16];              /* effect coordinates, as LiberaGameIoEvent; a World Position is absolute */
    double position[3];             /* where it was sent, as LiberaGameIoEvent::position */
    uint32_t properties;            /* for libera_global_io_signal_property */
    uint32_t reserved;              /* 0 */
    uint64_t effectId;              /* as LiberaGameIoEvent has them; also when host is 0 */
    uint64_t instanceNumber;
} LiberaGlobalSignal;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGlobalIoStatistics {
    uint32_t structSize;
    uint32_t entries;            /* of the list, and what effects brought that is not in it */
    uint64_t waitingSignals;     /* sent by effects, not yet taken with libera_global_io_next_signal */
    uint64_t mostWaitingSignals; /* the most there ever were: the queue has no limit */
    uint64_t typeMismatches;     /* see libera_spawnable_host_global_io_mismatches; counts every effect that joined */
    uint64_t droppedProperties;  /* Signals that came without Output Properties: more than 1048576 numbers were unread */
    uint64_t droppedSignals;     /* Signals of the game lost to a world or an effect that was more than 1024 of them behind */
} LiberaGlobalIoStatistics;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_create(LiberaGlobalIoHandle* outGlobals);
/* Worlds and hosts that use it keep their values until they get another store or are released. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_release(LiberaGlobalIoHandle globals);
/* For the tools of an engine, when it imports or exports: makes the block that a game loads from the UTF-8 text of a project.lfxsettings.
   *outSize is always set. LIBERA_INVALID_ARGUMENT: message (may be null) names the entry that is wrong. LIBERA_INSUFFICIENT_WORK: capacity is
   smaller than *outSize, nothing is written; call it with 0 to get the size. Do not keep a block for another version of LIBERA FX: convert the
   list again. "LiberaFxConverter globals-list" writes the same bytes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_convert_list(const uint8_t* json, uint64_t byteCount,
    uint8_t block[], uint64_t capacity, uint64_t* outSize, char* message, uint64_t messageCapacity);
/* The project's list, a block of libera_global_io_convert_list; no JSON is read. Values the game has set stay, unless their type is another
   now. LIBERA_INVALID_ARGUMENT changes nothing, and message (may be null) says why. Without a list an effect's globals still work, with the
   initial values of its package. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_load_list(
    LiberaGlobalIoHandle globals, const uint8_t* block, uint64_t byteCount, char* message, uint64_t messageCapacity);
/* The axes and unit of the calls below with a spatial kind. Places that were set or fired before stay where they are in the
   host's world: they are converted again, but for Signals that an advance has taken. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_set_coordinate_basis(
    LiberaGlobalIoHandle globals, const LiberaCoordinateBasis* basis);
/* For tools: the id of a name of the list (LIBERA_GLOBAL_*; without regard to case). A game uses ids. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_find(
    LiberaGlobalIoHandle globals, const char* name, uint32_t kind, uint8_t outId[16]);
/* What the store knows of an id: its LIBERA_GLOBAL_* kind; its type (0 Float, 1 Vector2, 2 Vector3, 3 Vector4, 4 Color,
   5 Matrix, 6 Bool, 7 World Position, 255 a Signal without a value); whether the list has it, or only an effect; its name
   (UTF-8 and a final 0; outLength without it). With a capacity that does not hold both, INSUFFICIENT_WORK:
   everything but the name is there. A name of a list has at most 64. NODE_NOT_FOUND: neither the list nor an effect that joined has the id. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_describe(
    LiberaGlobalIoHandle globals, const uint8_t id[16], uint32_t* outKind, uint32_t* outType, uint32_t* outListed,
    char* name, uint64_t capacity, uint64_t* outLength);
/* spatialKind: as libera_spawnable_host_fire_game_signal_value: 0 position .. 5 transform, 7 rotation, 8 length in host
   coordinates, or LIBERA_SIGNAL_VALUE_NUMERIC. NODE_NOT_FOUND: no such global; INVALID_VALUE_TYPE: another width; NON_FINITE. Then nothing
   changes. A value holds for every effect, also those born later (in their first step), until it is set again. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_set_property(
    LiberaGlobalIoHandle globals, const uint8_t id[16], uint32_t spatialKind, const double* values, uint32_t width);
/* The value that holds: the last one set, or the initial one. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_get_property(
    LiberaGlobalIoHandle globals, const uint8_t id[16], uint32_t spatialKind, double values[16], uint32_t* outWidth);
/* Back to the initial value. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_clear_property(
    LiberaGlobalIoHandle globals, const uint8_t id[16]);
/* Once, to every listening effect of the next advance of each world, in call order and after the values. An effect that
   is frozen or not in that advance does not hear it. values NULL and width 0 for a Signal without a value. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_fire_signal(
    LiberaGlobalIoHandle globals, const uint8_t id[16], uint32_t spatialKind, const double* values, uint32_t width);
/* The next Signal the effects sent: in the order of the advances, of the frames in each, and of each effect's Signals.
   Set structSize. Take all of them each frame. A stopped effect takes back what it sent in no finished advance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_next_signal(
    LiberaGlobalIoHandle globals, LiberaGlobalSignal* outSignal, uint32_t* outHasSignal);
/* An Output Property of the effect that sent the Signal, as libera_spawnable_host_game_io_event_property gives it (values,
   results). Valid until the first advance of that effect's world after next_signal gave the Signal, also when the effect is
   gone by then. Pass the Signal as it was given. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_signal_property(
    LiberaGlobalIoHandle globals, const LiberaGlobalSignal* signal, const char* name, double values[16], uint32_t* outWidth);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_global_io_statistics(
    LiberaGlobalIoHandle globals, LiberaGlobalIoStatistics* out);

/* The store of every effect the world advances; 0: none, and they go back to their packages' values. Owner thread,
   between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_global_io(
    LiberaEffectWorldHandle world, LiberaGlobalIoHandle globals);
/* A frame of the game in which no effect of the world advances: its Signals pass by unheard. Without this an effect that starts
   later hears the newest of them. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_skip_global_signals(LiberaEffectWorldHandle world);
/* For a host that is advanced without a world. BUSY when its world has a store. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_global_io(
    LiberaSpawnableHostHandle host, LiberaGlobalIoHandle globals);
/* When the game resumes a paused host that is advanced without a world: the Signals of the pause pass by unheard. Without this
   it hears the newest of them at its next advance. Nothing to do for a host in a world with a store. Between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_skip_global_signals(LiberaSpawnableHostHandle host);
/* Global Output Signals reach the store with an advance. Those that a call of the game made (finish, a Signal) after the
   last advance of an effect go there with this. Between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_hand_over_global_signals(LiberaSpawnableHostHandle host);
/* *outUses = 1 when the effect has a global port. An engine makes its store for the first such effect. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_uses_global_io(
    LiberaSpawnableHostHandle host, uint32_t* outUses);
/* How many globals of this effect have another type in the store: they keep the package's value and hear and send nothing
   until the effect is exported again. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_global_io_mismatches(
    LiberaSpawnableHostHandle host, uint32_t* outCount);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaGlobalSignal) == 216 && offsetof(LiberaGlobalSignal, values) == 40 &&
    offsetof(LiberaGlobalSignal, effectId) == 200);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGlobalIoStatistics) == 48);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GLOBAL_GAME_IO_H */
