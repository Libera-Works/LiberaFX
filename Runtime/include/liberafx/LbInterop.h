#ifndef LIBERAFX_INTEROP_H
#define LIBERAFX_INTEROP_H

#include <stdint.h>
#include <stddef.h>

#if defined(_MSC_VER)
#define LIBERA_INTEROP_ALIGN(bytes) __declspec(align(bytes))
#else
#define LIBERA_INTEROP_ALIGN(bytes) __attribute__((aligned(bytes)))
#endif

#if defined(_WIN32)
#define LIBERA_INTEROP_CALL __cdecl
#if defined(LIBERA_INTEROP_BUILD)
#define LIBERA_INTEROP_API __declspec(dllexport)
#else
#define LIBERA_INTEROP_API __declspec(dllimport)
#endif
#else
#define LIBERA_INTEROP_CALL
#define LIBERA_INTEROP_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t LiberaProgram;
typedef uint64_t LiberaInstance;
typedef uint64_t LiberaGeneratorPool;
typedef uint64_t LiberaGeneratorInstance;
typedef uint64_t LiberaSpawnableHostHandle;
typedef uint64_t LiberaSpawnableHostPoolHandle;
/* maxActivePerTemplate and memoryBudgetBytesPerTemplate are the per-host limits libera_spawnable_host_create takes;
   0 keeps the C++ defaults (32 and 4 MiB). #153: capacity is the hosts prepared up front (0 = 16); the pool grows in
   growthChunk steps (0 = capacity) up to maximumCapacity (0 = 1024; below capacity = never grows) and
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
/* Explicit journal opt-in. Version must be 1, reserved must be zero.
   Capacities are per CPU system and per host respectively; zero is allowed
   and fails closed on the first event/stream. See the C++ host options for
   memory budgeting across all systems, worlds and prepared pool slots. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaCpuTopologyJournalOptions {
    uint32_t version, eventCapacityPerSystem, maxStreamsPerEpoch, reserved;
} LiberaCpuTopologyJournalOptions;
/* Preparation only: bounded workers initialize independent Core instances.
   Hierarchies and Core procedural mesh emitters are supported; project callbacks
   require explicit reuse policies. Worker/preparation permissions are separate.
   NULL options prepare 16 instances (growing to 1024), 4 preparation workers, 128 events, budget 10000.
   An acquire that finds no free host waits for (or makes) the next chunk; past the limits it returns
   INSUFFICIENT_WORK. Return hosts with libera_spawnable_host_release.
   All pool/host calls after preparation belong to the creating owner thread. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_pool_create(
    const uint8_t* bytes, uint64_t byteCount, const LiberaSpawnableHostPoolOptions* options,
    LiberaSpawnableHostPoolHandle* outPool);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_pool_create_with_cpu_topology(
    const uint8_t* bytes, uint64_t byteCount, const LiberaSpawnableHostPoolOptions* options,
    const LiberaCpuTopologyJournalOptions* journal, LiberaSpawnableHostPoolHandle* outPool);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_pool_acquire(
    LiberaSpawnableHostPoolHandle pool, LiberaSpawnableHostHandle* outHost);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_pool_stats(
    LiberaSpawnableHostPoolHandle pool, LiberaSpawnableHostPoolStats* outStats);
/* Busy while any host is checked out. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_pool_release(LiberaSpawnableHostPoolHandle pool);

typedef uint64_t LiberaEffectWorldHandle;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectFrame {
    uint64_t host;
    double time, delta;
    int32_t result;
    uint32_t reserved;
} LiberaEffectFrame;
/* Owner thread; work on the game's threads is joined before returning. Results are
   per frame; preflight errors execute nothing. Host handles may occur once.
   workerThreads: a LiberaWorkerThreadsHandle (LbInteropPlayback.h, #251) or 0 for one thread. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_effect_world_create(
    uint32_t maximumEffects, uint64_t workerThreads, LiberaEffectWorldHandle* outWorld);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_effect_world_advance(
    LiberaEffectWorldHandle world, LiberaEffectFrame* frames, uint32_t count);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_effect_world_release(LiberaEffectWorldHandle world);
/* #256 async advance: the calling thread becomes the world's owner (LIBERA_BUSY during an advance). Claim it on the task
   that advances and back on the game thread after waiting for that task; advance on the game thread a frame with a host
   that is not worker safe (libera_spawnable_host_worker_safe). */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_effect_world_claim_owner_thread(LiberaEffectWorldHandle world);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_worker_safe(uint64_t host, uint32_t* outSafe);
