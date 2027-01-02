#ifndef LIBERAFX_GAME_IO_H
#define LIBERAFX_GAME_IO_H

/* LIBERA FX C interface: What the game feeds an effect and gets back: properties, signals, frame inputs, game tags, events. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* #257: how many signal firings with a value (root and instance together) the effect accepts between two advances,
   1 to 65536 (default 256, the platform profile's signalValuesPerFrame). The next returns LIBERA_QUEUE_REJECTED and is
   counted (LIBERA_STATISTICS_SIGNAL_VALUE_REJECTS). Firings are not queued: a larger limit costs no memory. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_signal_values_per_frame(
    LiberaSpawnableHostHandle host, uint32_t limit);
/* #263: the limit in use (what an engine shows next to LIBERA_STATISTICS_SIGNAL_VALUE_REJECTS). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_signal_values_per_frame(
    LiberaSpawnableHostHandle host, uint32_t* outLimit);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableSignalInputBinding {
    uint8_t containerId[16];
    uint8_t signalTypeId[16];
    LiberaGeneratorPool pool;
    uint8_t proxyNodeId[16];
    uint8_t signalNodeId[16];
} LiberaSpawnableSignalInputBinding;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGameIoEvent {
    uint8_t containerId[16];
    uint64_t instanceId;
    uint32_t portIndex;
    uint8_t kind, width, isColor, reserved;
    double values[16];
    /* #290: where an Output Signal was sent, absolute effect coordinates: its Position pin, else the place of the
       Spawnable Group instance it came from (its Instance Matrix), else the effect's place. 0 for a property. */
    double position[3];
    uint32_t properties; /* for libera_spawnable_host_game_io_event_property */
    uint32_t reserved2;  /* 0 */
    /* libera_spawnable_host_effect_id of the sender, and the instance in it that sent an Output Signal: its number counts
       over all groups of the effect, unlike instanceId, and stays with the Signal on its way out of the groups. 0: the effect. */
    uint64_t effectId, instanceNumber;
} LiberaGameIoEvent;
/* Configure Game I/O once after instance creation; port descriptors are read
   from the validated bytecode and copied into the owner-thread facade. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_configure(
    LiberaInstance instance, uint32_t eventCapacity,
    const uint8_t containerId[16], uint64_t instanceId);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_set_property(
    LiberaInstance instance, const char* name, const double* values, uint32_t width);
/* Matrix values are 16 row-major doubles, matching Matrix Compose row order.
   The Owner Matrix is a 3x4: 12 row-major doubles (rows 0-2, translation at 3, 7, 11; #144 stage 5).
   Set Owner Matrix after configure and before start; it may be updated between frames. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_set_owner_matrix(
    LiberaInstance instance, const double values[12]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_start(
    LiberaInstance instance, double time, const uint8_t onStartNodeId[16], uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_update(
    LiberaInstance instance, double time);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_fire_signal(
    LiberaInstance instance, const char* name, double time, uint32_t instructionBudget);
/* #196: fires an Input Signal that carries a value (width = its Value type's: 1, 2, 3, 4 or 16, effect
   coordinates). The value is written first, so the work the signal starts reads this firing's value. A valued
   signal needs its value and a signal without one takes none (LIBERA_INVALID_VALUE_TYPE otherwise). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_fire_signal_value(
    LiberaInstance instance, const char* name, const double* values, uint32_t width, double time,
    uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_publish_properties(LiberaInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_io_next_event(
    LiberaInstance instance, LiberaGameIoEvent* outEvent, uint32_t* outHasEvent);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal(
    LiberaSpawnableHostHandle host, const char* name);
/* #196: fires a valued Input Signal. kind is a spatial kind (0 position .. 5 transform, 7 rotation, 8 length, as
   set_game_spatial_property: host coordinates, converted once by the coordinate basis) or
   LIBERA_SIGNAL_VALUE_NUMERIC (the values as they are: effect coordinates, colours, scalars).
   Two firings in one frame each keep their own value, in call order. */
#define LIBERA_SIGNAL_VALUE_NUMERIC 0xFFFFFFFFu
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_value(
    LiberaSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width);
