#ifndef LIBERAFX_PLAYBACK_H
#define LIBERAFX_PLAYBACK_H

/* LIBERA FX C interface: Spawnable hosts, their pools and effect worlds: create, advance, finish, time, quality, budget, threads. */

#include "liberafx/Base.h"
#include "liberafx/Math.h"
#include "liberafx/Package.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* maxActivePerTemplate and memoryBudgetBytesPerTemplate are the per-host limits libera_spawnable_host_create takes;
   0 keeps the C++ defaults (4096 and 4 MiB), as do eventCapacity and instructionBudget (128 and 10000).
   #153: capacity is the hosts prepared up front (0 = 16); the pool grows in growthChunk steps (0 = capacity) up to maximumCapacity (0 = 1024; below capacity = never grows) and
   memoryBudgetBytes (0 = none; estimated bytes of all prepared hosts). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableHostPoolOptions {
    uint32_t capacity, preparationWorkers, eventCapacity, instructionBudget;
    uint32_t maxActivePerTemplate, reserved;
    uint64_t memoryBudgetBytesPerTemplate;
    uint32_t maximumCapacity, growthChunk;
    uint64_t memoryBudgetBytes;
} LiberaSpawnableHostPoolOptions;
/* #153: capacity = hosts prepared now; growths = growth steps taken; exhausted = acquires refused at
   maximumCapacity or the budget; preparing = hosts a background step is preparing; bytes are estimates
   (SpawnableHost::reservedBytes), the shared package not included. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableHostPoolStats {
    uint32_t capacity, active, available, preparationWorkers;
    uint32_t maximumCapacity, growths, exhausted, preparing;
    uint64_t bytesPerHost, reservedBytes, memoryBudgetBytes;
} LiberaSpawnableHostPoolStats;
/* Preparation only: bounded workers initialize independent Core instances.
   Hierarchies and Core procedural mesh emitters are supported; project callbacks
   require explicit reuse policies. Worker/preparation permissions are separate.
   NULL options prepare 16 instances (growing to 1024), 4 preparation workers, 128 events, budget 10000.
   An acquire that finds no free host waits for (or makes) the next chunk; past the limits it returns
   INSUFFICIENT_WORK. Return hosts with libera_spawnable_host_release.
   All pool/host calls after preparation belong to the creating owner thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_create(
    const uint8_t* bytes, uint64_t byteCount, const LiberaSpawnableHostPoolOptions* options,
    LiberaSpawnableHostPoolHandle* outPool);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_acquire(
    LiberaSpawnableHostPoolHandle pool, LiberaSpawnableHostHandle* outHost);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_stats(
    LiberaSpawnableHostPoolHandle pool, LiberaSpawnableHostPoolStats* outStats);
/* Busy while any host is checked out. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_release(LiberaSpawnableHostPoolHandle pool);
/* LiberaEffectFrame.flags (docs/design/game-api.md 2.5), for an effect that the game advances by hand. At most one; an
   unknown flag, or both, is LIBERA_INVALID_ARGUMENT for the whole call. Before the start step (an ordinary frame at time
   0) both give LIBERA_NOT_READY in result. A refused frame leaves its effect as it was. */
enum {
    /* delta is added to the effect's own clock and time is not read. Every fixed step that is due runs, none is
       dropped. delta 0 finishes what a LIBERA_QUEUE_REJECTED left. Limit: LIBERA_ADVANCE_BY_MAXIMUM_SECONDS. */
    LIBERA_FRAME_ALL_STEPS = 1,
    /* Neither time nor delta is read and no simulation runs: the effect keeps its place in the frame, its World Fields
       stay published and draws attached to its owner follow it. */
    LIBERA_FRAME_HOLD = 2
};
/* The most seconds one all-steps frame or libera_spawnable_host_advance_by takes, as given and after the time scale. More
   is LIBERA_INVALID_ARGUMENT for that effect alone: a mistyped number must not hang the game. Longer times are given in
   several calls, with the same result. */