/* Flags: shared batch=1, worker execution=2, pool reuse=4, parallel preparation=8. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_spawnable_host_execution_capabilities(uint64_t host,
                                                                                         uint32_t *flags);

typedef uint32_t LiberaBinding;
typedef int32_t LiberaResult;
typedef struct LiberaCoordinateBasis {
    int32_t axisX, axisY, axisZ;
    double unitsPerMetre;
} LiberaCoordinateBasis;
/* Signed host axes for effect X/right,Y/up,Z/forward. Unity={1,2,3,1},
   Unreal (Z up, X forward)={2,3,1,100}, Godot={1,2,-3,1}. Spatial kinds: position=0,
   physical vector=1, direction=2, normal=3, angular vector=4, transform=5,
   canonical-vertex draw transform=6. Numeric colours are not spatial values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_coordinate_convert(
    const LiberaCoordinateBasis* basis, uint32_t kind, uint32_t toHost,
    const double* source, uint32_t width, double* destination);
/* World Field glue (world-layers.md §8), on the world's owner thread between
   advances, in the basis' host coordinates. W7a: shapes stay registered until
   removed (type 0 sphere: extent[0] radius; 1 capsule: extent[0] radius,
   extent[2] half length along axes[6..8]; 2 box: half size per axis). W7b: read
   the published Fields of the last advance (mode 0 any/1 all/2 none, combine
   0 add/1 max/2 min). §8 part 3: the physics events of the last advance.
   #100 (actor-field.md): strength multiplies the reader's push strength (1 = as
   the node says); channels are four values readers get from the nearest shape;
   ignoredHosts (at most 64, live host handles) are effects that never see it. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaExternalFieldShape {
    uint32_t type, reserved;
    double center[3], axes[9], extent[3], velocity[3];
    double strength, channels[4];
} LiberaExternalFieldShape;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFieldQueryResult {
    double influence, inside, distance, count;
    double direction[3], nearest[3], force[3];
} LiberaFieldQueryResult;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFieldPhysicsEvent {
    double position[3], direction[3];
    double radius, strength;
    uint32_t forceMode, impulse; /* forceMode 0 attract, 1 along direction, 2 vortex */
} LiberaFieldPhysicsEvent;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_external_shape(
    LiberaEffectWorldHandle world, uint64_t id, const char* const* tags, uint32_t tagCount,
    const LiberaExternalFieldShape* shape, const LiberaCoordinateBasis* basis,
    const LiberaSpawnableHostHandle* ignoredHosts, uint32_t ignoredHostCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_remove_external_shape(
    LiberaEffectWorldHandle world, uint64_t id);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_query_fields(
    LiberaEffectWorldHandle world, const char* const* tags, uint32_t tagCount, uint32_t mode, uint32_t combine,
    const double position[3], const LiberaCoordinateBasis* basis, LiberaFieldQueryResult* result);
/* #175 CPU scene-depth collision: the camera's linear depth for Collide Scene Depth, on the world's owner thread
   between advances (one frame late is fine). cameraTransform: row-major, column vectors (Right, Up, Forward,
   Position) in the basis' host coordinates; p00 / p11: the projection's [0][0] and [1][1]. depth: width x height
   floats, row 0 at the top, distance along Forward in host units, 0 = nothing drawn. width or height 0 clears it;
   each side at most 1024. The world copies it. libera_spawnable_host_uses_scene_depth: *uses = 1 when a CPU
   particle system of the host (or its spawned instances) collides with the scene depth, so engines read the depth
   back only then. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSceneDepthImage {
    double cameraTransform[16];
    double p00, p11;
    uint32_t width, height;
    const float* depth;
} LiberaSceneDepthImage;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_scene_depth(
    LiberaEffectWorldHandle world, const LiberaSceneDepthImage* image, const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_uses_scene_depth(
    LiberaSpawnableHostHandle host, uint32_t* uses);
/* #201 Shared Point Sets (docs/design/shared-point-sets.md), on the world's owner thread between advances. The next
   advance hands every effect that reads `name` (asset-rooted, '/'-separated, at most 512 bytes) the points of all its
   publishers. positions: count x 3 doubles in the basis' host coordinates; ids: a stable id a point, unique within the
   call; attributeNames: up to 15 names (never "Alive"); values: count x attributeCount x 4 floats. count 0 removes the
   publisher from the name. LIBERA_INVALID_VALUE_TYPE: the attribute names do not match the name's schema; the
   publisher is kept but not merged and counted in the stats. remove_publisher removes it from every name.
   set_schema fixes a name's attribute names (explicit 1) or hands them back to the first publisher (explicit 0). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSharedPointStats {
    uint32_t structSize;
    uint32_t explicitSchema;
    uint64_t publishers, points, rejectedPublishers, droppedPoints, missingAttributes, readers;
} LiberaSharedPointStats;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_shared_points(
    LiberaEffectWorldHandle world, uint64_t publisher, const char* name, const double* positions, const uint64_t* ids,
    uint32_t count, const char* const* attributeNames, uint32_t attributeCount, const float* values,
    const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_remove_shared_point_publisher(
    LiberaEffectWorldHandle world, uint64_t publisher);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_shared_point_schema(
    LiberaEffectWorldHandle world, const char* name, const char* const* attributeNames, uint32_t attributeCount,
    uint32_t explicitSchema);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_shared_point_stats(
    LiberaEffectWorldHandle world, const char* name, LiberaSharedPointStats* stats);
/* #203 stage C: dangling reads, the shared names effects read at the last advance that no accepted publisher fills,
   in name order. count: how many; read: entry index copied into name (UTF-8, NUL-ended, truncated to capacity - 1
   bytes), *length the full byte length. Engines warn when a name stays dangling (nothing publishes what an effect
   reads). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_dangling_shared_reads(
    LiberaEffectWorldHandle world, uint32_t* count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_dangling_shared_read(
    LiberaEffectWorldHandle world, uint32_t index, char* name, uint32_t capacity, uint32_t* length);
/* #144 stage 5: the World Field origin F, host coordinates (double). Effects exchange Field data relative to F;
   unset, F is the first effect's origin at the first advance. Moving it clears the lingering wind. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_field_origin(
    LiberaEffectWorldHandle world, const double position[3], const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_get_field_origin(
    LiberaEffectWorldHandle world, const LiberaCoordinateBasis* basis, double position[3]);
/* outCount = all events; at most capacity are written. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_physics_events(
    LiberaEffectWorldHandle world, const LiberaCoordinateBasis* basis, LiberaFieldPhysicsEvent* events,
    uint32_t capacity, uint32_t* outCount);
typedef struct LiberaEffectTimeSnapshot {
    double realTime, effectTime, realDelta, effectDelta, timeScale;
} LiberaEffectTimeSnapshot;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_time_scale(
    LiberaSpawnableHostHandle host, double ratio);
/* #257: how many signal firings with a value (root and instance together) the effect accepts between two advances,
   1 to 65536 (default 256, the platform profile's signalValuesPerFrame). The next returns LIBERA_QUEUE_REJECTED and is
   counted (LIBERA_STATISTICS_SIGNAL_VALUE_REJECTS). Firings are not queued: a larger limit costs no memory. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_signal_values_per_frame(
    LiberaSpawnableHostHandle host, uint32_t limit);
/* #263: the limit in use (what an engine shows next to LIBERA_STATISTICS_SIGNAL_VALUE_REJECTS). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_signal_values_per_frame(
    LiberaSpawnableHostHandle host, uint32_t* limit);
/* #213: the root instance's seed (default 0), as the game sets it per placed effect; set it before the first advance.
   instance_seed returns the seed in use (the effect's Fixed Seed when it has one), which the engine gives the root's
   GPU programs as EmitterSeed. A spawned instance's seed is its Spawn event's seed. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_seed(
    LiberaSpawnableHostHandle host, uint32_t seed);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_seed(
    LiberaSpawnableHostHandle host, uint32_t* seed);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_time_snapshot(
    LiberaSpawnableHostHandle host, LiberaEffectTimeSnapshot* snapshot);
/* #144: particle values are float (binary32), as the simulation stores them. 48 bytes. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuParticleSnapshot {
    uint64_t id;
    float position[3];
    float color[4];
    float size[2];
    float reserved;
} LiberaCpuParticleSnapshot;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuParticleTiming { double age, life; } LiberaCpuParticleTiming;
typedef struct LiberaCpuParticleMaterialValues { float standard[4], color[4], custom[16]; } LiberaCpuParticleMaterialValues;

/* Snapshot record, independent of the C++ topology ABI. UUID byte order is
   the same 16-byte order accepted by the other scoped particle calls. */
#pragma pack(push, 8)
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuTopologyNode {
    uint64_t scope;
    uint8_t owner[16];
    uint64_t instance;
    uint64_t generation;
    uint8_t system[16];
    uint64_t particle;
    double position[3];
    uint64_t group;
    int64_t order;
} LiberaCpuTopologyNode;
#pragma pack(pop)

/* Complete per-system lifecycle records; Birth=0, Death=1. Death position is
   zero and unused. UUIDs are supplied separately, in canonical network byte
   order as for LiberaCpuTopologyNode and other scoped calls. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuTopologyLifecycleEvent {
    uint32_t kind, reserved;
    uint64_t particle;
    double position[3];
} LiberaCpuTopologyLifecycleEvent;

/* Explicitly opt in at construction; the legacy constructor is unchanged. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create_with_cpu_topology(
    const uint8_t* bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, const LiberaCpuTopologyJournalOptions* journal,
    LiberaSpawnableHostHandle* outHost);

/* One coordinator per scope/system captures once per epoch. Each output buffer
   and scratch buffer is caller-owned, aligned to 8, distinct and nonoverlapping
   with all other buffers and scalar outputs. The system UUID may overlap
   scratch: it is copied before scratch construction. Other input/output alias
   combinations remain prohibited. Scratch storage is raw,
   writable, at least eventCapacity*40 and nodeCapacity*104 bytes respectively.
   Zero capacity allows NULL for the corresponding output and scratch. Buffers
   are borrowed only for this call and no topology is built. On error counts,
   epoch and token are zero, outputs unchanged, scratch unspecified. Short
   output/scratch capacity never drains. A successful capture blocks stepping
   and other captures until commit/abort. Retain the batch and matching nodes
   during sequential-update retries; commit only after the update succeeds.
   Abort marks the host NotReady. Each Draw validates the shared capture's
   epoch before submitting; Busy or any error forbids old geometry. Retirement,
   reset, stop, force, failure and generation changes invalidate old state.
   The host does not expose a non-draining pending event count here: temporary
   C++ objects are constructed and destroyed for the full output capacities,
   so each call costs O(eventCapacity + nodeCapacity) in addition to host work.
   Owner thread/job boundary only; no concurrent direct native host access. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_capture(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16],
    LiberaCpuTopologyLifecycleEvent* events, uint32_t eventCapacity,
    void* eventScratch, uint64_t eventScratchBytes, uint32_t* eventCount,
    LiberaCpuTopologyNode* nodes, uint32_t nodeCapacity,
    void* nodeScratch, uint64_t nodeScratchBytes, uint32_t* nodeCount,
    uint64_t* epoch, uint64_t* token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_commit(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_abort(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_validate(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t epoch);

/* Opt-in complete topology snapshot, sorted by identity. Call only at an
   owner/job boundary, with no concurrent direct native host access.
   The ABI owner/registry guard covers generation validation, live-count
   lookup and snapshot copy as one operation; pending debug jobs are rejected.
   hostGeneration must be the value obtained from
   libera_spawnable_debug_generation for this host lifetime. Zero container and
   instance select root; a child requires both nonzero. No fallback is made
   for stale generations or missing scopes/systems.

   Caller owns distinct, non-overlapping nodes, scratch, input UUIDs and
   written storage throughout the call, except systemId may overlap scratch.
   For capacity > 0, scratch must be
   writable raw storage suitable for C++17 placement objects, aligned to 8
   bytes, and contain
   at least capacity * sizeof(LiberaCpuTopologyNode) bytes. NULL nodes/scratch
   are allowed only at capacity=0. Capacity must cover the entire live system;
   this is not a paginated read. On any failure *written=0 and nodes is
   unchanged. Scratch is always unspecified after the call; temporary C++
   objects are constructed only for the live count after host validation and
   are destroyed before return. The snapshot is
   historical after a simulation step; rebind/rebuild before consuming it and
   discard it on reset/release or scope retirement. Position is simulation
   space, group=0, order=particle spawn ID. No memory is retained by the host. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_topology_snapshot(
    LiberaSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], LiberaCpuTopologyNode* nodes,
    uint32_t capacity, void* scratch, uint64_t scratchBytes, uint32_t* written);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleMaterialValues* values,
    uint32_t capacity, uint32_t* written);
/* customSlots is NULL (identity) or 16 source slot indices for renderer-local packing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LiberaCpuParticleMaterialValues* values, uint32_t capacity, uint32_t* written);
/* Caller owns capacity * slotCount floats. Both count and capacity are explicit. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension,
    uint32_t* width, uint32_t* height, uint64_t* floats);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_custom(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float* values, uint32_t capacity, uint32_t* written);
/* Render Graph (#94) for engines bound through the C ABI. A program is a validated
   LFRG binary; one handle owns one single-thread evaluator. The view is the camera
   in effect world space (row-major, column-vector; columns Right, Up, Forward,
   Position); the context is the simulation-to-effect-world draw matrix and draw
   scale. Outputs are count * stride doubles in effect world space. */
typedef struct LiberaRenderGraphObject* LiberaRenderGraphHandle;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRenderParticle {
    double position[3];
    double velocity[3];
    double color[4];
    double size[2];
    double age;
    double life;
    uint64_t id;
    double rotation;       /* #127: roll in radians */
    double orientation[4]; /* #127: quaternion x, y, z, w (identity 0, 0, 0, 1) */
    double tangent[3];     /* #128: a ribbon point's strip direction (libera_ribbon_tangents); zero otherwise */
} LiberaRenderParticle;
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaRenderGraphOutput {
    char id[64];
    uint32_t offset;
    uint32_t width;
    uint32_t space; /* None=0, Position=1, Direction=2, Vector=3, Length=4 */
} LiberaRenderGraphOutput;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_create(
    const uint8_t* bytes, uint64_t size, LiberaRenderGraphHandle* out);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_destroy(LiberaRenderGraphHandle graph);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_info(
    LiberaRenderGraphHandle graph, uint32_t* stride, uint32_t* outputCount, uint32_t* customSlotCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_output(
    LiberaRenderGraphHandle graph, uint32_t index, LiberaRenderGraphOutput* out);
/* The drawing view in effect space: cameraToWorld is row-major with columns Right, Up, Forward and Position;
   projection (#124, docs/design/camera-views.md) is mode (0 perspective / 1 orthographic), vertical field of view
   in radians or orthographic height in metres, aspect = width / height, near in metres. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_view(
    LiberaRenderGraphHandle graph, const double cameraToWorld[16], const double projection[4]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_context(
    LiberaRenderGraphHandle graph, const double drawMatrix[16], double drawScale);
/* Host quality for Scalability / Quality Tier nodes, same values as
   libera_instance_set_quality. Without it (or when availability is not Known) the graph reads High. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_quality(
    LiberaRenderGraphHandle graph, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
/* #290: what Finish State nodes read, as libera_spawnable_host_finish_state gives it. Call it after set_quality, which
   resets it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_finish_state(
    LiberaRenderGraphHandle graph, const double values[3]);
/* custom holds customStride doubles per particle (customStride >= customSlotCount;
   NULL when 0); out holds count * stride doubles. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_evaluate(
    LiberaRenderGraphHandle graph, const LiberaRenderParticle* particles, uint64_t count,
    const double* custom, uint64_t customStride, double* out);
/* #168 the draw order of count evaluated particles (liberafx/LbParticleSort.h): mode 0 none, 1 view depth, 2 distance,
   3 oldest first, 4 youngest first; #226 method 0 exact, 1 cells (resolution = cells per axis 2..8), 2 buckets
   (resolution 16..512), the approximate methods for view depth and distance only. outputs are the
   libera_render_graph_evaluate results (effect space, stride doubles each, the position at positionOffset);
   cameraToWorld is the view given to libera_render_graph_set_view. keys is count floats of caller scratch, work
   libera_particle_sort_work_words uint32 (NULL when 0); order receives the particle indices in draw order. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sort(uint32_t mode, uint32_t method,
    uint32_t resolution, const double cameraToWorld[16], const double* outputs, uint64_t stride,
    uint64_t positionOffset, const LiberaRenderParticle* particles, uint64_t count, float* keys, uint32_t* work,
    uint32_t* order);
/* #226 uint32 words of work scratch libera_particle_sort needs (0 for exact or invalid settings). */
LIBERA_INTEROP_API uint64_t LIBERA_INTEROP_CALL libera_particle_sort_work_words(uint32_t mode, uint32_t method,
    uint32_t resolution, uint64_t count);
/* #226 the per-frame plan of a GPU renderer's Cells / Buckets sort over its Fixed bounds box (effect space centre and
   half size): 16 header words (method, digits, cellsPerAxis, mode, boxMin xyz, invCell xyz, keyMin, keyScale as
   float bits, 2 zero) and then 512 cell ranks, 528 uint32 in all (liberafx/LbParticleSort.h GpuParticleSortPlan). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_particle_sort_plan(uint32_t mode, uint32_t method,
    uint32_t resolution, const double cameraToWorld[16], const double boxCentre[3], const double boxExtent[3],
    uint32_t plan[528]);
/* Render Graph inputs of live CPU particles, capacity 1..256: simulation-space
   particles and customStride doubles of custom attribute slots each (custom may
   be NULL when customStride is 0). Root scope uses a zero container and instanceId=0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_render(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaRenderParticle* particles,
    uint32_t capacity, uint32_t* written, double* custom, uint32_t customStride);
/* Caller-owned arrays, capacity 1..256. timings may be NULL. Root scope uses a
   zero container and instanceId=0. written may be shorter at the live range end. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleSnapshot* snapshots,
    LiberaCpuParticleTiming* timings, uint32_t capacity, uint32_t* written);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuParticleEvent {
    uint8_t systemId[16];
    uint8_t nodeId[16];
    uint64_t particleId;
    double time;
    double values[4];
    uint32_t kind;
    uint32_t width;
} LiberaCpuParticleEvent;
/* #110 Bake: the root effect's Simulation Field `field` (World Field table row) velocity grid: dims, cubic cell
   size (m) and xyz floats per cell, x fastest. Call with values = NULL to get the count. */
/* #110 Bake (Flow Map): samples the root effect's World Field `field` at `count` effect-space positions (xyz
   doubles each) after the last advance; out receives force xyz, influence, distance and direction xyz (8 doubles
   per position; for an SDF Field the signed distance and the outward normal, #111). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_sample(
    LiberaSpawnableHostHandle host, uint32_t field, const double* positions, uint64_t count, double* out);
/* #110 Point Set freeze (editor bake): the root effect's Point Set `index` (package order) as built now, 12 floats a
   point (position 3, normal 3, colour 4, uv0 2; effect space) and its primitives (*primitive 0 points, 1 lines as index
   pairs, 2 triangles as triples). pointFloats, indexCount and primitive are always set; LIBERA_INSUFFICIENT_WORK when a
   buffer is null or too small (nothing written). Curve sets are refused (LIBERA_INVALID_ARGUMENT). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_freeze(
    LiberaSpawnableHostHandle host, uint32_t index, float* points, uint64_t pointCapacity, uint64_t* pointFloats,
    uint32_t* indices, uint64_t indexCapacity, uint64_t* indexCount, uint32_t* primitive);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_grid(
    LiberaSpawnableHostHandle host, uint32_t field, uint32_t outDims[3], double* outCell,
    float* values, uint64_t capacity, uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t systemId[16], uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t systemId[16], uint32_t index, LiberaCpuParticleSnapshot* out);
/* Field topology (W4): what Field `field` (index in the scope's Field table;
   it must remember) holds now, in capture order: id = capture order,
   effect-space position, white, size 1. written < capacity ends the read.
   A zero container UUID and instanceId=0 select the root effect. */
/* #103 Engine Mesh Point Sets. point_set_mesh_identities writes the asset identities the
   package's Point Sets need as NUL-terminated UTF-8 strings one after another (bytes = the
   total size, count = how many); with too small a capacity it writes nothing and returns
   LIBERA_INSUFFICIENT_WORK with bytes and count set. set_point_set_mesh supplies one mesh in
   host space (the mesh's units and axes; the host's coordinate basis converts it; triangles as
   index triples); vertexCount 0 clears it.
   Vertices are LiberaProceduralModelVertex (LbProceduralModel.h): 18 floats each. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh(
    LiberaSpawnableHostHandle host, const char* identity, const struct LiberaProceduralModelVertex* vertices, uint32_t vertexCount,
    const uint32_t* indices, uint32_t indexCount);
/* #102 Engine Textures read by Point Texture (docs/design/morph-colors.md). point_set_texture_identities lists the asset
   identities the package's Point Attributes read (buffer rules as point_set_mesh_identities). set_point_set_texture sends
   one texture once: width x height RGBA8 texels (4 bytes each, no row padding), row 0 at UV v = 0 of the engine's own
   meshes; srgb 1 when R, G and B are sRGB-encoded (read back as linear). At most 2048 a side; width or height 0
   clears it. The sets that read it are coloured again at the next step. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_texture_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_texture(
    LiberaSpawnableHostHandle host, const char* identity, uint32_t width, uint32_t height, const uint8_t* rgba, uint32_t srgb);
/* #103 phase 5, Skeletal Mesh Point Sets: skinned_mesh_identities lists the identities above that are
   skeletal (same buffer rules). After set_point_set_mesh (the reference pose), set_point_set_mesh_skin
   gives four bone indices and weights per vertex once; set_point_set_mesh_pose gives boneCount row-major
   3x4 matrices (reference pose to current pose, host space) before each step. boneNames (may be null):
   boneCount UTF-8 bone names, each ending in '\0', boneNamesBytes in all (bone groups in Point Set Weight). */
/* #105 curve preview (editor viewer; no host): evaluates knots as Core's curve Point Set does. knots: count x 16 floats
   (position 3, arrive 3, leave 3, up 3, roll, scale 3); type 0 Bezier, 1 Catmull-Rom. Writes, a segment after the other,
   33 samples at equal lengths (u = j / 32), 14 floats each: position 3, normal 3, tangent 3, binormal 3, length from the
   start, global u. samples may be null: then *floats is the size needed and LIBERA_INSUFFICIENT_WORK is returned, as it
   is when capacity (floats) is too small. */
/* Metaball Renderer (docs/design/metaball-renderer.md) for hosts without C++: Core's Marching Cubes mesher.
   spheres: count x 9 floats (position 3, radius, weight, color 4). Writes the triangle list (three vertices a
   triangle, no index buffer), 12 floats a vertex: position 3, normal 3, uv 2, color 4, in the spheres' space.
   *vertexCount is the vertex count; LIBERA_INSUFFICIENT_WORK when vertices is null or vertexCapacity (vertices)
   is smaller (nothing written). maxGridResolution is clamped to 8..96. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_build(
    const float* spheres, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
    float* vertices, uint32_t vertexCapacity, uint32_t* vertexCount);
/* The Marching Cubes triangle table the GPU Metaball kernels read (TriTable buffer): 4096 int32
   (256 cases x 16 edge indices, -1 terminated). capacity is in int32s. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_tri_table(int32_t* table, uint32_t capacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_curve_preview(
    const float* knots, uint32_t count, uint32_t type, uint32_t closed, float* samples, uint32_t capacity, uint32_t* floats);
/* #106 Point Attributes preview (editor viewer; no host): runs an LFPA rule (the compiled per-point graph) over count
   Core vertices (18 floats each: position 3, normal 3, tangent 4, uv0 2, uv1 2, color 4) and writes count RGBA colours,
   as the runtime does when it builds the Point Set. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_attributes_preview(
    const uint8_t* rule, uint32_t ruleBytes, const float* vertices, uint32_t count, float* colors);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_skinned_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_skin(
    LiberaSpawnableHostHandle host, const char* identity, const uint16_t* bones, const float* weights, uint32_t vertexCount,
    uint32_t boneCount, const char* boneNames, uint32_t boneNamesBytes);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_pose(
    LiberaSpawnableHostHandle host, const char* identity, const float* matrices, uint32_t boneCount);
/* #101 material sections, after set_point_set_mesh: section k covers triangles [first[k], first[k + 1]) (first[0] = 0,
   sub-meshes in order); names (may be null): sectionCount UTF-8 names, each ending in '\0', namesBytes in all. They
   select parts of the mesh in Point Set Weight (Sections). A new mesh clears them. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_sections(
    LiberaSpawnableHostHandle host, const char* identity, const uint32_t* first, uint32_t sectionCount,
    const char* names, uint32_t namesBytes);
/* Morphs (blend shapes / morph targets, <= 256): set_point_set_mesh_morphs once after the mesh, morphCount blocks
   of vertexCount * 6 floats (position delta, normal delta; host space); set_point_set_mesh_morph_weights gives a
   weight a morph whenever they change. Reads add sum(weight * delta) before skinning. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morphs(
    LiberaSpawnableHostHandle host, const char* identity, const float* deltas, uint32_t vertexCount, uint32_t morphCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morph_weights(
    LiberaSpawnableHostHandle host, const char* identity, const float* weights, uint32_t morphCount);
/* #105 Engine Splines. point_set_curve_slots writes the Engine Spline slot names the package's Point Sets need
   (NUL-terminated UTF-8, one after another; buffer rules as point_set_mesh_identities) and, when maxima is not null,
   each slot's most splines into maxima[0..count). set_point_set_curve supplies spline `index` (0 to most - 1) of a
   slot: count knots of 16 floats (position 3, arrive 3, leave 3 as offsets from the knot, up 3 (zero: free), roll in
   radians, scale 3) in host space; type 0 Bezier, 1 Catmull-Rom; count 0 clears it. Resend whenever it changes.
   External Points: point_set_point_slots lists their slots (same buffer rules); set_point_set_points supplies a slot's
   points as LiberaProceduralModelVertex in host space (no triangles); count 0 clears it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_curve_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* maxima, uint32_t maximaCapacity,
    uint32_t* bytes, uint32_t* count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_curve(
    LiberaSpawnableHostHandle host, const char* slot, uint32_t index, uint32_t type, uint32_t closed, const float* knots, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_point_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_points(
    LiberaSpawnableHostHandle host, const char* slot, const struct LiberaProceduralModelVertex* vertices, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_field_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LiberaCpuParticleSnapshot* out, uint32_t capacity, uint32_t* written);
/* W6-1: the scope's World Field bindings packed for GPU particles
   (world_field::pack layout) as of the last advance. Copies min(capacity, words)
   words to out (out may be null when capacity is 0); *words is the full size,
   0 when no Field is read by GPU particles or the scope has no CPU world.
   A zero container UUID and instanceId=0 select the root effect. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_gpu_data(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t* out, uint32_t capacity, uint32_t* words);
/* #140 GPU particles and GPU topologies as Point Set sources (docs/design/gpu-point-set-sources.md). gpu_point_set_read_back
   sets *wanted to 1 when a CPU reader of the scope reads Point Set `set` (a GPU source): only then the engine reads its
   snapshot region back. set_gpu_point_set hands over one read-back region (count = gpu_point_set::regionWords words,
   liberafx/LbGpuPointSetSource.h); it becomes the set CPU readers see from the next advance. INVALID_ARGUMENT when the
   set is not a GPU source or the region does not match it. A zero container UUID and instanceId=0 select the root
   effect. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_point_set_read_back(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, uint32_t* wanted);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_point_set(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, const uint32_t* words,
    uint64_t count);
/* #140 reference regions: what GpuPointSetParticles / GpuPointSetTopology write for the same inputs (Core's
   gpu_point_set::publishParticles / publishTopology), so engine tests compare the GPU's region with the CPU's word for word.
   particles: `slots` particles of 80 bytes (the GPU particle layout); topology: GpuTopology's points (12 floats each,
   pointCapacity of them), segment starts (segmentCount) and built point count. out receives regionWords(points,
   primitives) words; *words is set to that count (call with out = NULL to size). #175 events (0..3): with event kinds the
   particles are a system's Events buffer (slots = 2 x capacity: Emit Event copies, then deaths). 4 (#193): its broken links
   (slots = 10 x capacity; 8 words a point more for PointA and PointB). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_point_set_reference_particles(
    const void* particles, uint32_t slots, uint32_t points, uint32_t events, uint32_t* out, uint64_t capacity, uint64_t* words);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_point_set_reference_topology(
    const float* points, uint32_t built, uint32_t pointCapacity, const uint32_t* segments, uint32_t segmentCount,
    uint32_t pointLimit, uint32_t primitiveLimit, uint32_t* out, uint64_t capacity, uint64_t* words);
/* W6-3 / W8-5: GPU particle system `source` (engine-chosen id) as a World Field source with
   tagCount UTF-8 tags; points are count xyz triples in effect space (one per occupied cell of the
   engine's GPU reduction) and ids one stable cell key per point. tagCount 0 removes the source.
   Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count);
/* *collected = 1 when a Collect Libera Particles Field took GPU source `source` in the last
   advance (engines reduce and read back only then). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected);
/* Fluid Field (docs/design/field-kinds.md 7.1): engine fluid `source` (engine-chosen id) as a World
   Field source with tagCount UTF-8 tags. domainToEffect: 16 doubles, row-major with column vectors,
   the fluid's domain metres to effect world. The grid fills [boxMin, boxMin + boxSize] (3 doubles
   each, domain metres) with dims[3] cells (each 1..64, at most 32768 in all); cells holds 4 floats a
   cell (velocity along the domain axes in m/s, density), x fastest. tagCount 0 removes the source.
   Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* domainToEffect, const double* boxMin, const double* boxSize, const uint32_t* dims,
    const float* cells);
/* *collected = 1 when a Collect Libera Fluids Field took fluid source `source` in the last advance
   (engines reduce and read back only then). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected);
/* Particle Field (docs/design/field-kinds.md 10.6): GPU particle system grid `source` (engine-chosen id) for Field
   table row `field` (the program's particleFields entry), gathered by the GPU pass (shader module GpuFieldGather) and
   read back: dims[3] cells (each 1..64, at most 32768 in all), 4 fixed-point words a cell, x fastest
   (liberafx/LbParticleField.h). Null dims or cells remove the source. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_particle_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t field, const uint32_t* dims, const uint32_t* cells);
/* *collected = 1 when a Particle Field took source `source` in the last advance (engines gather and read back only
   then; register once with a zero grid to find out). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_particle_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected);
/* Optional animation timing. The existing 80-byte particle snapshot is unchanged.
   A zero container UUID and instanceId=0 select the root effect. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_timing(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t index, double* outAge, double* outLife);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_pop_event(
    LiberaSpawnableHostHandle host, LiberaCpuParticleEvent* out, uint32_t* hasEvent);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t index, LiberaCpuParticleSnapshot* out);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_pop_event(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    LiberaCpuParticleEvent* out, uint32_t* hasEvent);
enum {
    LIBERA_OK = 0, LIBERA_INVALID_ARGUMENT = 1, LIBERA_INVALID_BINARY = 2,
    LIBERA_UNSUPPORTED_BINARY = 3, LIBERA_INSUFFICIENT_WORK = 4,
    LIBERA_BUSY = 5, LIBERA_QUEUE_REJECTED = 6, LIBERA_NOT_READY = 7,
    LIBERA_NODE_NOT_FOUND = 8, LIBERA_DIVIDE_BY_ZERO = 9, LIBERA_NON_FINITE = 10,
    LIBERA_INVALID_VALUE_TYPE = 11, LIBERA_UNKNOWN_CUSTOM_NODE = 12,
    LIBERA_INVALID_HANDLE = 13, LIBERA_INSTRUCTION_BUDGET_EXCEEDED = 14,
    LIBERA_OUT_OF_MEMORY = 15, LIBERA_INTERNAL_ERROR = 16,
    LIBERA_COUNTER_OVERFLOW = 17, LIBERA_ARITHMETIC_OVERFLOW = 18
};
typedef enum LiberaValueType {
    LIBERA_VALUE_TYPE_NONE = 0, LIBERA_VALUE_TYPE_FLOAT = 1, LIBERA_VALUE_TYPE_INT32 = 2,
    LIBERA_VALUE_TYPE_VECTOR2 = 3, LIBERA_VALUE_TYPE_VECTOR3 = 4,
    LIBERA_VALUE_TYPE_VECTOR4 = 5, LIBERA_VALUE_TYPE_COLOR = 6,
    LIBERA_VALUE_TYPE_ENUM = 7, LIBERA_VALUE_TYPE_MATRIX3X3 = 8,
    LIBERA_VALUE_TYPE_MATRIX3X4 = 9, LIBERA_VALUE_TYPE_MATRIX4X4 = 10, LIBERA_VALUE_TYPE_UNKNOWN = 255
} LiberaValueType;
enum { LIBERA_GENERATOR_SPAWN = 1, LIBERA_GENERATOR_STOP = 2, LIBERA_GENERATOR_DESTROY = 3 };

/* These are host ABI records, not packed bytecode/wire overlays. Preserve the
   layout even when an includer's current packing differs. They are not SIMD
   vectors: values require 8-byte alignment, atlas/vertices require 4, not 16. */
#pragma pack(push, 8)
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaValue {
    double x, y, z, w;
    uint32_t componentCount;
    uint32_t reserved;
} LiberaValue;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaAtlasFrame {
    uint32_t frameIndex;
    float u, v, width, height;
} LiberaAtlasFrame;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaSpriteVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
} LiberaSpriteVertex;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGeneratorCapture {
    uint8_t nodeId[16];
    uint32_t inputSlot, component;
    double value;
} LiberaGeneratorCapture;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGeneratorEvent {
    uint32_t kind, reserved;
    uint8_t containerId[16];
    LiberaGeneratorInstance instanceId;
    double startTime;
    uint64_t seed;
} LiberaGeneratorEvent;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGeneratorSignalEvent {
    uint8_t containerId[16];
    LiberaGeneratorInstance instanceId;
    uint8_t nodeId[16];
    double time;
    uint64_t seed;
} LiberaGeneratorSignalEvent;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGeneratorLifecycle {
    uint8_t onStartNodeId[16], lifeNodeId[16];
    uint32_t flags, instructionBudget;
} LiberaGeneratorLifecycle;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLifetimeSample {
    double age, remaining, normalizedAge;
    uint32_t expired, infinite;
} LiberaLifetimeSample;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaScheduledEvent {
    double time;
    uint64_t token;
} LiberaScheduledEvent;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableBinding {
    uint8_t containerId[16];
    uint8_t signalTypeId[16];
    LiberaGeneratorPool pool;
    uint32_t inputCount, reserved;
    uint8_t widths[4], colors[4];
    uint8_t templateNodeIds[4][16];
} LiberaSpawnableBinding;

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
} LiberaGameIoEvent;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableHostEvent {
    uint32_t kind, reserved;
    uint8_t containerId[16];
    LiberaGeneratorInstance instanceId;
    double time;
    uint64_t seed;
    uint8_t signalNodeId[16];
    LiberaGeneratorInstance parentInstanceId; /* Spawn: parent template instance, 0 = effect root */
} LiberaSpawnableHostEvent;
#pragma pack(pop)