/* Writes a root Input Property; the next step reads it. Accepted from the creation on, so the start step (a burst at
   time 0) already sees it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_property(
    LiberaSpawnableHostHandle host, const char* name, const double* values, uint32_t width);
/* Reads a root property in effect coordinates (a name belongs to one port only). An Input Property: the value that holds
   now, the game's or else the package's. An Output Property: the last completed step's; LIBERA_NOT_READY before the
   start step. LIBERA_NOT_READY once stopped; a finished effect still answers. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_game_property(
    LiberaSpawnableHostHandle host, const char* name, double values[16], uint32_t* outWidth);
/* A root Input Property goes back to the value of the placed effect (set_start_game_property) or else the package's Initial
   value; the next step reads it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_clear_game_property(
    LiberaSpawnableHostHandle host, const char* name);
/* #424: the value that this placed effect gives an Input Property in place of the package's Initial value. It holds until the
   game sets one, and clear_game_property goes back to it. values NULL: the package's again. For the properties that
   libera_package_read_game_io_port calls SETTABLE; LIBERA_INVALID_VALUE_TYPE for another width or a place in the world. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_start_game_property(
    LiberaSpawnableHostHandle host, const char* name, const double* values, uint32_t width);
/* Instance ports are distinct from shared root Game I/O. Acquire generation
   for a live (container,instance) target; include it in all subsequent calls.
   Values are 1..4 lanes or a row-major 16-lane matrix. Set takes effect at the
   next evaluation; get reads the last completed evaluation. Signals deliver
   only to this instance. Output signals use next_game_io_event with nonzero
   containerId/instanceId; resolve their portIndex using the instance name API.
   Owner-thread only; no implicit broadcast or cross-host fallback. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_target(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, uint64_t* outGeneration);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_instance_property(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const char* name, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_instance_property(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const char* name, double values[16], uint32_t* outWidth);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const char* name);
/* #196: an Instance Input Signal with a value; kind as fire_game_signal_value. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal_value(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const char* name, uint32_t kind, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_instance_game_io_port_name(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint32_t index,
    uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_spatial_property(
    LiberaSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width);
/* What waits in host for the game: 1 next_event has something, 2 next_game_io_event has something (or closes a step), 4 global
   Output Signals wait for hand_over. 0: none of these calls would do anything, so an engine can leave the effect alone. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_deliveries(LiberaSpawnableHostHandle host, uint32_t* outMarks);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_next_game_io_event(
    LiberaSpawnableHostHandle host, LiberaGameIoEvent* outEvent, uint32_t* outHasEvent);
/* An Output Property as it was at the end of the step in which the event's Output Signal was sent: get_game_property
   answers for the last step of an advance, which may be a later one. For an Instance Output Signal: an Instance Output
   Property of that instance. For a Signal that came out of a Spawnable Group: what the group gives is of the instance that
   sent it. Effect coordinates, a World value absolute. Valid until the host's first advance after next_game_io_event gave
   the event, also after a Stop; an event that waits in the queue keeps its values.
   NODE_NOT_FOUND: no such Output Property. NOT_READY: the host has advanced since. QUEUE_REJECTED: too many Signals with
   properties were unread (65536 numbers, LIBERA_STATISTICS_SIGNAL_PROPERTY_DROPS). INVALID_ARGUMENT: not the event of an
   Output Signal. Pass the event as it was given, to the same host. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_io_event_property(
    LiberaSpawnableHostHandle host, const LiberaGameIoEvent* event, const char* name, double values[16], uint32_t* outWidth);
/* The names that this effect's Output Signal events can have: the effect's own, then those of its Spawnable Groups'
   instances, each once, separated by '\n' (UTF-8, no trailing NUL). Global Output Signals are not among them. Query and
   short buffers as below. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_output_signal_names(
    LiberaSpawnableHostHandle host, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* The warning of a run without a graphics device, where every value that comes back from the GPU stays "nothing" (World
   Field, Fluid Field, Particle Field, Scene Depth): it names these values and the Output Signals and Properties that may
   carry them (UTF-8, no trailing NUL). No bytes: this effect's CPU side reads none. Reads the package: ask once per
   effect. Query and short buffers as below. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_no_graphics_warning(
    LiberaSpawnableHostHandle host, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* Copies a root Game I/O port name as strict UTF-8 without a trailing NUL.
   Query with destination=NULL/capacity=0; short buffers are left unchanged and
   return INSUFFICIENT_WORK with the required byte count. Invalid indices return
   INVALID_ARGUMENT. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_game_io_port_name(
    LiberaSpawnableHostHandle host, uint32_t index, uint8_t destination[],
    uint64_t capacity, uint64_t* outByteCount);

typedef struct LiberaFrameInputs* LiberaFrameInputsHandle;

/* QueueRejected: drain events and advance again at the same time, at most this many times. */
enum { LIBERA_QUEUE_REJECTED_RETRIES = 16 };
enum { LIBERA_DISCONTINUITY_REATTACH = -1, LIBERA_DISCONTINUITY_TELEPORT = -2, LIBERA_DISCONTINUITY_CAMERA_CUT = -3 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFrameInputSettings {
    uint32_t structSize;
    uint32_t detectReattach;          /* default 1 */
    uint32_t cameraCutDiscontinuity;  /* default 1 */
    uint32_t reserved;
    double cameraCutDistance;         /* metres, default 10; 0 off */
    double teleportDistance;          /* metres, default 0 (off) */
} LiberaFrameInputSettings;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCameraSample {
    uint32_t structSize;
    uint32_t valid;
    uint32_t engineCut;   /* the engine reported a cut */
    uint32_t reserved;
    uint64_t camera;      /* which camera this is: another one than in the last frame is a cut; 0: not known */
    double transform[16];
    double projection[4]; /* mode 0 perspective / 1 orthographic, vertical FOV (radians) or height, aspect, near */
} LiberaCameraSample;

/* The main light of the engine's scene, for the Scene Light card (#529) and for a lit Fluid 3D (libera_fluid3d_light). Colours are
   linear: what a white matte surface that faces the light shows. */
typedef struct LiberaSceneLight {
    uint32_t known;   /* 1 towards and sun, 2 ambient, 3 both; what is not known comes from the fluid's own light */
    float towards[3]; /* to the light, along the world's axes (any length) */
    float sun[3];     /* 0 0 0: the scene has no directional light */
    float ambient[3]; /* the light from all around (a fluid only) */
} LiberaSceneLight;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_create(LiberaFrameInputsHandle* out);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_frame_inputs_destroy(LiberaFrameInputsHandle inputs);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_settings(
    LiberaFrameInputsHandle inputs, const LiberaFrameInputSettings* settings);
/* A new playback: the next frame only primes the detection. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_reset(LiberaFrameInputsHandle inputs);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_begin_frame(LiberaFrameInputsHandle inputs);
/* view: UTF-8 name ("Game" for the default view), viewLength bytes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_camera(
    LiberaFrameInputsHandle inputs, const uint8_t* view, uint64_t viewLength, const LiberaCameraSample* sample);
/* #593: the same with the number of the view's name (libera_shared_name), without a lock. 0: nothing happens. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_camera_by_id(
    LiberaFrameInputsHandle inputs, uint64_t view, const LiberaCameraSample* sample);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_owner(
    LiberaFrameInputsHandle inputs, const double transform[16], uint64_t parentIdentity);
/* #529: the scene's main light, in every frame in which libera_frame_inputs_needs_light says so. Without it, and without a light in the
   scene, the card shows Color 0 0 0 and Direction 0 1 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_light(
    LiberaFrameInputsHandle inputs, const LiberaSceneLight* light);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_report_discontinuity(
    LiberaFrameInputsHandle inputs, int32_t kind);
/* The same with the owner's transforms before and after the jump given. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_report_jump(
    LiberaFrameInputsHandle inputs, const double previous[16], const double next[16], int32_t kind);
/* Writes the camera views, Owner Matrix and discontinuity ports into host. Publishing twice in one frame writes the
   same values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_publish(
    LiberaFrameInputsHandle inputs, LiberaSpawnableHostHandle host);
/* One frame (liberafx::host::advanceFrame): publish, advance with the QueueRejected retry, then drain. drain runs
   outside the library's lock, so it may call any function here (pop events, spawn, release); it returns nonzero to
   go on and 0 to stop. drain may be null when the caller drains on its own (no retry then). */
typedef int32_t(LIBERA_INTEROP_CALL* LiberaDrainEvents)(void* user);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_advance(LiberaFrameInputsHandle inputs,
    LiberaSpawnableHostHandle host, double time, double frameDelta, LiberaDrainEvents drain, void* user);
/* The camera views host's package reads, as UTF-8 names separated by '\n' ("Game" first when read); empty when
   none. Copy rules as elsewhere: destination NULL / capacity 0 queries the size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_camera_views(
    LiberaSpawnableHostHandle host, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* *outNeeded = 1 when the Game view's camera changes something in host's package: it reads the camera, or its cuts through an
   owner discontinuity. 0: libera_frame_inputs_set_camera need not be called for it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_needs_game_camera(
    LiberaSpawnableHostHandle host, uint32_t* outNeeded);
/* *outNeeded = 1 when host's package reads the light of the scene (#529). 0: do not look for it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_needs_light(
    LiberaSpawnableHostHandle host, uint32_t* outNeeded);
/* What this frame decided: *outCut for view, and whether a discontinuity (and which kind) was published. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_state(LiberaFrameInputsHandle inputs,
    const uint8_t* view, uint64_t viewLength, uint32_t* outCut, uint32_t* outDiscontinuity, int32_t* outDiscontinuityKind);
/* *outPutElsewhere = 1 when the game put the owner somewhere else in this frame: it said so, or the distance is one that it calls a teleport.
   Nothing that is drawn has moved then, for motion vectors (#573). 0 when the owner only got another parent, and for a camera's cut. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_put_elsewhere(LiberaFrameInputsHandle inputs, uint32_t* outPutElsewhere);

/* The GPU emission window of one scope (scope kind / container / instance as elsewhere in the C ABI) for the step
   (stepStart, now]: *outOpen = 0 once the step starts at or after the scope's emission end; *outSeconds of births. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_emission_window(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16], uint64_t instanceId,
    double stepStart, double scopeStart, double now, uint32_t* outOpen, double* outSeconds);

typedef struct LiberaTagContainer {
    const char* const* tags; /* may be NULL when count is 0 */
    uint32_t count;
} LiberaTagContainer;