#define LIBERA_ADVANCE_BY_MAXIMUM_SECONDS 10
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectFrame {
    uint64_t host;
    double time, delta;
    LiberaResult result;
    uint32_t flags; /* LIBERA_FRAME_* or 0 */
} LiberaEffectFrame;
/* Owner thread; work on the game's threads is joined before returning. Results are
   per frame; preflight errors execute nothing. Host handles may occur once.
   worldDelta (finite, >= 0): the seconds of this frame, by which the world's own Fields age (Linger). It does not
   depend on what a single effect catches up. In a frame without effects call libera_effect_world_pass_time.
   LIBERA_INVALID_ARGUMENT also when a world would hold effects of the game and rehearsals (LiberaSpawnableHostOptions.rehearsal): a
   rehearsal needs a world of its own.
   maximumEffects: 0 = 1024. workerThreads: a LiberaWorkerThreadsHandle (Playback.h, #251) or 0 for one thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_create(
    uint32_t maximumEffects, uint64_t workerThreads, LiberaEffectWorldHandle* outWorld);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_advance(
    LiberaEffectWorldHandle world, LiberaEffectFrame frames[], uint32_t count, double worldDelta);
/* A frame of the game (delta seconds, finite, >= 0) in which no effect advances: the Fields of the last advance are gone, and the
   lingering wind ages. *outLeft 0: no wind is left; the call has nothing to do until an effect has advanced again. Owner thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_pass_time(
    LiberaEffectWorldHandle world, double delta, uint32_t* outLeft);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_release(LiberaEffectWorldHandle world);
/* #256 async advance: the calling thread becomes the world's owner (LIBERA_BUSY during an advance). Claim it on the task
   that advances and back on the game thread after waiting for that task; advance on the game thread a frame with a host
   that is not worker safe (libera_spawnable_host_worker_safe). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_claim_owner_thread(LiberaEffectWorldHandle world);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_worker_safe(uint64_t host, uint32_t* outSafe);
/* Flags: shared batch=1, worker execution=2, pool reuse=4, parallel preparation=8. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_execution_capabilities(uint64_t host,
                                                                                         uint32_t *outFlags);
typedef struct LiberaEffectTimeSnapshot {
    double realTime, effectTime, realDelta, effectDelta, timeScale;
} LiberaEffectTimeSnapshot;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_time_scale(
    LiberaSpawnableHostHandle host, double ratio);
/* #213: the root instance's seed as the game sets it per placed effect; until then it is the effect's
   own (#416). Set it before the first advance. instance_seed returns the seed in use, which the engine gives the root's GPU
   programs as EmitterSeed. A spawned instance's seed is its Spawn event's seed. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_seed(
    LiberaSpawnableHostHandle host, uint32_t seed);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_seed(
    LiberaSpawnableHostHandle host, uint32_t* outSeed);
/* #416: the number drawn for this play when libera_package_seed_source says takesTrulyRandom, for what is set to
   Truly Random. Set it after set_seed (which sets this to the same seed) and before the first advance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_truly_random_seed(
    LiberaSpawnableHostHandle host, uint32_t seed);
/* #416: the same for takesShared: the seed that the play took from the game's shared source, for the Random nodes set to Shared. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_shared_seed(
    LiberaSpawnableHostHandle host, uint32_t seed);
/* #416: the EmitterSeed of the GPU program with this 16-byte node id in an instance with this seed (instance_seed, or the seed of
   the Spawn event): the same seed, unless the system has a setting of its own. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_system_seed(
    LiberaSpawnableHostHandle host, const uint8_t systemId[16], uint32_t instanceSeed, uint32_t* outSeed);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_time_snapshot(
    LiberaSpawnableHostHandle host, LiberaEffectTimeSnapshot* outSnapshot);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableBinding {
    uint8_t containerId[16];
    uint8_t signalTypeId[16];
    LiberaGeneratorPool pool;
    uint32_t inputCount, reserved;
    uint8_t widths[4], colors[4];
    uint8_t templateNodeIds[4][16];
} LiberaSpawnableBinding;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableHostEvent {
    uint32_t kind, reserved;
    uint8_t containerId[16];
    LiberaGeneratorInstance instanceId;
    double time;
    uint64_t seed;
    uint8_t signalNodeId[16];
    LiberaGeneratorInstance parentInstanceId; /* Spawn: parent template instance, 0 = effect root */
} LiberaSpawnableHostEvent;

typedef enum LiberaSpawnableScopeKind {
    LIBERA_SPAWNABLE_SCOPE_EFFECT = 0,
    LIBERA_SPAWNABLE_SCOPE_INSTANCE = 1
} LiberaSpawnableScopeKind;

typedef enum LiberaSpawnableHostEventKind {
    LIBERA_SPAWNABLE_EVENT_SPAWN = 1,
    LIBERA_SPAWNABLE_EVENT_STOP = 2,
    LIBERA_SPAWNABLE_EVENT_DESTROY = 3,
    LIBERA_SPAWNABLE_EVENT_SIGNAL = 4,
    LIBERA_SPAWNABLE_EVENT_FORCE_TERMINATED = 5
} LiberaSpawnableHostEventKind;