#if defined(__cplusplus)
#define LIBERA_INTEROP_ASSERT(expression) static_assert(expression, "LiberaFx ABI layout")
#define LIBERA_INTEROP_ALIGNOF(type) alignof(type)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define LIBERA_INTEROP_ASSERT(expression) _Static_assert(expression, "LiberaFx ABI layout")
#define LIBERA_INTEROP_ALIGNOF(type) _Alignof(type)
#endif
#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaValue) == 40 && LIBERA_INTEROP_ALIGNOF(LiberaValue) == 8);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleSnapshot) == 48 && offsetof(LiberaCpuParticleSnapshot, color) == 20);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuTopologyJournalOptions) == 16 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCpuTopologyJournalOptions) == 4 &&
    offsetof(LiberaCpuTopologyJournalOptions, version) == 0 &&
    offsetof(LiberaCpuTopologyJournalOptions, eventCapacityPerSystem) == 4 &&
    offsetof(LiberaCpuTopologyJournalOptions, maxStreamsPerEpoch) == 8 &&
    offsetof(LiberaCpuTopologyJournalOptions, reserved) == 12);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuTopologyLifecycleEvent) == 40 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCpuTopologyLifecycleEvent) == 8 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, kind) == 0 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, reserved) == 4 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, particle) == 8 &&
    offsetof(LiberaCpuTopologyLifecycleEvent, position) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuTopologyNode) == 104 && LIBERA_INTEROP_ALIGNOF(LiberaCpuTopologyNode) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaCpuTopologyNode, scope) == 0 &&
    offsetof(LiberaCpuTopologyNode, owner) == 8 && offsetof(LiberaCpuTopologyNode, instance) == 24 &&
    offsetof(LiberaCpuTopologyNode, generation) == 32 && offsetof(LiberaCpuTopologyNode, system) == 40 &&
    offsetof(LiberaCpuTopologyNode, particle) == 56 && offsetof(LiberaCpuTopologyNode, position) == 64 &&
    offsetof(LiberaCpuTopologyNode, group) == 88 && offsetof(LiberaCpuTopologyNode, order) == 96);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleTiming) == 16 && LIBERA_INTEROP_ALIGNOF(LiberaCpuParticleTiming) == 8);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleMaterialValues) == 96 && offsetof(LiberaCpuParticleMaterialValues, custom) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleEvent) == 88 && offsetof(LiberaCpuParticleEvent, values) == 48);