/* LiberaInstanceOptions.flags. The first three say that the field of that name is set. */
enum {
    LIBERA_INSTANCE_SEED = 1,
    LIBERA_INSTANCE_TIME_SCALE = 2,
    LIBERA_INSTANCE_BUDGET_PRIORITY = 4,
    LIBERA_INSTANCE_HIDDEN = 8, /* starts hidden (libera_spawnable_host_set_hidden) */
    LIBERA_INSTANCE_FROZEN = 16 /* starts frozen (libera_spawnable_host_set_frozen) */
};

/* size: sizeof(LiberaInstanceOptions) of the caller. gameTags is required (count may be 0); a size that ends right after
   it means that everything else keeps its default, and nothing past size is read. */
typedef struct LiberaInstanceOptions {
    uint32_t size;
    LiberaTagContainer gameTags;
    uint32_t flags;         /* LIBERA_INSTANCE_*; an unknown one is LIBERA_INVALID_ARGUMENT */
    uint32_t seed;          /* as libera_spawnable_host_set_seed */
    double timeScale;       /* as libera_spawnable_host_set_time_scale; 0 stands still */
    int32_t budgetPriority; /* as libera_spawnable_host_set_budget_priority */
    uint32_t reserved;      /* 0 */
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

/* libera_spawnable_host_pool_acquire, then the instance's options. When one is refused no instance is taken. */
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
/* At most one of STOPPED, ENDING and FINISHED is set. */
enum {
    LIBERA_GAME_STATE_HIDDEN = 1,         /* by the game */
    LIBERA_GAME_STATE_FROZEN = 2,
    LIBERA_GAME_STATE_DISPLAY_HIDDEN = 4, /* by the game, the budget or an Effect Warmup that goes on: build and draw nothing */
    LIBERA_GAME_STATE_STOPPED = 8,        /* Stop, or a Stop that killed it: release its engine resources */
    LIBERA_GAME_STATE_ENDING = 16,        /* nothing new is emitted; what is alive finishes */
    LIBERA_GAME_STATE_FINISHED = 32       /* ended by itself or by Finish; its last values stay readable */
};
/* outFlags: LIBERA_GAME_STATE_*. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_game_state(
    LiberaSpawnableHostHandle host, uint32_t* outFlags);
/* signal NULL or "": kill at once. Otherwise: the effect has an input Signal of that name (without a value) -> it is
   sent once (LIBERA_STOP_SIGNALLED; again while it ends: LIBERA_STOP_ALREADY_SIGNALLED) and the effect decides; no
   such Signal -> killed. An effect that is already over: LIBERA_OK and LIBERA_STOP_ALREADY_SIGNALLED. */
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
    LiberaEffectWorldHandle world, const LiberaTagQuery* query, LiberaSpawnableHostHandle outHosts[], uint32_t capacity,
    uint32_t* outCount);