/* Engine-neutral owner-thread host for versioned LFXP Spawnable packages.
   Event kind values are 1=Spawn, 2=Stop, 3=natural Destroy, 4=local Signal,
   5=ForceTerminated (never natural Destroy).
   QueueRejected from advance: eventCapacity events or more wait; nothing was done. Drain them and advance again at the
   same time. Signals and Finish never return it for that reason (#376): the queues grow.
   maxActivePerTemplate and memoryBudgetBytesPerTemplate: 0 = the default. A spawn past them is left out and counted
   (LIBERA_STATISTICS_GROUP_INSTANCE_REJECTS, _GROUP_MEMORY_REJECTS); the effect plays on (#376). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create(
    const uint8_t* bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, LiberaSpawnableHostHandle* outHost);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_release(
    LiberaSpawnableHostHandle host);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_advance(
    LiberaSpawnableHostHandle host, double time, double frameDelta);
/* LIBERA_FRAME_ALL_STEPS for an effect on its own: seconds more on its own clock, no step dropped, after the start step.
   "Play as if started t seconds ago" is the start step and then this; for more than LIBERA_ADVANCE_BY_MAXIMUM_SECONDS
   call it again with the rest. With a fixed step the result depends on the total only, not on how it was split. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_advance_by(
    LiberaSpawnableHostHandle host, double seconds);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_dispatch_signal(
    LiberaSpawnableHostHandle host, const uint8_t nodeId[16]);
/* The owner's world transform, host coordinates in double: a 3x4, 12 row-major doubles (translation at 3, 7, 11).
   #144 stage 5: the first one before the start fixes the instance origin O at its translation. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_owner_matrix(
    LiberaSpawnableHostHandle host, const double values[12]);
/* #144 stage 5 (docs/site/large-worlds.md): the instance origin O. Everything the effect outputs (particle
   snapshots, draw descriptions, Draw and Emitter matrices, ribbons, GPU uniforms) is relative to O; an engine places
   it with EffectToHost x Translate(O) and builds camera-relative transforms in double. set_origin takes host
   coordinates and is accepted only before O is fixed (by itself, the first Owner Matrix or the start; LIBERA_BUSY
   after), and only for an effect that reads Owner Matrix (LIBERA_NOT_READY otherwise: its O stays at the world
   origin). O is rounded to binary32. An unconnected placement matrix reads T(-O): the world origin. get_origin writes O in effect coordinates (metres, effect axes) and/or host coordinates (either may be
   null) and sets *outFixed (may be null) to 1 once O is fixed. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_origin(
    LiberaSpawnableHostHandle host, const double hostPosition[3]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_get_origin(
    LiberaSpawnableHostHandle host, double effectOut[3], double hostOut[3], uint32_t* outFixed);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_coordinate_basis(
    LiberaSpawnableHostHandle host, const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_quality(
    LiberaSpawnableHostHandle host, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
/* #146: the tier the host's quality nodes read (0..4): the game's Known tier, else the project's default tier baked
   into the package; -1 when neither (the nodes read High). Engines pass it to GPU Scalability. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_quality_tier(
    LiberaSpawnableHostHandle host, int32_t* outTier);
/* #391 (docs/design/target-renderers.md §12): the renderer your engine draws with, by its id in the engine definition
   ("compatibility"). Call it before the first advance and again when the renderer changes. The package turns the id into
   LIBERA FX's own Feature Level (1 minimal, 2 reduced, 3 full; not Direct3D's or an engine's); rows set to Stop that are
   off at that level stop. The same id again does nothing. LIBERA_INVALID_ARGUMENT: no id, or one over 128 bytes. An id that the
   package does not list is no error: nothing is switched off then, and libera_spawnable_host_copy_renderer_warning says so. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_renderer(
    LiberaSpawnableHostHandle host, const char* rendererId);
/* The Feature Level in use; 0: the package has none for the reported renderer, or none at all. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_feature_level(
    LiberaSpawnableHostHandle host, uint32_t* outLevel);
/* One sentence for your log (UTF-8, no trailing NUL) when the package has Feature Levels and the renderer was not reported
   or is not one of them: it names the reported id and the ids there are. No bytes: nothing to say. Ask once per effect,
   after set_renderer. Query with destination=NULL/capacity=0; a short buffer is left unchanged and returns
   INSUFFICIENT_WORK with the required byte count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_renderer_warning(
    LiberaSpawnableHostHandle host, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_node_parameter(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], const uint8_t nodeId[16],
    uint32_t inputSlot, uint32_t component, uint8_t isInt32, int32_t intValue, double floatValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_apply_parameter_delta(
    LiberaSpawnableHostHandle host, const char* jsonUtf8, uint64_t length);
/* #290 Finish, the soft end (docs/design/game-api.md §6): the root stops emitting, Owner Destroy reaches the live
   instances, and once everything has ended On Destroy fires and the root is finished; GPU particles at the root are
   waited for as long as they can live. seconds >= 0: the effect ends that much effect time from now at the latest,
   dropping what is left before On Destroy (0: inside this call). Negative or infinite: no limit. A later call can only
   bring the end nearer.*/
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_finish(
    LiberaSpawnableHostHandle host, double seconds);