LIBERA_INTEROP_ASSERT(offsetof(LiberaValue, x) == 0 && offsetof(LiberaValue, y) == 8 &&
    offsetof(LiberaValue, z) == 16 && offsetof(LiberaValue, w) == 24 &&
    offsetof(LiberaValue, componentCount) == 32 && offsetof(LiberaValue, reserved) == 36);
LIBERA_INTEROP_ASSERT(sizeof(LiberaAtlasFrame) == 20 && LIBERA_INTEROP_ALIGNOF(LiberaAtlasFrame) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaAtlasFrame, frameIndex) == 0 && offsetof(LiberaAtlasFrame, u) == 4 &&
    offsetof(LiberaAtlasFrame, v) == 8 && offsetof(LiberaAtlasFrame, width) == 12 &&
    offsetof(LiberaAtlasFrame, height) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpriteVertex) == 36 && LIBERA_INTEROP_ALIGNOF(LiberaSpriteVertex) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpriteVertex, x) == 0 && offsetof(LiberaSpriteVertex, y) == 4 &&
    offsetof(LiberaSpriteVertex, z) == 8 && offsetof(LiberaSpriteVertex, u) == 12 &&
    offsetof(LiberaSpriteVertex, v) == 16 && offsetof(LiberaSpriteVertex, r) == 20 &&
    offsetof(LiberaSpriteVertex, g) == 24 && offsetof(LiberaSpriteVertex, b) == 28 &&
    offsetof(LiberaSpriteVertex, a) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorCapture) == 32 && LIBERA_INTEROP_ALIGNOF(LiberaGeneratorCapture) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorCapture, nodeId) == 0 &&
    offsetof(LiberaGeneratorCapture, inputSlot) == 16 && offsetof(LiberaGeneratorCapture, component) == 20 &&
    offsetof(LiberaGeneratorCapture, value) == 24);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorEvent) == 48 && LIBERA_INTEROP_ALIGNOF(LiberaGeneratorEvent) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorEvent, containerId) == 8 &&
    offsetof(LiberaGeneratorEvent, instanceId) == 24 && offsetof(LiberaGeneratorEvent, startTime) == 32 &&
    offsetof(LiberaGeneratorEvent, seed) == 40);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorSignalEvent) == 56 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGeneratorSignalEvent) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorSignalEvent, instanceId) == 16 &&
    offsetof(LiberaGeneratorSignalEvent, nodeId) == 24 &&
    offsetof(LiberaGeneratorSignalEvent, time) == 40 &&
    offsetof(LiberaGeneratorSignalEvent, seed) == 48);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorLifecycle) == 40 && LIBERA_INTEROP_ALIGNOF(LiberaGeneratorLifecycle) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorLifecycle, flags) == 32 &&
    offsetof(LiberaGeneratorLifecycle, instructionBudget) == 36);