/* operation: LIBERA_GAME_TAG_*; signal: the Stop's Signal name (ignored otherwise). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_apply_game_tags(
    LiberaEffectWorldHandle world, const LiberaTagQuery* query, uint32_t operation, const char* signal,
    LiberaGameTagResult* outResult);

/* #593: a name as a number, so that a call of every frame hands over no text. Get the number once and keep it: it needs no
   effect, is the same for every effect, engine and run, and stays right when a package is loaded again. Not for a file: a
   later version may calculate it in another way. name: UTF-8 of length bytes without a NUL; 0 for no text ("no name"). */
LIBERA_INTEROP_API uint64_t LIBERA_INTEROP_CALL libera_name_id(const char* name, uint64_t length);
/* The number of a name that effects and the game share: a World Field tag, a Point Set or one of its attributes, a slot, a
   Render View. The same number as libera_name_id, and the name is registered: when another text already has the number, this
   one is refused. It gets 0, so it connects to nothing, and the messages of the hosts
   (libera_spawnable_host_point_set_message) tell both once. Any thread. It takes a lock: once for each name, or when it
   changed, not in every frame. The library keeps the text until it is unloaded. */
LIBERA_INTEROP_API uint64_t LIBERA_INTEROP_CALL libera_shared_name(const char* name, uint64_t length);
/* The calls above by number. Each does what the one by name does, which makes the number and calls this one. 0 or a number
   that the effect has no port for: as an unknown name (LIBERA_NODE_NOT_FOUND; the Stop kills). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_spatial_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, uint32_t kind, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_game_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, double values[16], uint32_t* outWidth);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_clear_game_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_value_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, uint32_t kind, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_instance_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, uint64_t nameId, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_instance_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, uint64_t nameId, double values[16], uint32_t* outWidth);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, uint64_t nameId);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_instance_signal_value_by_id(
    LiberaSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, uint64_t nameId, uint32_t kind, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_stop_with_signal_by_id(
    LiberaSpawnableHostHandle host, uint64_t signalId, uint32_t* outOutcome);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpawnableSignalInputBinding) == 72 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpawnableSignalInputBinding) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpawnableSignalInputBinding, signalTypeId) == 16 &&
    offsetof(LiberaSpawnableSignalInputBinding, pool) == 32 &&
    offsetof(LiberaSpawnableSignalInputBinding, proxyNodeId) == 40 &&
    offsetof(LiberaSpawnableSignalInputBinding, signalNodeId) == 56);
LIBERA_INTEROP_ASSERT(sizeof(LiberaInstanceOptions) == (sizeof(void*) == 8 ? 48 : 40) &&
    offsetof(LiberaInstanceOptions, flags) == (sizeof(void*) == 8 ? 24 : 12) &&
    offsetof(LiberaInstanceOptions, timeScale) == (sizeof(void*) == 8 ? 32 : 24));
LIBERA_INTEROP_ASSERT(sizeof(LiberaGameIoEvent) == 208 && offsetof(LiberaGameIoEvent, properties) == 184 &&
    offsetof(LiberaGameIoEvent, effectId) == 192 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGameIoEvent) == 8);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_GAME_IO_H */