/* The values Finish State nodes read now, for engine GPU work: outValues = is finishing (0 no, 1 the effect
   ends by itself, 2 the game called Finish), effect seconds since that began, progress 0..1. All 0 before. At 2 nothing new
   is born at the root: an engine stops taking GPU events for its event spawns there (docs/design/gpu-event-spawn.md). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_finish_state(
    LiberaSpawnableHostHandle host, double outValues[3]);
/* At once, whatever plays: no Owner Destroy, no On Destroy, waiting work and Output Signals dropped, one Stop event for
   each live instance (also when the event queue is full). Not a Finish of 0 seconds. Again on a stopped effect: nothing, LIBERA_OK. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_stop(
    LiberaSpawnableHostHandle host);
/* Additive ABI-1 APIs. Call on the thread that created this host; other threads
   return Busy. Not an asynchronous request mailbox. EFFECT requires instance=0
   and null/zero containerId; INSTANCE requires a nonzero 16-byte big-endian
   container UUID and issued instance ID. Invalid scope arguments are rejected.
   Force runs at the completed job boundary, purges pending target work and
   publishes kind 5. Zero container/instance on that event means release ALL
   root/child render/GPU scopes. Otherwise release only the exact identity.
   Duplicate force succeeds without a second event. A full event queue rejects nothing:
   the event waits behind it. Already delivered side effects are not undone; order force before EndRequest/advance per tick. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_force_terminate(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance);
/* #368, #562: the clocks of a scope at the last step (the effect's, or a Spawnable instance's): what Time and the ages in its
   Render Graphs read (libera_render_graph_set_clock; on the GPU, time = age and clock = the other five, in this order). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scope_clock(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, LiberaScopeClock* outClock);
/* #515: a scope that a Paused pin can hold. canPause 0: it is never held (a scope that cannot at its start never can, so an engine
   asks the others once), and the others are 0. start: its start in effect time, which moves on while the scope stands still, so
   effect time - start is always its own time. picture: 0 when what it draws may be another picture in every frame. Another number:
   the scope stands still, and its picture is that of every other frame with this number in this play; what an engine made of it
   once stays, except for another camera. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scope_pause(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, LiberaScopePause* outPause);
/* Notification only: each call dispatches one arrival to userSignalNodeId.
   No Finish, fixed phase mode, Lifetime change, or implicit Destroy. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_notify_end_request(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const uint8_t userSignalNodeId[16]);
/* #147: the steps of the last advance (all zero when the effect stepped once). While stepsLastAdvance is not 0, an engine
   dispatches the GPU programs of each scope once per step 0 .. stepsLastAdvance - 1, as gpu_step says, and reads that
   step's inputs (burst count and value, spawn rate, rows of the Emitter Matrix and Owner Discontinuity) with
   fixed_step_value. stepSeconds is not 0 only with a fixed step: an Effect Warmup leaves its steps here too, for the
   advance that ran it (#562). containerId NULL = the root. Another node, or a child that was not alive yet, reads the
   current value. 40 bytes. */
typedef struct LiberaFixedStepInfo {
    double stepSeconds, alpha, droppedSeconds;
    uint32_t stepsLastAdvance, maxSteps;
} LiberaFixedStepInfo;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_info(
    LiberaSpawnableHostHandle host, LiberaFixedStepInfo* outInfo);
/* What the GPU programs of a scope do in one step: time is the effect time at its end; delta is 0 in the step in which a
   system starts; emissionSeconds is the part of it before the scope's emission ends. runs 0: the scope began later.
   emissionOpen 0: no emission input is read and waiting bursts are dropped. fluids 0: fluids do not step (they do only in
   the last step of an Effect Warmup). 40 bytes. */
typedef struct LiberaGpuStep {
    double time, delta, emissionSeconds;
    int32_t runs, emissionOpen, fluids;
    uint32_t reserved;
} LiberaGpuStep;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_step(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instance, uint32_t step, LiberaGpuStep* outStep);
/* #250: render interpolation of a fixed-step effect (on = nonzero; a new host starts on). On, the CPU particle
   readers (cpu_particle_at, _timing, _read, _read_render, _read_material) return each particle mixed between the
   step before the last and the last step by LiberaFixedStepInfo.alpha (one step behind the engine's time, smooth
   at any frame rate); a GPU renderer mixes its own copy the same way. Off, they return the last step. The
   simulation is the same either way. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_render_interpolation(
    LiberaSpawnableHostHandle host, int32_t on);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_render_interpolation(
    LiberaSpawnableHostHandle host, int32_t* outOn);
/* #250: the alpha the CPU readers mix by now (0 to < 1 while a fixed-step effect interpolates, else exactly 1). A GPU
   renderer copies its particles just before the last step of an advance and draws them mixed by it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_render_blend(
    LiberaSpawnableHostHandle host, double* outBlend);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_value(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instance, const uint8_t nodeId[16],
    uint32_t step, LiberaValue* outValue);
/* #437 (docs/design/spread-births.md): the 8 rows of 4 floats that a GPU particle kernel reads from FieldMappings (rows 15-22) to
   spread the births of `step` of the last advance (0 without a fixed step) along the way of the Emitter Matrix. systemId:
   the GPU program's node. All zero, and outSpread 0, when the births of that step are not spread. containerId NULL: the effect. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_birth_spread(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instance, const uint8_t systemId[16],
    uint32_t step, float outRows[32], int32_t* outSpread);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_root_value(
    LiberaSpawnableHostHandle host, const uint8_t nodeId[16], LiberaValue* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_child_value(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const uint8_t nodeId[16], LiberaValue* outValue);
/* #262 (docs/design/instance-matrix.md): a Spawnable instance's Instance Matrix, the value wired into its group's
   Instance Matrix pin (identity when unconnected), as the instance sees it now. effectOut: row-major 4x4, column
   vectors, effect coordinates with the instance origin O added. hostOut: its translation in host coordinates, the
   point the instance scope's LOD distance, sort order and bounds use. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_matrix(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], LiberaGeneratorInstance instance,
    double effectOut[16]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_position(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], LiberaGeneratorInstance instance,
    double hostOut[3]);
/* Additive: effect time after which the scope creates no new particles, or
   +infinity while no end is known (root Finish/stop/finished; child Life
   Time deadline). Released child scopes return INVALID_HANDLE. Do not sample
   emission inputs for a frame starting at or after this time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scope_emission_end(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, double* outEndTime);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_next_event(
    LiberaSpawnableHostHandle host, LiberaSpawnableHostEvent* outEvent, uint32_t* outHasEvent);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_active_count(
    LiberaSpawnableHostHandle host, uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_root_finished(
    LiberaSpawnableHostHandle host, uint32_t* outFinished);
enum {
    LIBERA_SPAWNABLE_RENDER_CONFIGURATION = 0,
    LIBERA_SPAWNABLE_GPU = 1 /* the LFGE block; no bytes: the scope has no GPU work */
};
/* Immutable template metadata is available before advance and after stop.
   IDs use compiler big-endian byte order. Payloads are opaque bytes, without
   an added terminator. All returned data is copied into caller-owned storage. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_template_count(
    LiberaSpawnableHostHandle host, uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_template_id(
    LiberaSpawnableHostHandle host, uint64_t index, uint8_t outContainerId[16]);
/* Query required bytes with destination=NULL and capacity=0. A short buffer
   returns INSUFFICIENT_WORK and the required size without changing its bytes.
   Unknown containers return NODE_NOT_FOUND. No native pointer is retained. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_template_payload(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint32_t kind,
    uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* Same copy/query rules for effect-root metadata. Legacy LFXP v1 has no root
   payloads and returns zero bytes; re-export to recover authored root data. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_root_payload(
    LiberaSpawnableHostHandle host, uint32_t kind, uint8_t destination[],
    uint64_t capacity, uint64_t* outByteCount);
/* #394: what was read from a package is shared by all plays of the effect that are alive. Hold it with the engine's asset, so that an
   effect that plays now and then is not read at each start. The same bytes give what others hold already; hold again when the bytes
   have changed, and release the old one. Any thread.
   The handle also holds what libera_prepared_cache_prepare prepared of the effect, together with the other handles of the same bytes: the pools go
   with the last of them, so release that one where your engine lets its asset go. */