LIBERA_INTEROP_ASSERT(sizeof(LiberaLifetimeSample) == 32 && LIBERA_INTEROP_ALIGNOF(LiberaLifetimeSample) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaLifetimeSample, age) == 0 &&
    offsetof(LiberaLifetimeSample, remaining) == 8 && offsetof(LiberaLifetimeSample, normalizedAge) == 16 &&
    offsetof(LiberaLifetimeSample, expired) == 24 && offsetof(LiberaLifetimeSample, infinite) == 28);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpawnableBinding) == 120 && LIBERA_INTEROP_ALIGNOF(LiberaSpawnableBinding) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpawnableBinding, containerId) == 0 &&
    offsetof(LiberaSpawnableBinding, signalTypeId) == 16 && offsetof(LiberaSpawnableBinding, pool) == 32 &&
    offsetof(LiberaSpawnableBinding, inputCount) == 40 && offsetof(LiberaSpawnableBinding, widths) == 48 &&
    offsetof(LiberaSpawnableBinding, colors) == 52 && offsetof(LiberaSpawnableBinding, templateNodeIds) == 56);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpawnableSignalInputBinding) == 72 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpawnableSignalInputBinding) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpawnableSignalInputBinding, signalTypeId) == 16 &&
    offsetof(LiberaSpawnableSignalInputBinding, pool) == 32 &&
    offsetof(LiberaSpawnableSignalInputBinding, proxyNodeId) == 40 &&
    offsetof(LiberaSpawnableSignalInputBinding, signalNodeId) == 56);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGameIoEvent) == 160 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGameIoEvent) == 8);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpawnableHostEvent) == 72 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpawnableHostEvent) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpawnableHostEvent, containerId) == 8 &&
    offsetof(LiberaSpawnableHostEvent, instanceId) == 24 &&
    offsetof(LiberaSpawnableHostEvent, time) == 32 &&
    offsetof(LiberaSpawnableHostEvent, seed) == 40 &&
    offsetof(LiberaSpawnableHostEvent, signalNodeId) == 48 &&
    offsetof(LiberaSpawnableHostEvent, parentInstanceId) == 64);