typedef struct LiberaEffectPlan* LiberaEffectPlanHandle;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_hold(
    const uint8_t* bytes, uint64_t byteCount, LiberaEffectPlanHandle* outPlan);
/* The same for the bytes of an asset that your importer has checked (libera_package_may_be_imported) and that you have kept since. It leaves out the
   check of each embedded library against its key, which takes most of the time of a large package. Any other bytes (a live preview, a file of the
   game, a package of libera_package_bind_library) belong into libera_effect_plan_hold. A play of the same bytes finds the plan.
   name (UTF-8, NULL: none): of the effect, for the message. text (NULL: none) takes the reason when the package is refused because another effect has
   other data for the same library; outBytes the length of the whole text. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_hold_imported(
    const uint8_t* bytes, uint64_t byteCount, const char* name, LiberaEffectPlanHandle* outPlan, char* text, uint32_t capacity, uint32_t* outBytes);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_effect_plan_release(LiberaEffectPlanHandle plan);
/* #589: the plan of the effect with its soft libraries: libraries[i] in slot i, count as many as the package has slots (libera_package_read_info).
   Each is a .lfxpts file that you registered, with the key that libera_library_register gave; bytes NULL: an empty Point Set, for a library that
   your engine cannot load. The same libraries give the plan that somebody still holds, and nothing is read or hashed: hold it beside plan.
   Play the bytes of libera_effect_plan_copy_bytes. LIBERA_INVALID_ARGUMENT: a library does not fit its slot; LIBERA_NOT_READY: one is not registered.
   outSlot (NULL: none) is that slot; libera_package_bind_library says why. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaBoundLibrary {
    const uint8_t* bytes;
    uint64_t byteCount;
    uint8_t key[16];
} LiberaBoundLibrary;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_bind(
    LiberaEffectPlanHandle plan, const LiberaBoundLibrary* libraries, uint32_t count, LiberaEffectPlanHandle* outPlan, uint32_t* outSlot);
/* The package of a plan. destination NULL asks for the length alone; LIBERA_INVALID_ARGUMENT when capacity is less. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_copy_bytes(
    LiberaEffectPlanHandle plan, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* Reads the draws (with or without those of the editor's preview) and the GPU programs now, while the game loads, so that the first
   start finds them. What cannot be read is left to the start, which says why. Any thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_plan_read_ahead(
    LiberaEffectPlanHandle plan, uint32_t featureLevel, uint32_t includePreview);
/* #351: a Vertex Animation of the host's package by its key (libera_render_description_procedural_identity). NODE_NOT_FOUND: the
   package has none. It stays valid after the host; free it with libera_vertex_animation_release (Renderer.h). */
struct LiberaVertexAnimation;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_vertex_animation(
    LiberaSpawnableHostHandle host, const uint8_t key[16], struct LiberaVertexAnimation** outAnimation);

/* Every SpawnableHostOptions field. Zero keeps the C++ default for the limits marked so. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableHostOptions {
    uint32_t structSize;
    uint32_t maxActivePerTemplate;         /* 0 = 4096, the most */
    uint64_t memoryBudgetBytesPerTemplate; /* 0 = 4 MiB */
    uint32_t eventCapacity;                /* 0 = 128 */
    uint32_t instructionBudget;            /* 0 = 10000 */
    uint32_t cpuParticleBatching;          /* 1 normally; 0 forces the interpreter (comparisons) */
    uint32_t topologyBackend;              /* #88 LIBERA_TOPOLOGY_BACKEND_*: 0 Parent, 1 ComputeOnly */
    /* #151 / #251: the game's threads one CPU Particle system's Update may split over when the host is advanced on its
       own (a host in an effect world uses the world's threads); see LiberaEffectWorldOptions (Playback.h).
       Results are bit-identical for any value. */
    uint32_t lanes;            /* form A: 1 to 16 */
    uint32_t rehearsal;        /* #579: 1: it plays only so that everything of the package is drawn once while the game loads: a few births
                                  of each system, each Spawnable Group once, no warm-up, and nothing of it reaches the game */
    void* parallelFor;         /* form A: a LiberaParallelFor (Playback.h); NULL = none */
    void* parallelForUser;
    uint64_t workerThreads;    /* form B: a LiberaWorkerThreadsHandle; 0 = none */
} LiberaSpawnableHostOptions;