#undef LIBERA_INTEROP_ASSERT
#undef LIBERA_INTEROP_ALIGNOF
#endif

/* All lengths are element counts except byteCount. Pointers are borrowed only
   during the call, must address valid storage, and must not alias output arrays.
   IDs are 16 bytes in compiler/Guid big-endian order, not Windows GUID layout.
   Calls serialize internally; ordinary evaluation executes on the caller.
   Effect-world batches exclusively hand eligible Core work to joined lanes.
   Native work/default allocations are explicitly aligned to at least 16 bytes.
   No borrowed work/GPU buffer API is exposed. Output POD arrays need only their
   declared type alignment; never cast their lanes to aligned SIMD vectors.
   Buffers are allocated only during create. Bind tokens once before frame loops.
   Tokens are instance-local; never use them with another instance. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_abi_version(void);
/* Instances retain program ownership even after its public handle is released. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_program_release(LiberaProgram program);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_create(
    LiberaProgram program, LiberaInstance* outInstance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_release(LiberaInstance instance);
/* Set before each evaluation for Effect Age and Delta Time nodes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_time_context(
    LiberaInstance instance, double effectTime, double frameDelta);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_quality(
    LiberaInstance instance, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bind_value(
    LiberaInstance instance, const uint8_t nodeId[16], LiberaBinding* outBinding);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bind_parameter(
    LiberaInstance instance, const uint8_t nodeId[16], uint32_t inputSlot,
    uint32_t component, LiberaBinding* outBinding);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_value_type(
    LiberaInstance instance, LiberaBinding binding, LiberaValueType* outType);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_type(
    LiberaInstance instance, LiberaBinding binding, LiberaValueType* outType);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_value_read_int32(
    LiberaInstance instance, LiberaBinding binding, int32_t* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_get_int32(
    LiberaInstance instance, LiberaBinding binding, int32_t* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_set_int32(
    LiberaInstance instance, LiberaBinding binding, int32_t value);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_get(
    LiberaInstance instance, LiberaBinding binding, double* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_set(
    LiberaInstance instance, LiberaBinding binding, double value);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_values_read(
    LiberaInstance instance, const LiberaBinding* bindings, uint32_t count, LiberaValue* outValues);
/* Validates all tokens before updating. On failure output is unspecified; do not
   render stale/partial data. Zero count permits update without reading outputs. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_evaluate(
    LiberaInstance instance, double time, const LiberaBinding* bindings,
    uint32_t count, LiberaValue* outValues);
/* Opt-in root lifetime. infinite must be 0 or 1; duration is ignored if 1.
   elapsed is scaled seconds since start. OnStart is optional. Output is valid
   only on success; the deadline is reported once after the clamped evaluation.
   Stop never reports expiry. Restart requires a new instance.
   A host must keep the parent alive until children and queued continuations
   complete; use drain for subsequent updates and finish only when quiescent.
   These primitives do not manage child pools or dispatch Destroy automatically.
   Configure game IO before this call, if needed. A previous raw evaluation or
   game_io_start prevents managed playback. Once start is attempted, use these
   lifetime calls instead of raw evaluate, game_io_start/update, or raw signal
   dispatch. Managed game input signals use the last successfully evaluated age.
   values_read and game IO event draining remain available. A failed evaluation,
   property publication or OnStart is terminal; create a fresh instance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_start(
    LiberaInstance instance, double duration, uint32_t infinite,
    const uint8_t onStartNodeId[16], uint32_t instructionBudget, LiberaLifetimeSample* outSample);
/* Capture a finite scalar duration from the initial evaluation, before OnStart.
   The captured value is not affected by subsequent property changes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_start_captured(
    LiberaInstance instance, const uint8_t lifeNodeId[16],
    const uint8_t onStartNodeId[16], uint32_t instructionBudget, LiberaLifetimeSample* outSample);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_advance(
    LiberaInstance instance, double elapsed, LiberaLifetimeSample* outSample);
/* After deadline, keep the parent active while owned work completes. Do not
   report final destruction until all children and continuations have finished. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_drain(LiberaInstance instance, double elapsed);
/* Bounded owner-thread continuation queue. Advance/drain must not skip the
   next scheduled time; take consumes a due event before the host delivers it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_schedule(
    LiberaInstance instance, double time, uint64_t token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_next_scheduled(
    LiberaInstance instance, LiberaScheduledEvent* outEvent, uint32_t* hasEvent);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_take_scheduled(
    LiberaInstance instance, LiberaScheduledEvent* outEvent, uint32_t* hasEvent);
/* Deferred signal continuations use the instance's local effect time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_next_deferred_signal(
    LiberaInstance instance, double* outTime, uint32_t* hasSignal);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_dispatch_deferred_signal(
    LiberaInstance instance, double time, uint32_t instructionBudget);
/* Mark the owner for natural termination; scheduled work still drains before Destroy. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_request_natural_end(LiberaInstance instance);
/* Dispatch natural root Destroy at most once after owned work is quiescent. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_destroy(
    LiberaInstance instance, const uint8_t nodeId[16], uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_finish(LiberaInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_stop(LiberaInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_atlas(
    double frame, uint32_t columns, uint32_t rows, LiberaAtlasFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_rect(
    uint32_t frameIndex, float u, float v, float width, float height, LiberaAtlasFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_sequence(
    double frameInput, double elapsedSeconds, double fps, const double* durationFrames,
    uint32_t frameCount, uint32_t startFrame, uint32_t endFrame, uint32_t loop,
    uint32_t playing, uint32_t* outFrameIndex);
/* Each key has six doubles: frame, x, y, Z rotation (degrees), sx, sy.
   The caller owns all buffers. outPose has five doubles in the same order as
   the key after frame. Clip duration is shared across visible draws. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_composition(
    double elapsedSeconds, double fps, double durationFrames, uint32_t loop,
    const double* cellDurations, uint32_t frameCount, const double* keys, uint32_t keyCount,
    uint32_t* outFrameIndex, double outPose[5]);
/* Top-left-origin UVs; four vertices in TL, TR, BR, BL order. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_make_sprite_quad(
    const LiberaAtlasFrame* frame, float width, float height, LiberaSpriteVertex outVertices[4]);

/* Manual, synchronous runtime-only instance pool. The program is retained until
   pool release. Captures override template defaults at spawn, not live bindings.
   The event queue must be drained; full queues reject spawn/stop/reset. Event kind
   1 is spawn and 2 is stop. Configured lifecycle pools additionally emit 3
   (local Destroy) only on natural lifetime expiry. Drain and route Destroy
   before finalize; the frozen instance remains readable until then.
   All IDs are scoped to this pool and never reused.
   Evaluations use time minus spawn time, independent for each instance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_create(
    LiberaProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity, LiberaGeneratorPool* outPool);
/* Extended queue capture limit is 1..256 scalar lanes; legacy create uses 16. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_create_ex(
    LiberaProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity, uint32_t maxCaptureLanes,
    LiberaGeneratorPool* outPool);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_release(LiberaGeneratorPool pool);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_spawn(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture* captures,
    uint32_t count, LiberaGeneratorInstance* outInstance);
/* enqueue is allocation-free and snapshots at most 16 scalar components.
   process runs on the owner thread; failed commands remain queued for retry. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_enqueue_spawn(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture* captures, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_enqueue_spawn_ex(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture* captures, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_process_spawns(
    LiberaGeneratorPool pool, uint32_t maxCommands, uint32_t* processed);
enum { LIBERA_LIFECYCLE_ON_START = 1, LIBERA_LIFECYCLE_LIFE = 2, LIBERA_LIFECYCLE_DEFERRED_SIGNALS = 4 };
/* Configure an empty pool. After spawn, apply Live inputs, then start exactly
   once. Life is a scalar duration in seconds; zero expires after OnStart. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_configure_lifecycle(
    LiberaGeneratorPool pool, const LiberaGeneratorLifecycle* lifecycle);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_start(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_finalize(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_stop(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_reset(LiberaGeneratorPool pool);
/* Host supplies only lanes configured Live; captured lanes are not changed. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_live(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const LiberaGeneratorCapture* values, uint32_t count);
/* Apply CaptureAtSpawn lanes to a materialized instance before start. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_captured(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const LiberaGeneratorCapture* values, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_signal_outputs(
    LiberaGeneratorPool pool, const uint8_t* nodeIds, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_dispatch_signal(
    LiberaGeneratorPool pool, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_next_signal_event(
    LiberaGeneratorPool pool, LiberaGeneratorSignalEvent* outEvent, uint32_t* hasEvent);
/* Supply effect elapsed time and the game frame's delta before each evaluation. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_time_context(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double effectTime, double frameDelta);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_evaluate(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double time);
/* Due times use the containing effect clock; elapsed returns the actual local
   evaluation age, including draining past the lifetime deadline. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_next_deferred_signal(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double* outTime, uint32_t* hasSignal);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_dispatch_deferred_signal(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double time, uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_elapsed(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double* outElapsed);
/* At-most-once natural owner end request at the instance's last evaluated global time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_owner_destroy(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, const uint8_t nodeId[16],
    double time, uint32_t instructionBudget);
/* Last successful sample; infinite lifetimes report infinite remaining and normalizedAge 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_lifetime(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, LiberaLifetimeSample* outSample);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_value(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, const uint8_t nodeId[16],
    LiberaValue* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_next_event(
    LiberaGeneratorPool pool, LiberaGeneratorEvent* outEvent, uint32_t* hasEvent);
/* Load a v3 parent using package-provided per-container descriptors. The pools
   are retained by the program; release handles independently. Dispatch only
   enqueues captures; call generator_process_spawns outside the callback. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_dispatch_signal(
    LiberaInstance instance, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_dispatch_signal(
    LiberaInstance instance, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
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
    LiberaInstance instance, LiberaGameIoEvent* outEvent, uint32_t* hasEvent);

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
   QueueRejected is recoverable: drain events and retry advance at the same time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create(
    const uint8_t* bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, LiberaSpawnableHostHandle* outHost);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_release(
    LiberaSpawnableHostHandle host);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_advance(
    LiberaSpawnableHostHandle host, double time, double frameDelta);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_dispatch_signal(
    LiberaSpawnableHostHandle host, const uint8_t nodeId[16]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal(
    LiberaSpawnableHostHandle host, const char* name);
/* #196: fires a valued Input Signal. kind is a spatial kind (0 position .. 5 transform, as
   set_game_spatial_property: host coordinates, converted once by the coordinate basis) or
   LIBERA_SIGNAL_VALUE_NUMERIC (the values as they are: effect coordinates, colours, scalars).
   Two firings in one frame each keep their own value, in call order. */