/* The prepared pools of your game: what they may hold together, their threads and their totals. Prepare an effect once while loading; later
   acquires take a ready host from its pool without allocating. A pool belongs to the effect's plan handles and goes with the last one; a host
   already acquired keeps its pool until released. There is no limit for the number of pools, only the memory budget. Owner thread only. */
typedef uint64_t LiberaPreparedCacheHandle;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_create(LiberaPreparedCacheHandle* outCache);
/* Hosts already acquired stay valid: each keeps its own pool until released. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_release(LiberaPreparedCacheHandle cache);
/* capacity 0 = 16 hosts prepared now, preparationWorkers 0 = 4 (bounded, including the caller); host NULL =
   defaults. #153: the pool grows in chunks while every host is in use, up to libera_prepared_cache_set_limits'
   maximum (default 1024) and memory budget; past them acquire returns NOT_READY: play on an ordinary host. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_prepare(LiberaPreparedCacheHandle cache,
    LiberaEffectPlanHandle plan, uint32_t capacity, uint32_t preparationWorkers,
    const LiberaSpawnableHostOptions* host);
/* After a prepare that gave INSUFFICIENT_WORK: the sentence for the user, which names the memory budget, once until clear; else NULL.
   Static text. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_prepared_cache_take_refusal(LiberaPreparedCacheHandle cache);
/* A host from the pool prepared with exactly these settings; NOT_READY when there is none or none is free. Release it with
   libera_spawnable_host_release: that returns it to the pool. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_acquire(LiberaPreparedCacheHandle cache,
    LiberaEffectPlanHandle plan, uint32_t capacity, uint32_t preparationWorkers,
    const LiberaSpawnableHostOptions* host, LiberaSpawnableHostHandle* outHost);
/* A host from any pool prepared for this effect with the same host options (capacity and workers do not matter).
   NOT_READY when none is free (none was prepared, or every such pool is full, which its `exhausted` counts): create a
   plain host then. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_acquire_compatible(
    LiberaPreparedCacheHandle cache, LiberaEffectPlanHandle plan, const LiberaSpawnableHostOptions* host,
    LiberaSpawnableHostHandle* outHost);
/* Drops pools no acquired host uses. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_clear(LiberaPreparedCacheHandle cache);

/* #153: limits for pools prepared after this call. maximumCapacity and growthChunk 0 keep the defaults (1024; a chunk
   = the capacity asked for). memoryBudgetBytes is one budget all of this cache's pools share (0 = none): set it from
   the platform profile's preparedPoolMemoryMiB. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_limits(LiberaPreparedCacheHandle cache,
    uint32_t maximumCapacity, uint32_t growthChunk, uint64_t memoryBudgetBytes);

/* #153: summed over the cache's pools. hosts = prepared hosts (in use + idle); bytes are estimates and leave out the
   packages the hosts share. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPreparedCacheStats {
    uint32_t structSize, pools;
    uint64_t hosts, active, available, preparing, growths, exhausted, reservedBytes, memoryBudgetBytes;
    uint64_t trimmed;     /* hosts freed by trim and automatic shrinking so far */
    uint64_t peakHosts;   /* the most hosts prepared at once (summed over pools): a good starting capacity */
    uint64_t peakActive;  /* the most hosts in use at once (summed over pools) */
} LiberaPreparedCacheStats;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_stats(LiberaPreparedCacheHandle cache,
    LiberaPreparedCacheStats* outStats);

/* #153: frees idle prepared hosts of every pool down to `keep` each (0 = each pool's starting capacity). Hosts in use
   are never touched and the pools grow again when needed. The memory is returned on a background thread. Call it at a
   loading screen or a level change. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_trim(LiberaPreparedCacheHandle cache,
    uint32_t keep);
/* #153: automatic shrinking, off by default (seconds <= 0): a pool frees its grown hosts once no more than its
   starting capacity has been in use for `seconds`. The platform profile's preparedPoolIdleTrimSeconds sets it too.
   libera_prepared_cache_update does the check: call it once a frame (cheap when there is nothing to do). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_idle_trim(LiberaPreparedCacheHandle cache,
    double seconds);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_update(LiberaPreparedCacheHandle cache);
/* #647: both settings above as the platform profile has them for a tier (preparedHostPool, preparedPoolMemoryMiB,
   preparedPoolIdleTrimSeconds). profile 0, or a key that it leaves out: the default. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_use_profile(LiberaPreparedCacheHandle cache,
    LiberaRuntimeProfileHandle profile, uint8_t tier);

/* An engine job system for libera_effect_world_create_ex. Return 1 when the job was accepted (it must run exactly
   once, on any thread, before the world's advance returns: Core waits for it), 0 when it was not and never will be
   (Core then runs it itself). enqueue is called during libera_effect_world_advance with the library lock held: it
   must only hand the job over and must not call into the library. */