#define LIBERA_SIGNAL_VALUE_NUMERIC 0xFFFFFFFFu
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fire_game_signal_value(
    LiberaSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_property(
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
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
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
// World Field (#92): GPU source `source`'s Draw Matrix (simulation space -> effect world, row-major,
// translation at 3, 7, 11, effect space; null = identity). Its points are captured through it.
// Call every frame the matrix may change; it is kept until the source is removed.
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source_draw_matrix(
    LiberaSpawnableHostHandle host, uint32_t source, const double values[16]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_coordinate_basis(
    LiberaSpawnableHostHandle host, const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_spatial_property(
    LiberaSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_quality(
    LiberaSpawnableHostHandle host, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
/* #146: the tier the host's quality nodes read (0..4): the game's Known tier, else the project's default tier baked
   into the package; -1 when neither (the nodes read High). Engines pass it to GPU Scalability. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_quality_tier(
    LiberaSpawnableHostHandle host, int32_t* outTier);
/* #231 (docs/design/quality-lod.md §8.1): *outStopped = 1 while the GPU Particle system systemId (its node id) of the
   scope containerId (null: the root) is set to Stop and its row is off at the host's quality tier. The engine then
   skips its simulation and clears its particles; when it turns back on the system starts empty. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_system_stopped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], const uint8_t systemId[16], uint8_t* outStopped);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_node_parameter(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], const uint8_t nodeId[16],
    uint32_t inputSlot, uint32_t component, uint8_t isInt32, int32_t intValue, double floatValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_apply_parameter_delta(
    LiberaSpawnableHostHandle host, const char* jsonUtf8, uint64_t length);
/* #290 Finish, the soft end (docs/design/game-api.md §6): the root stops emitting, Owner Destroy reaches the live
   instances, and once everything has ended On Destroy fires and the root is finished; GPU particles at the root are
   waited for as long as they can live. seconds >= 0: the effect ends that much effect time from now at the latest,
   dropping what is left before On Destroy (0: inside this call). Negative or infinite: no limit. A later call can only
   bring the end nearer. QUEUE_REJECTED: drain the events, the next advance continues. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_finish(
    LiberaSpawnableHostHandle host, double seconds);
/* The values Finish State nodes read now, for engine GPU work: outValues = is finishing (0 no, 1 the effect
   ends by itself, 2 the game called Finish), effect seconds since that began, progress 0..1. All 0 before. At 2 nothing new
   is born at the root: an engine stops taking GPU events for its event spawns there (docs/design/gpu-event-spawn.md). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_finish_state(
    LiberaSpawnableHostHandle host, double outValues[3]);
/* At once: no Owner Destroy, no On Destroy, waiting work dropped. Not a Finish of 0 seconds. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_stop(
    LiberaSpawnableHostHandle host);
/* Additive ABI-1 APIs. Call on the thread that created this host; other threads
   return Busy. Not an asynchronous request mailbox. EFFECT requires instance=0
   and null/zero containerId; INSTANCE requires a nonzero 16-byte big-endian
   container UUID and issued instance ID. Invalid scope arguments are rejected.
   Force runs at the completed job boundary, purges pending target work and
   publishes kind 5. Zero container/instance on that event means release ALL
   root/child render/GPU scopes. Otherwise release only the exact identity.
   Duplicate force succeeds without a second event. QueueRejected is atomic:
   drain unrelated notices, retry force BEFORE another advance. Already delivered
   side effects are not undone; order force before EndRequest/advance per tick. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_force_terminate(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance);
/* Notification only: each call dispatches one arrival to userSignalNodeId.
   No Finish, fixed phase mode, Lifetime change, or implicit Destroy. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_notify_end_request(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LiberaGeneratorInstance instance, const uint8_t userSignalNodeId[16]);
/* #112 Post Process (docs/design/post-process.md): one Post Process Screen as seen by one camera. values = the 16
   parameters (deltas; 12-13 the blur centre in screen UV), weight already includes the distance and screen
   falloffs, mode 0 Blend / 1 Override. */
typedef struct LiberaPostProcessEntry {
    float values[16];
    float weight;
    int32_t priority;
    uint32_t mode;
    uint32_t reserved;
} LiberaPostProcessEntry;
/* The root Post Process Screens for one drawing camera, in host convention: cameraToWorld row-major with columns
   Right, Up, Forward and Position in host world and units; projection as for libera_render_graph_set_view but with
   the orthographic height and near in host units (the host's coordinate basis converts them). *count is always set;
   LIBERA_INSUFFICIENT_WORK when capacity is smaller (nothing written). At most 16 Screens. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_post_process_entries(
    LiberaSpawnableHostHandle host, const double cameraToWorld[16], const double projection[4],
    LiberaPostProcessEntry* entries, uint32_t capacity, uint32_t* count);
/* Merges every effect's entries for one view into the 16-float block (priority, Override / Blend, sum or max,
   clamped). out is neutral and *active 0 when nothing takes part, so the engine can skip the pass. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_post_process_merge(
    const LiberaPostProcessEntry* entries, uint32_t count, float out[16], uint32_t* active);
/* #147: the fixed-step clock (all zero when the effect steps once per advance). An engine dispatches the GPU programs
   of a fixed-step effect once per step of the last advance, each with stepSeconds, and reads that step's inputs with
   fixed_step_value (fixed_step_time: the effect time at the end of that step): watch the nodes once (burst count and value, spawn rate, Emitter Matrix rows), then read step 0 ..
   stepsLastAdvance - 1. containerId NULL = the root. An unrecorded value (not watched, child not alive yet) reads
   the current value. 40 bytes. */
typedef struct LiberaFixedStepInfo {
    double stepSeconds, alpha, droppedSeconds;
    uint32_t stepsLastAdvance, maxSteps;
} LiberaFixedStepInfo;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_info(
    LiberaSpawnableHostHandle host, LiberaFixedStepInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_time(
    LiberaSpawnableHostHandle host, uint32_t step, double* time);
/* #250: render interpolation of a fixed-step effect (on = nonzero; a new host starts on). On, the CPU particle
   readers (cpu_particle_at, _timing, _read, _read_render, _read_material) return each particle mixed between the
   step before the last and the last step by LiberaFixedStepInfo.alpha (one step behind the engine's time, smooth
   at any frame rate); a GPU renderer mixes its own copy the same way. Off, they return the last step. The
   simulation is the same either way. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_render_interpolation(
    LiberaSpawnableHostHandle host, int32_t on);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_render_interpolation(
    LiberaSpawnableHostHandle host, int32_t* on);
/* #250: the alpha the CPU readers mix by now (0 to < 1 while a fixed-step effect interpolates, else exactly 1). A GPU
   renderer copies its particles just before the last step of an advance and draws them mixed by it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_render_blend(
    LiberaSpawnableHostHandle host, double* blend);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_watch_fixed_step_value(
    LiberaSpawnableHostHandle host, const uint8_t nodeId[16]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_value(
    LiberaSpawnableHostHandle host, const uint8_t* containerId, uint64_t instance, const uint8_t nodeId[16],
    uint32_t step, LiberaValue* outValue);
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
    LiberaSpawnableHostHandle host, LiberaSpawnableHostEvent* outEvent, uint32_t* hasEvent);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_next_game_io_event(
    LiberaSpawnableHostHandle host, LiberaGameIoEvent* outEvent, uint32_t* hasEvent);
/* Copies a root Game I/O port name as strict UTF-8 without a trailing NUL.
   Query with destination=NULL/capacity=0; short buffers are left unchanged and
   return INSUFFICIENT_WORK with the required byte count. Invalid indices return
   INVALID_ARGUMENT. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_game_io_port_name(
    LiberaSpawnableHostHandle host, uint32_t index, uint8_t* destination,
    uint64_t capacity, uint64_t* outByteCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_active_count(
    LiberaSpawnableHostHandle host, uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_root_finished(
    LiberaSpawnableHostHandle host, uint32_t* outFinished);
enum {
    LIBERA_SPAWNABLE_RENDER_CONFIGURATION = 0,
    LIBERA_SPAWNABLE_GPU_CONTAINERS = 1,
    LIBERA_SPAWNABLE_GPU_PROGRAMS = 2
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
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* Same copy/query rules for effect-root metadata. Legacy LFXP v1 has no root
   payloads and returns zero bytes; re-export to recover authored root data. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_root_payload(
    LiberaSpawnableHostHandle host, uint32_t kind, uint8_t* destination,
    uint64_t capacity, uint64_t* outByteCount);

#ifdef __cplusplus
}
#endif
#endif