/* #251 (docs/design/thread-provider.md): LIBERA FX never starts simulation threads; the game hands them over.
   Form A, one parallel-for: parallelFor(user, count, task, context) runs task(context, i) once for every i in
   [0, count) on any threads and returns when all have run; lanes = how many threads it may use at once, the caller
   included. Form B, the engine's own threads: libera_worker_threads_create(workers), then the engine starts `workers`
   threads, each calling libera_worker_threads_main(handle, index) (it blocks and runs LIBERA FX work until
   libera_worker_threads_stop). Stop, join those threads, then release. Neither given: one thread. */
typedef void(LIBERA_INTEROP_CALL* LiberaParallelTask)(void* context, uint32_t index);
typedef void(LIBERA_INTEROP_CALL* LiberaParallelFor)(void* user, uint32_t count, LiberaParallelTask task, void* context);
typedef uint64_t LiberaWorkerThreadsHandle;

/* workers: the engine threads that will call libera_worker_threads_main, 1 to 15 (lanes = workers + 1). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_create(uint32_t workers,
    LiberaWorkerThreadsHandle* outThreads);
/* Call once per index (0 .. workers-1) on that engine thread; returns after libera_worker_threads_stop. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_main(LiberaWorkerThreadsHandle threads,
    uint32_t index);
/* Wakes every worker so libera_worker_threads_main returns; worlds and hosts using it run on one thread afterwards. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_stop(LiberaWorkerThreadsHandle threads);
/* After stop and after every libera_worker_threads_main has returned (LIBERA_BUSY otherwise). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_worker_threads_release(LiberaWorkerThreadsHandle threads);

/* #259: all the game's threads in one struct, for the prepared-host pools (Core starts no thread of its own).
   Form A (parallelFor, lanes) or form B (workerThreads), as above; neither = one thread. runInBackground is optional:
   it runs task(context, 0) exactly once on another thread, later, and returns 1, or returns 0 when it will not (the
   task never runs then; Core does that work on the calling thread). Pools use it to grow and to free trimmed hosts
   off the owner thread; unset, both happen on the owner thread (growth in the acquire that finds no host free).
   Form B fills it itself (an idle worker runs the job). It may be called with the library lock held: it must only
   hand the job over. structSize = sizeof(LiberaThreads). */
typedef int32_t(LIBERA_INTEROP_CALL* LiberaRunInBackground)(void* user, LiberaParallelTask task, void* context);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaThreads {
    uint32_t structSize;
    uint32_t lanes;                   /* form A: 1 to 16, the caller included */
    LiberaParallelFor parallelFor;    /* form A; NULL = none */
    void* parallelForUser;
    LiberaWorkerThreadsHandle workerThreads; /* form B; 0 = none */
    LiberaRunInBackground runInBackground;   /* optional; NULL = none (form B: its workers) */
    void* backgroundUser;
} LiberaThreads;

/* #259: the threads pools of this cache prepared from now on use (NULL = none: everything on the owner thread). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_prepared_cache_set_threads(LiberaPreparedCacheHandle cache,
    const LiberaThreads* threads);
/* #589: call this when your engine loads the asset of an effect, so that no start reads it. One of your threads reads the plan (libera_effect_plan_hold)
   and all that a start asks of it; with threads NULL, or none that takes a job, it is done now. Keep the handle with the asset and release it when the
   asset goes or its bytes change, at any time: nothing waits, and a reading that has not begun is left out. A start that comes before the reading has
   ended waits for the rest of it. What cannot be read is left to the start, which says why. The bytes are copied.
   name (UTF-8, NULL: none): of the effect. imported: 1 for bytes that libera_effect_plan_hold_imported takes. pictures: 0 when this run draws
   nothing. includePreview: the draws with those of the editor's preview. renderer: in use, for the Feature Level (NULL: level 0). */
typedef struct LiberaEffectAtLoad* LiberaEffectAtLoadHandle;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_read_at_load(
    const uint8_t* bytes, uint64_t byteCount, const char* name, uint32_t imported, uint32_t pictures, uint32_t includePreview, const char* renderer,
    const LiberaThreads* threads, LiberaEffectAtLoadHandle* outHandle);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_effect_at_load_release(LiberaEffectAtLoadHandle handle);
/* #259: libera_spawnable_host_pool_create (LiberaFX.h) with the game's threads (NULL = none). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_pool_create_ex(const uint8_t* bytes,
    uint64_t byteCount, const LiberaSpawnableHostPoolOptions* options, const LiberaThreads* threads,
    LiberaSpawnableHostPoolHandle* outPool);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectWorldOptions {
    uint32_t structSize;
    uint32_t maximumEffects;        /* 0 = 1024 */
    uint32_t lanes;                 /* form A: threads the parallel-for may use, the caller included (1 to 16) */
    uint32_t minimumParallelWorkSet;/* 1: use minimumParallelWork (0 forces the parallel-for); 0: the default 2048 */
    uint64_t minimumParallelWork;
    LiberaParallelFor parallelFor;  /* form A; NULL with workerThreads 0 = one thread */
    void* parallelForUser;
    LiberaWorkerThreadsHandle workerThreads; /* form B; 0 = none */
} LiberaEffectWorldOptions;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectWorldStats {
    uint32_t structSize, reserved;
    uint64_t maximumEffects, workers, lastEffects, lastExecutingLanes;
    /* #251: effects of the last advance in the parallel phase, alone with lanes, and on the owner thread. */
    uint64_t lastParallelEffects, lastBigEffects, lastOwnerEffects;
} LiberaEffectWorldStats;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_create_ex(
    const LiberaEffectWorldOptions* options, LiberaEffectWorldHandle* outWorld);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_stats(LiberaEffectWorldHandle world,
    LiberaEffectWorldStats* outStats);

/* #139: writes the profile's limits for a tier into host / world creation options (libera_spawnable_host_create_ex,
   libera_prepared_cache_*, libera_effect_world_create_ex). Options the profile does not set are left as they are;
   zero still means the built-in default. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_apply_host(
    LiberaRuntimeProfileHandle profile, uint8_t tier, LiberaSpawnableHostOptions* inOutOptions);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_apply_world(
    LiberaRuntimeProfileHandle profile, uint8_t tier, LiberaEffectWorldOptions* inOutOptions);

enum {
    LIBERA_BUDGET_RUN = 0,
    LIBERA_BUDGET_HIDDEN = 1,  /* simulates; build and draw nothing in any view */
    LIBERA_BUDGET_STOPPED = 2  /* stopped like a Stop row; GPU systems answer stopped (gpu_system_stopped) */
};
/* reason: 0 none, 1 world effects, 2 world CPU particles, 3 world GPU particles, 4 group effects,
   5 group CPU particles, 6 group GPU particles. */
typedef struct LiberaBudgetReport {
    uint32_t state, reason;
    int32_t priority;       /* effective: the game's override, else the package's */
    uint32_t reserved;
    double distance;        /* nearest view, host units */
    double since;           /* effect time when it was reduced */
    uint64_t serial;        /* the world's stable id; 0 = never ranked */
    uint64_t costs[3];      /* effects, CPU particles, GPU slots: Run = counted; reduced = judged by to return */
} LiberaBudgetReport;

typedef struct LiberaBudgetUsage {
    uint64_t used[3], limits[3]; /* world totals of Run instances; limits in force (UINT64_MAX = unlimited) */
    uint32_t hidden, stopped;
} LiberaBudgetUsage;
/* One budget group of the last decision (libera_effect_world_budget_group_usage): its name (UTF-8, NUL-terminated),
   Run totals, limits of the tier in force and its reduced instances. */
typedef struct LiberaBudgetGroupUsage {
    char name[72];
    uint64_t used[3], limits[3];
    uint32_t hidden, stopped;
} LiberaBudgetGroupUsage;

/* positions: count x 3 doubles in host coordinates (the hosts' origin space); at most 64; count 0 clears. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_views(
    LiberaEffectWorldHandle world, const double* positions, uint32_t count);
/* The budget of every quality tier from a profile (budgetEffects, maxCpuParticles, maxGpuParticles, [budget.<Group>]);
   and its maxEffects, of its default tier; profile 0 removes both. Every limit is unlimited unless the profile sets a number (the default: no budget, no
   ranking work, nothing hidden or stopped). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_profile_budget(
    LiberaEffectWorldHandle world, LiberaRuntimeProfileHandle profile);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_usage(
    LiberaEffectWorldHandle world, LiberaBudgetUsage* out);
/* outGroups: the budget groups of the tier in force at the last decision; outTier: that tier (0 Low .. 4 Cinematic). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_groups(
    LiberaEffectWorldHandle world, uint32_t* outGroups, uint32_t* outTier);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_budget_group_usage(
    LiberaEffectWorldHandle world, uint32_t index, LiberaBudgetGroupUsage* out);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_budget(
    LiberaSpawnableHostHandle host, LiberaBudgetReport* out);
/* overridePriority 0: back to the package's priority. priority -1000000 .. 1000000. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_budget_priority(
    LiberaSpawnableHostHandle host, int32_t priority, uint32_t overridePriority);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpawnableBinding) == 120 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpawnableBinding) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpawnableBinding, containerId) == 0 &&
    offsetof(LiberaSpawnableBinding, signalTypeId) == 16 &&
    offsetof(LiberaSpawnableBinding, pool) == 32 &&
    offsetof(LiberaSpawnableBinding, inputCount) == 40 &&
    offsetof(LiberaSpawnableBinding, widths) == 48 &&
    offsetof(LiberaSpawnableBinding, colors) == 52 &&
    offsetof(LiberaSpawnableBinding, templateNodeIds) == 56);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpawnableHostEvent) == 72 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpawnableHostEvent) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpawnableHostEvent, containerId) == 8 &&
    offsetof(LiberaSpawnableHostEvent, instanceId) == 24 &&
    offsetof(LiberaSpawnableHostEvent, time) == 32 &&
    offsetof(LiberaSpawnableHostEvent, seed) == 40 &&
    offsetof(LiberaSpawnableHostEvent, signalNodeId) == 48 &&
    offsetof(LiberaSpawnableHostEvent, parentInstanceId) == 64);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_PLAYBACK_H */
