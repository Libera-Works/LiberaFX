#ifndef LIBERAFX_INTEROP_H
#define LIBERAFX_INTEROP_H

#include <stdint.h>
#include <stddef.h>

#if defined(_MSC_VER)
#define LIBRA_INTEROP_ALIGN(bytes) __declspec(align(bytes))
#else
#define LIBRA_INTEROP_ALIGN(bytes) __attribute__((aligned(bytes)))
#endif

#if defined(_WIN32)
#define LIBRA_INTEROP_CALL __cdecl
#if defined(LIBRA_INTEROP_BUILD)
#define LIBRA_INTEROP_API __declspec(dllexport)
#else
#define LIBRA_INTEROP_API __declspec(dllimport)
#endif
#else
#define LIBRA_INTEROP_CALL
#define LIBRA_INTEROP_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t LibraProgram;
typedef uint64_t LibraInstance;
typedef uint64_t LibraGeneratorPool;
typedef uint64_t LibraGeneratorInstance;
typedef uint64_t LibraSpawnableHostHandle;
typedef uint64_t LibraSpawnableHostPoolHandle;
typedef struct LIBRA_INTEROP_ALIGN(4) LibraSpawnableHostPoolOptions {
    uint32_t capacity, preparationWorkers, eventCapacity, instructionBudget;
} LibraSpawnableHostPoolOptions;
typedef struct LIBRA_INTEROP_ALIGN(4) LibraSpawnableHostPoolStats {
    uint32_t capacity, active, available, preparationWorkers;
} LibraSpawnableHostPoolStats;
/* Explicit journal opt-in. Version must be 1, reserved must be zero.
   Capacities are per CPU system and per host respectively; zero is allowed
   and fails closed on the first event/stream. See the C++ host options for
   memory budgeting across all systems, worlds and prepared pool slots. */
typedef struct LIBRA_INTEROP_ALIGN(4) LibraCpuTopologyJournalOptions {
    uint32_t version, eventCapacityPerSystem, maxStreamsPerEpoch, reserved;
} LibraCpuTopologyJournalOptions;
/* Preparation only: bounded workers initialize independent Core instances.
   Hierarchies and Core procedural mesh emitters are supported; project callbacks
   require explicit reuse policies. Worker/preparation permissions are separate.
   NULL options use 256 instances, 4 preparation workers, 128 events, budget 10000.
   Acquire never grows the pool. Return hosts with libra_spawnable_host_release.
   All pool/host calls after preparation belong to the creating owner thread. */
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_pool_create(
    const uint8_t* bytes, uint64_t byteCount, const LibraSpawnableHostPoolOptions* options,
    LibraSpawnableHostPoolHandle* outPool);
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_pool_create_with_cpu_topology(
    const uint8_t* bytes, uint64_t byteCount, const LibraSpawnableHostPoolOptions* options,
    const LibraCpuTopologyJournalOptions* journal, LibraSpawnableHostPoolHandle* outPool);
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_pool_acquire(
    LibraSpawnableHostPoolHandle pool, LibraSpawnableHostHandle* outHost);
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_pool_stats(
    LibraSpawnableHostPoolHandle pool, LibraSpawnableHostPoolStats* outStats);
/* Busy while any host is checked out. */
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_pool_release(LibraSpawnableHostPoolHandle pool);

typedef uint64_t LibraEffectWorldHandle;
typedef struct LIBRA_INTEROP_ALIGN(8) LibraEffectFrame {
    uint64_t host;
    double time, delta;
    int32_t result;
    uint32_t reserved;
} LibraEffectFrame;
/* Owner thread, bounded shared workers, joined before returning. Results are
   per frame; preflight errors execute nothing. Host handles may occur once. */
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_effect_world_create(
    uint32_t maximumEffects, uint32_t workers, LibraEffectWorldHandle* outWorld);
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_effect_world_advance(
    LibraEffectWorldHandle world, LibraEffectFrame* frames, uint32_t count);
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_effect_world_release(LibraEffectWorldHandle world);
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_worker_safe(uint64_t host, uint32_t* outSafe);
/* Flags: shared batch=1, worker execution=2, pool reuse=4, parallel preparation=8. */
LIBRA_INTEROP_API int32_t LIBRA_INTEROP_CALL libra_spawnable_host_execution_capabilities(uint64_t host,
                                                                                         uint32_t *flags);

typedef uint32_t LibraBinding;
typedef int32_t LibraResult;
typedef struct LibraCoordinateBasis {
    int32_t axisX, axisY, axisZ;
    double unitsPerMetre;
} LibraCoordinateBasis;
/* Signed host axes for effect X/right,Y/up,Z/forward. Unity={1,2,3,1},
   Unreal/BS2={2,3,1,100}, Godot={1,2,-3,1}. Spatial kinds: position=0,
   physical vector=1, direction=2, normal=3, angular vector=4, transform=5,
   canonical-vertex draw transform=6. Numeric colours are not spatial values. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_coordinate_convert(
    const LibraCoordinateBasis* basis, uint32_t kind, uint32_t toHost,
    const double* source, uint32_t width, double* destination);
typedef struct LibraEffectTimeSnapshot {
    double realTime, effectTime, realDelta, effectDelta, timeScale;
} LibraEffectTimeSnapshot;
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_time_scale(
    LibraSpawnableHostHandle host, double ratio);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_time_snapshot(
    LibraSpawnableHostHandle host, LibraEffectTimeSnapshot* snapshot);
typedef struct LIBRA_INTEROP_ALIGN(8) LibraCpuParticleSnapshot {
    uint64_t id;
    double position[3];
    double color[4];
    double size[2];
} LibraCpuParticleSnapshot;
typedef struct LIBRA_INTEROP_ALIGN(8) LibraCpuParticleTiming { double age, life; } LibraCpuParticleTiming;
typedef struct LibraCpuParticleMaterialValues { float standard[4], color[4], custom[16]; } LibraCpuParticleMaterialValues;

/* Snapshot record, independent of the C++ topology ABI. UUID byte order is
   the same 16-byte order accepted by the other scoped particle calls. */
#pragma pack(push, 8)
typedef struct LIBRA_INTEROP_ALIGN(8) LibraCpuTopologyNode {
    uint64_t scope;
    uint8_t owner[16];
    uint64_t instance;
    uint64_t generation;
    uint8_t system[16];
    uint64_t particle;
    double position[3];
    uint64_t group;
    int64_t order;
} LibraCpuTopologyNode;
#pragma pack(pop)

/* Complete per-system lifecycle records; Birth=0, Death=1. Death position is
   zero and unused. UUIDs are supplied separately, in canonical network byte
   order as for LibraCpuTopologyNode and other scoped calls. */
typedef struct LIBRA_INTEROP_ALIGN(8) LibraCpuTopologyLifecycleEvent {
    uint32_t kind, reserved;
    uint64_t particle;
    double position[3];
} LibraCpuTopologyLifecycleEvent;

/* Explicitly opt in at construction; the legacy constructor is unchanged. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_create_with_cpu_topology(
    const uint8_t* bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, const LibraCpuTopologyJournalOptions* journal,
    LibraSpawnableHostHandle* outHost);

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
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_capture(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16],
    LibraCpuTopologyLifecycleEvent* events, uint32_t eventCapacity,
    void* eventScratch, uint64_t eventScratchBytes, uint32_t* eventCount,
    LibraCpuTopologyNode* nodes, uint32_t nodeCapacity,
    void* nodeScratch, uint64_t nodeScratchBytes, uint32_t* nodeCount,
    uint64_t* epoch, uint64_t* token);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_commit(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t token);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_abort(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t token);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_validate(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], uint64_t epoch);

/* Opt-in complete topology snapshot, sorted by identity. Call only at an
   owner/job boundary, with no concurrent direct native host access.
   The ABI owner/registry guard covers generation validation, live-count
   lookup and snapshot copy as one operation; pending debug jobs are rejected.
   hostGeneration must be the value obtained from
   libra_spawnable_debug_generation for this host lifetime. Zero container and
   instance select root; a child requires both nonzero. No fallback is made
   for stale generations or missing scopes/systems.

   Caller owns distinct, non-overlapping nodes, scratch, input UUIDs and
   written storage throughout the call, except systemId may overlap scratch.
   For capacity > 0, scratch must be
   writable raw storage suitable for C++17 placement objects, aligned to 8
   bytes, and contain
   at least capacity * sizeof(LibraCpuTopologyNode) bytes. NULL nodes/scratch
   are allowed only at capacity=0. Capacity must cover the entire live system;
   this is not a paginated read. On any failure *written=0 and nodes is
   unchanged. Scratch is always unspecified after the call; temporary C++
   objects are constructed only for the live count after host validation and
   are destroyed before return. The snapshot is
   historical after a simulation step; rebind/rebuild before consuming it and
   discard it on reset/release or scope retirement. Position is simulation
   space, group=0, order=particle spawn ID. No memory is retained by the host. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_topology_snapshot(
    LibraSpawnableHostHandle host, uint64_t hostGeneration, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t systemId[16], LibraCpuTopologyNode* nodes,
    uint32_t capacity, void* scratch, uint64_t scratchBytes, uint32_t* written);

LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_material(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LibraCpuParticleMaterialValues* values,
    uint32_t capacity, uint32_t* written);
/* customSlots is NULL (identity) or 16 source slot indices for renderer-local packing. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LibraCpuParticleMaterialValues* values, uint32_t capacity, uint32_t* written);
/* Caller owns capacity * slotCount floats. Both count and capacity are explicit. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension,
    uint32_t* width, uint32_t* height, uint64_t* floats);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_material_custom(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float* values, uint32_t capacity, uint32_t* written);
/* Render Graph (#94) for engines bound through the C ABI. A program is a validated
   LFRG binary; one handle owns one single-thread evaluator. The view is the camera
   in effect world space (row-major, column-vector; columns Right, Up, Forward,
   Position); the context is the simulation-to-effect-world draw matrix and draw
   scale. Outputs are count * stride doubles in effect world space. */
typedef struct LibraRenderGraphObject* LibraRenderGraphHandle;
typedef struct LIBRA_INTEROP_ALIGN(8) LibraRenderParticle {
    double position[3];
    double velocity[3];
    double color[4];
    double size[2];
    double age;
    double life;
    uint64_t id;
} LibraRenderParticle;
typedef struct LIBRA_INTEROP_ALIGN(4) LibraRenderGraphOutput {
    char id[64];
    uint32_t offset;
    uint32_t width;
    uint32_t space; /* None=0, Position=1, Direction=2, Vector=3, Length=4 */
} LibraRenderGraphOutput;
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_create(
    const uint8_t* bytes, uint64_t size, LibraRenderGraphHandle* out);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_destroy(LibraRenderGraphHandle graph);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_info(
    LibraRenderGraphHandle graph, uint32_t* stride, uint32_t* outputCount, uint32_t* customSlotCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_output(
    LibraRenderGraphHandle graph, uint32_t index, LibraRenderGraphOutput* out);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_set_view(
    LibraRenderGraphHandle graph, const double cameraToWorld[16]);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_set_context(
    LibraRenderGraphHandle graph, const double drawMatrix[16], double drawScale);
/* custom holds customStride doubles per particle (customStride >= customSlotCount;
   NULL when 0); out holds count * stride doubles. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_render_graph_evaluate(
    LibraRenderGraphHandle graph, const LibraRenderParticle* particles, uint64_t count,
    const double* custom, uint64_t customStride, double* out);
/* Render Graph inputs of live CPU particles, capacity 1..256: simulation-space
   particles and customStride doubles of custom attribute slots each (custom may
   be NULL when customStride is 0). Root scope uses a zero container and instanceId=0. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read_render(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LibraRenderParticle* particles,
    uint32_t capacity, uint32_t* written, double* custom, uint32_t customStride);
/* Caller-owned arrays, capacity 1..256. timings may be NULL. Root scope uses a
   zero container and instanceId=0. written may be shorter at the live range end. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_read(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LibraCpuParticleSnapshot* snapshots,
    LibraCpuParticleTiming* timings, uint32_t capacity, uint32_t* written);
typedef struct LIBRA_INTEROP_ALIGN(8) LibraCpuParticleEvent {
    uint8_t systemId[16];
    uint8_t nodeId[16];
    uint64_t particleId;
    double time;
    double values[4];
    uint32_t kind;
    uint32_t width;
} LibraCpuParticleEvent;
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_particle_count(
    LibraSpawnableHostHandle host, const uint8_t systemId[16], uint32_t* outCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_particle_at(
    LibraSpawnableHostHandle host, const uint8_t systemId[16], uint32_t index, LibraCpuParticleSnapshot* out);
/* Field topology (W4): what Field `field` (index in the scope's Field table;
   it must remember) holds now, in capture order: id = capture order,
   effect-space position, white, size 1. written < capacity ends the read.
   A zero container UUID and instanceId=0 select the root effect. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_field_read(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LibraCpuParticleSnapshot* out, uint32_t capacity, uint32_t* written);
/* W6-1: the scope's World Field bindings packed for GPU particles
   (world_field::pack layout) as of the last advance. Copies min(capacity, words)
   words to out (out may be null when capacity is 0); *words is the full size,
   0 when no Field is read by GPU particles or the scope has no CPU world.
   A zero container UUID and instanceId=0 select the root effect. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_world_field_gpu_data(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t* out, uint32_t capacity, uint32_t* words);
/* W6-3 / W8-5: GPU particle system `source` (engine-chosen id) as a World Field source with
   tagCount UTF-8 tags; points are count xyz triples in effect space (one per occupied cell of the
   engine's GPU reduction) and ids one stable cell key per point. tagCount 0 removes the source.
   Owner thread, between advances. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_gpu_field_source(
    LibraSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count);
/* *collected = 1 when a Collect Libra Particles Field took GPU source `source` in the last
   advance (engines reduce and read back only then). */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_gpu_field_source_collected(
    LibraSpawnableHostHandle host, uint32_t source, uint32_t* collected);
/* Optional animation timing. The existing 80-byte particle snapshot is unchanged.
   A zero container UUID and instanceId=0 select the root effect. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_timing(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t index, double* outAge, double* outLife);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_cpu_particle_pop_event(
    LibraSpawnableHostHandle host, LibraCpuParticleEvent* out, uint32_t* hasEvent);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_count(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t* outCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_at(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t index, LibraCpuParticleSnapshot* out);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scoped_cpu_particle_pop_event(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    LibraCpuParticleEvent* out, uint32_t* hasEvent);
enum {
    LIBRA_OK = 0, LIBRA_INVALID_ARGUMENT = 1, LIBRA_INVALID_BINARY = 2,
    LIBRA_UNSUPPORTED_BINARY = 3, LIBRA_INSUFFICIENT_WORK = 4,
    LIBRA_BUSY = 5, LIBRA_QUEUE_REJECTED = 6, LIBRA_NOT_READY = 7,
    LIBRA_NODE_NOT_FOUND = 8, LIBRA_DIVIDE_BY_ZERO = 9, LIBRA_NON_FINITE = 10,
    LIBRA_INVALID_VALUE_TYPE = 11, LIBRA_UNKNOWN_CUSTOM_NODE = 12,
    LIBRA_INVALID_HANDLE = 13, LIBRA_INSTRUCTION_BUDGET_EXCEEDED = 14,
    LIBRA_OUT_OF_MEMORY = 15, LIBRA_INTERNAL_ERROR = 16,
    LIBRA_COUNTER_OVERFLOW = 17, LIBRA_ARITHMETIC_OVERFLOW = 18
};
typedef enum LibraValueType {
    LIBRA_VALUE_TYPE_NONE = 0, LIBRA_VALUE_TYPE_FLOAT = 1, LIBRA_VALUE_TYPE_INT32 = 2,
    LIBRA_VALUE_TYPE_VECTOR2 = 3, LIBRA_VALUE_TYPE_VECTOR3 = 4,
    LIBRA_VALUE_TYPE_VECTOR4 = 5, LIBRA_VALUE_TYPE_COLOR = 6,
    LIBRA_VALUE_TYPE_ENUM = 7, LIBRA_VALUE_TYPE_UNKNOWN = 255
} LibraValueType;
enum { LIBRA_GENERATOR_SPAWN = 1, LIBRA_GENERATOR_STOP = 2, LIBRA_GENERATOR_DESTROY = 3 };

/* These are host ABI records, not packed bytecode/wire overlays. Preserve the
   layout even when an includer's current packing differs. They are not SIMD
   vectors: values require 8-byte alignment, atlas/vertices require 4, not 16. */
#pragma pack(push, 8)
typedef struct LIBRA_INTEROP_ALIGN(8) LibraValue {
    double x, y, z, w;
    uint32_t componentCount;
    uint32_t reserved;
} LibraValue;

typedef struct LIBRA_INTEROP_ALIGN(4) LibraAtlasFrame {
    uint32_t frameIndex;
    float u, v, width, height;
} LibraAtlasFrame;

typedef struct LIBRA_INTEROP_ALIGN(4) LibraSpriteVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
} LibraSpriteVertex;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraGeneratorCapture {
    uint8_t nodeId[16];
    uint32_t inputSlot, component;
    double value;
} LibraGeneratorCapture;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraGeneratorEvent {
    uint32_t kind, reserved;
    uint8_t containerId[16];
    LibraGeneratorInstance instanceId;
    double startTime;
    uint64_t seed;
} LibraGeneratorEvent;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraGeneratorSignalEvent {
    uint8_t containerId[16];
    LibraGeneratorInstance instanceId;
    uint8_t nodeId[16];
    double time;
    uint64_t seed;
} LibraGeneratorSignalEvent;

typedef struct LIBRA_INTEROP_ALIGN(4) LibraGeneratorLifecycle {
    uint8_t onStartNodeId[16], lifeNodeId[16];
    uint32_t flags, instructionBudget;
} LibraGeneratorLifecycle;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraLifetimeSample {
    double age, remaining, normalizedAge;
    uint32_t expired, infinite;
} LibraLifetimeSample;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraScheduledEvent {
    double time;
    uint64_t token;
} LibraScheduledEvent;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraSpawnableBinding {
    uint8_t containerId[16];
    uint8_t signalTypeId[16];
    LibraGeneratorPool pool;
    uint32_t inputCount, reserved;
    uint8_t widths[4], colors[4];
    uint8_t templateNodeIds[4][16];
} LibraSpawnableBinding;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraSpawnableSignalInputBinding {
    uint8_t containerId[16];
    uint8_t signalTypeId[16];
    LibraGeneratorPool pool;
    uint8_t proxyNodeId[16];
    uint8_t signalNodeId[16];
} LibraSpawnableSignalInputBinding;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraGameIoEvent {
    uint8_t containerId[16];
    uint64_t instanceId;
    uint32_t portIndex;
    uint8_t kind, width, isColor, reserved;
    double values[16];
} LibraGameIoEvent;

typedef struct LIBRA_INTEROP_ALIGN(8) LibraSpawnableHostEvent {
    uint32_t kind, reserved;
    uint8_t containerId[16];
    LibraGeneratorInstance instanceId;
    double time;
    uint64_t seed;
    uint8_t signalNodeId[16];
} LibraSpawnableHostEvent;
#pragma pack(pop)

#if defined(__cplusplus)
#define LIBRA_INTEROP_ASSERT(expression) static_assert(expression, "LiberaFx ABI layout")
#define LIBRA_INTEROP_ALIGNOF(type) alignof(type)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define LIBRA_INTEROP_ASSERT(expression) _Static_assert(expression, "LiberaFx ABI layout")
#define LIBRA_INTEROP_ALIGNOF(type) _Alignof(type)
#endif
#ifdef LIBRA_INTEROP_ASSERT
LIBRA_INTEROP_ASSERT(sizeof(LibraValue) == 40 && LIBRA_INTEROP_ALIGNOF(LibraValue) == 8);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuParticleSnapshot) == 80 && offsetof(LibraCpuParticleSnapshot, color) == 32);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuTopologyJournalOptions) == 16 &&
    LIBRA_INTEROP_ALIGNOF(LibraCpuTopologyJournalOptions) == 4 &&
    offsetof(LibraCpuTopologyJournalOptions, version) == 0 &&
    offsetof(LibraCpuTopologyJournalOptions, eventCapacityPerSystem) == 4 &&
    offsetof(LibraCpuTopologyJournalOptions, maxStreamsPerEpoch) == 8 &&
    offsetof(LibraCpuTopologyJournalOptions, reserved) == 12);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuTopologyLifecycleEvent) == 40 &&
    LIBRA_INTEROP_ALIGNOF(LibraCpuTopologyLifecycleEvent) == 8 &&
    offsetof(LibraCpuTopologyLifecycleEvent, kind) == 0 &&
    offsetof(LibraCpuTopologyLifecycleEvent, reserved) == 4 &&
    offsetof(LibraCpuTopologyLifecycleEvent, particle) == 8 &&
    offsetof(LibraCpuTopologyLifecycleEvent, position) == 16);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuTopologyNode) == 104 && LIBRA_INTEROP_ALIGNOF(LibraCpuTopologyNode) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraCpuTopologyNode, scope) == 0 &&
    offsetof(LibraCpuTopologyNode, owner) == 8 && offsetof(LibraCpuTopologyNode, instance) == 24 &&
    offsetof(LibraCpuTopologyNode, generation) == 32 && offsetof(LibraCpuTopologyNode, system) == 40 &&
    offsetof(LibraCpuTopologyNode, particle) == 56 && offsetof(LibraCpuTopologyNode, position) == 64 &&
    offsetof(LibraCpuTopologyNode, group) == 88 && offsetof(LibraCpuTopologyNode, order) == 96);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuParticleTiming) == 16 && LIBRA_INTEROP_ALIGNOF(LibraCpuParticleTiming) == 8);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuParticleMaterialValues) == 96 && offsetof(LibraCpuParticleMaterialValues, custom) == 32);
LIBRA_INTEROP_ASSERT(sizeof(LibraCpuParticleEvent) == 88 && offsetof(LibraCpuParticleEvent, values) == 48);
LIBRA_INTEROP_ASSERT(offsetof(LibraValue, x) == 0 && offsetof(LibraValue, y) == 8 &&
    offsetof(LibraValue, z) == 16 && offsetof(LibraValue, w) == 24 &&
    offsetof(LibraValue, componentCount) == 32 && offsetof(LibraValue, reserved) == 36);
LIBRA_INTEROP_ASSERT(sizeof(LibraAtlasFrame) == 20 && LIBRA_INTEROP_ALIGNOF(LibraAtlasFrame) == 4);
LIBRA_INTEROP_ASSERT(offsetof(LibraAtlasFrame, frameIndex) == 0 && offsetof(LibraAtlasFrame, u) == 4 &&
    offsetof(LibraAtlasFrame, v) == 8 && offsetof(LibraAtlasFrame, width) == 12 &&
    offsetof(LibraAtlasFrame, height) == 16);
LIBRA_INTEROP_ASSERT(sizeof(LibraSpriteVertex) == 36 && LIBRA_INTEROP_ALIGNOF(LibraSpriteVertex) == 4);
LIBRA_INTEROP_ASSERT(offsetof(LibraSpriteVertex, x) == 0 && offsetof(LibraSpriteVertex, y) == 4 &&
    offsetof(LibraSpriteVertex, z) == 8 && offsetof(LibraSpriteVertex, u) == 12 &&
    offsetof(LibraSpriteVertex, v) == 16 && offsetof(LibraSpriteVertex, r) == 20 &&
    offsetof(LibraSpriteVertex, g) == 24 && offsetof(LibraSpriteVertex, b) == 28 &&
    offsetof(LibraSpriteVertex, a) == 32);
LIBRA_INTEROP_ASSERT(sizeof(LibraGeneratorCapture) == 32 && LIBRA_INTEROP_ALIGNOF(LibraGeneratorCapture) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraGeneratorCapture, nodeId) == 0 &&
    offsetof(LibraGeneratorCapture, inputSlot) == 16 && offsetof(LibraGeneratorCapture, component) == 20 &&
    offsetof(LibraGeneratorCapture, value) == 24);
LIBRA_INTEROP_ASSERT(sizeof(LibraGeneratorEvent) == 48 && LIBRA_INTEROP_ALIGNOF(LibraGeneratorEvent) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraGeneratorEvent, containerId) == 8 &&
    offsetof(LibraGeneratorEvent, instanceId) == 24 && offsetof(LibraGeneratorEvent, startTime) == 32 &&
    offsetof(LibraGeneratorEvent, seed) == 40);
LIBRA_INTEROP_ASSERT(sizeof(LibraGeneratorSignalEvent) == 56 &&
    LIBRA_INTEROP_ALIGNOF(LibraGeneratorSignalEvent) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraGeneratorSignalEvent, instanceId) == 16 &&
    offsetof(LibraGeneratorSignalEvent, nodeId) == 24 &&
    offsetof(LibraGeneratorSignalEvent, time) == 40 &&
    offsetof(LibraGeneratorSignalEvent, seed) == 48);
LIBRA_INTEROP_ASSERT(sizeof(LibraGeneratorLifecycle) == 40 && LIBRA_INTEROP_ALIGNOF(LibraGeneratorLifecycle) == 4);
LIBRA_INTEROP_ASSERT(offsetof(LibraGeneratorLifecycle, flags) == 32 &&
    offsetof(LibraGeneratorLifecycle, instructionBudget) == 36);
LIBRA_INTEROP_ASSERT(sizeof(LibraLifetimeSample) == 32 && LIBRA_INTEROP_ALIGNOF(LibraLifetimeSample) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraLifetimeSample, age) == 0 &&
    offsetof(LibraLifetimeSample, remaining) == 8 && offsetof(LibraLifetimeSample, normalizedAge) == 16 &&
    offsetof(LibraLifetimeSample, expired) == 24 && offsetof(LibraLifetimeSample, infinite) == 28);
LIBRA_INTEROP_ASSERT(sizeof(LibraSpawnableBinding) == 120 && LIBRA_INTEROP_ALIGNOF(LibraSpawnableBinding) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraSpawnableBinding, containerId) == 0 &&
    offsetof(LibraSpawnableBinding, signalTypeId) == 16 && offsetof(LibraSpawnableBinding, pool) == 32 &&
    offsetof(LibraSpawnableBinding, inputCount) == 40 && offsetof(LibraSpawnableBinding, widths) == 48 &&
    offsetof(LibraSpawnableBinding, colors) == 52 && offsetof(LibraSpawnableBinding, templateNodeIds) == 56);
LIBRA_INTEROP_ASSERT(sizeof(LibraSpawnableSignalInputBinding) == 72 &&
    LIBRA_INTEROP_ALIGNOF(LibraSpawnableSignalInputBinding) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraSpawnableSignalInputBinding, signalTypeId) == 16 &&
    offsetof(LibraSpawnableSignalInputBinding, pool) == 32 &&
    offsetof(LibraSpawnableSignalInputBinding, proxyNodeId) == 40 &&
    offsetof(LibraSpawnableSignalInputBinding, signalNodeId) == 56);
LIBRA_INTEROP_ASSERT(sizeof(LibraGameIoEvent) == 160 &&
    LIBRA_INTEROP_ALIGNOF(LibraGameIoEvent) == 8);
LIBRA_INTEROP_ASSERT(sizeof(LibraSpawnableHostEvent) == 64 &&
    LIBRA_INTEROP_ALIGNOF(LibraSpawnableHostEvent) == 8);
LIBRA_INTEROP_ASSERT(offsetof(LibraSpawnableHostEvent, containerId) == 8 &&
    offsetof(LibraSpawnableHostEvent, instanceId) == 24 &&
    offsetof(LibraSpawnableHostEvent, time) == 32 &&
    offsetof(LibraSpawnableHostEvent, seed) == 40 &&
    offsetof(LibraSpawnableHostEvent, signalNodeId) == 48);
#undef LIBRA_INTEROP_ASSERT
#undef LIBRA_INTEROP_ALIGNOF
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
LIBRA_INTEROP_API uint32_t LIBRA_INTEROP_CALL libra_abi_version(void);
/* Instances retain program ownership even after its public handle is released. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_program_release(LibraProgram program);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_instance_create(
    LibraProgram program, LibraInstance* outInstance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_instance_release(LibraInstance instance);
/* Set before each evaluation for Effect Age and Delta Time nodes. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_instance_set_time_context(
    LibraInstance instance, double effectTime, double frameDelta);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_instance_set_quality(
    LibraInstance instance, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_bind_value(
    LibraInstance instance, const uint8_t nodeId[16], LibraBinding* outBinding);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_bind_parameter(
    LibraInstance instance, const uint8_t nodeId[16], uint32_t inputSlot,
    uint32_t component, LibraBinding* outBinding);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_value_type(
    LibraInstance instance, LibraBinding binding, LibraValueType* outType);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_parameter_type(
    LibraInstance instance, LibraBinding binding, LibraValueType* outType);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_value_read_int32(
    LibraInstance instance, LibraBinding binding, int32_t* outValue);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_parameter_get_int32(
    LibraInstance instance, LibraBinding binding, int32_t* outValue);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_parameter_set_int32(
    LibraInstance instance, LibraBinding binding, int32_t value);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_parameter_get(
    LibraInstance instance, LibraBinding binding, double* outValue);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_parameter_set(
    LibraInstance instance, LibraBinding binding, double value);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_values_read(
    LibraInstance instance, const LibraBinding* bindings, uint32_t count, LibraValue* outValues);
/* Validates all tokens before updating. On failure output is unspecified; do not
   render stale/partial data. Zero count permits update without reading outputs. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_evaluate(
    LibraInstance instance, double time, const LibraBinding* bindings,
    uint32_t count, LibraValue* outValues);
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
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_start(
    LibraInstance instance, double duration, uint32_t infinite,
    const uint8_t onStartNodeId[16], uint32_t instructionBudget, LibraLifetimeSample* outSample);
/* Capture a finite scalar duration from the initial evaluation, before OnStart.
   The captured value is not affected by subsequent property changes. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_start_captured(
    LibraInstance instance, const uint8_t lifeNodeId[16],
    const uint8_t onStartNodeId[16], uint32_t instructionBudget, LibraLifetimeSample* outSample);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_advance(
    LibraInstance instance, double elapsed, LibraLifetimeSample* outSample);
/* After deadline, keep the parent active while owned work completes. Do not
   report final destruction until all children and continuations have finished. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_drain(LibraInstance instance, double elapsed);
/* Bounded owner-thread continuation queue. Advance/drain must not skip the
   next scheduled time; take consumes a due event before the host delivers it. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_schedule(
    LibraInstance instance, double time, uint64_t token);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_next_scheduled(
    LibraInstance instance, LibraScheduledEvent* outEvent, uint32_t* hasEvent);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_take_scheduled(
    LibraInstance instance, LibraScheduledEvent* outEvent, uint32_t* hasEvent);
/* Deferred signal continuations use the instance's local effect time. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_next_deferred_signal(
    LibraInstance instance, double* outTime, uint32_t* hasSignal);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_dispatch_deferred_signal(
    LibraInstance instance, double time, uint32_t instructionBudget);
/* Mark the owner for natural termination; scheduled work still drains before Destroy. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_request_natural_end(LibraInstance instance);
/* Dispatch natural root Destroy at most once after owned work is quiescent. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_destroy(
    LibraInstance instance, const uint8_t nodeId[16], uint32_t instructionBudget);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_finish(LibraInstance instance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_stop(LibraInstance instance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_sample_sprite_atlas(
    double frame, uint32_t columns, uint32_t rows, LibraAtlasFrame* outFrame);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_sample_sprite_rect(
    uint32_t frameIndex, float u, float v, float width, float height, LibraAtlasFrame* outFrame);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_sample_sprite_sequence(
    double frameInput, double elapsedSeconds, double fps, const double* durationFrames,
    uint32_t frameCount, uint32_t startFrame, uint32_t endFrame, uint32_t loop,
    uint32_t playing, uint32_t* outFrameIndex);
/* Each key has six doubles: frame, x, y, Z rotation (degrees), sx, sy.
   The caller owns all buffers. outPose has five doubles in the same order as
   the key after frame. Clip duration is shared across visible draws. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_sample_sprite_composition(
    double elapsedSeconds, double fps, double durationFrames, uint32_t loop,
    const double* cellDurations, uint32_t frameCount, const double* keys, uint32_t keyCount,
    uint32_t* outFrameIndex, double outPose[5]);
/* Top-left-origin UVs; four vertices in TL, TR, BR, BL order. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_make_sprite_quad(
    const LibraAtlasFrame* frame, float width, float height, LibraSpriteVertex outVertices[4]);

/* Manual, synchronous runtime-only instance pool. The program is retained until
   pool release. Captures override template defaults at spawn, not live bindings.
   The event queue must be drained; full queues reject spawn/stop/reset. Event kind
   1 is spawn and 2 is stop. Configured lifecycle pools additionally emit 3
   (local Destroy) only on natural lifetime expiry. Drain and route Destroy
   before finalize; the frozen instance remains readable until then.
   All IDs are scoped to this pool and never reused.
   Evaluations use time minus spawn time, independent for each instance. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_pool_create(
    LibraProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity, LibraGeneratorPool* outPool);
/* Extended queue capture limit is 1..256 scalar lanes; legacy create uses 16. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_pool_create_ex(
    LibraProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity, uint32_t maxCaptureLanes,
    LibraGeneratorPool* outPool);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_pool_release(LibraGeneratorPool pool);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_spawn(
    LibraGeneratorPool pool, double time, const LibraGeneratorCapture* captures,
    uint32_t count, LibraGeneratorInstance* outInstance);
/* enqueue is allocation-free and snapshots at most 16 scalar components.
   process runs on the owner thread; failed commands remain queued for retry. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_enqueue_spawn(
    LibraGeneratorPool pool, double time, const LibraGeneratorCapture* captures, uint32_t count);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_enqueue_spawn_ex(
    LibraGeneratorPool pool, double time, const LibraGeneratorCapture* captures, uint32_t count);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_process_spawns(
    LibraGeneratorPool pool, uint32_t maxCommands, uint32_t* processed);
enum { LIBRA_LIFECYCLE_ON_START = 1, LIBRA_LIFECYCLE_LIFE = 2, LIBRA_LIFECYCLE_DEFERRED_SIGNALS = 4 };
/* Configure an empty pool. After spawn, apply Live inputs, then start exactly
   once. Life is a scalar duration in seconds; zero expires after OnStart. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_configure_lifecycle(
    LibraGeneratorPool pool, const LibraGeneratorLifecycle* lifecycle);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_start(
    LibraGeneratorPool pool, LibraGeneratorInstance instance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_finalize(
    LibraGeneratorPool pool, LibraGeneratorInstance instance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_stop(
    LibraGeneratorPool pool, LibraGeneratorInstance instance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_reset(LibraGeneratorPool pool);
/* Host supplies only lanes configured Live; captured lanes are not changed. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_set_live(
    LibraGeneratorPool pool, LibraGeneratorInstance instance,
    const LibraGeneratorCapture* values, uint32_t count);
/* Apply CaptureAtSpawn lanes to a materialized instance before start. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_set_captured(
    LibraGeneratorPool pool, LibraGeneratorInstance instance,
    const LibraGeneratorCapture* values, uint32_t count);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_set_signal_outputs(
    LibraGeneratorPool pool, const uint8_t* nodeIds, uint32_t count);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_dispatch_signal(
    LibraGeneratorPool pool, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_next_signal_event(
    LibraGeneratorPool pool, LibraGeneratorSignalEvent* outEvent, uint32_t* hasEvent);
/* Supply effect elapsed time and the game frame's delta before each evaluation. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_set_time_context(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, double effectTime, double frameDelta);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_evaluate(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, double time);
/* Due times use the containing effect clock; elapsed returns the actual local
   evaluation age, including draining past the lifetime deadline. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_next_deferred_signal(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, double* outTime, uint32_t* hasSignal);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_dispatch_deferred_signal(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, double time, uint32_t instructionBudget);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_elapsed(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, double* outElapsed);
/* At-most-once natural owner end request at the instance's last evaluated global time. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_owner_destroy(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, const uint8_t nodeId[16],
    double time, uint32_t instructionBudget);
/* Last successful sample; infinite lifetimes report infinite remaining and normalizedAge 0. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_lifetime(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, LibraLifetimeSample* outSample);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_value(
    LibraGeneratorPool pool, LibraGeneratorInstance instance, const uint8_t nodeId[16],
    LibraValue* outValue);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_generator_next_event(
    LibraGeneratorPool pool, LibraGeneratorEvent* outEvent, uint32_t* hasEvent);
/* Load a v3 parent using package-provided per-container descriptors. The pools
   are retained by the program; release handles independently. Dispatch only
   enqueues captures; call generator_process_spawns outside the callback. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_dispatch_signal(
    LibraInstance instance, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_effect_dispatch_signal(
    LibraInstance instance, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
/* Configure Game I/O once after instance creation; port descriptors are read
   from the validated bytecode and copied into the owner-thread facade. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_configure(
    LibraInstance instance, uint32_t eventCapacity,
    const uint8_t containerId[16], uint64_t instanceId);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_set_property(
    LibraInstance instance, const char* name, const double* values, uint32_t width);
/* Matrix values are 16 row-major doubles, matching Matrix Compose row order.
   Set Owner Matrix after configure and before start; it may be updated between frames. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_set_owner_matrix(
    LibraInstance instance, const double values[16]);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_start(
    LibraInstance instance, double time, const uint8_t onStartNodeId[16], uint32_t instructionBudget);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_update(
    LibraInstance instance, double time);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_fire_signal(
    LibraInstance instance, const char* name, double time, uint32_t instructionBudget);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_publish_properties(LibraInstance instance);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_game_io_next_event(
    LibraInstance instance, LibraGameIoEvent* outEvent, uint32_t* hasEvent);

typedef enum LibraSpawnableScopeKind {
    LIBRA_SPAWNABLE_SCOPE_EFFECT = 0,
    LIBRA_SPAWNABLE_SCOPE_INSTANCE = 1
} LibraSpawnableScopeKind;

typedef enum LibraSpawnableHostEventKind {
    LIBRA_SPAWNABLE_EVENT_SPAWN = 1,
    LIBRA_SPAWNABLE_EVENT_STOP = 2,
    LIBRA_SPAWNABLE_EVENT_DESTROY = 3,
    LIBRA_SPAWNABLE_EVENT_SIGNAL = 4,
    LIBRA_SPAWNABLE_EVENT_FORCE_TERMINATED = 5
} LibraSpawnableHostEventKind;

/* Engine-neutral owner-thread host for versioned LFXP Spawnable packages.
   Event kind values are 1=Spawn, 2=Stop, 3=natural Destroy, 4=local Signal,
   5=ForceTerminated (never natural Destroy).
   QueueRejected is recoverable: drain events and retry advance at the same time. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_create(
    const uint8_t* bytes, uint64_t byteCount, uint32_t maxActivePerTemplate,
    uint64_t memoryBudgetBytesPerTemplate, uint32_t eventCapacity,
    uint32_t instructionBudget, LibraSpawnableHostHandle* outHost);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_release(
    LibraSpawnableHostHandle host);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_advance(
    LibraSpawnableHostHandle host, double time, double frameDelta);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_dispatch_signal(
    LibraSpawnableHostHandle host, const uint8_t nodeId[16]);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_fire_game_signal(
    LibraSpawnableHostHandle host, const char* name);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_game_property(
    LibraSpawnableHostHandle host, const char* name, const double* values, uint32_t width);
/* Instance ports are distinct from shared root Game I/O. Acquire generation
   for a live (container,instance) target; include it in all subsequent calls.
   Values are 1..4 lanes or a row-major 16-lane matrix. Set takes effect at the
   next evaluation; get reads the last completed evaluation. Signals deliver
   only to this instance. Output signals use next_game_io_event with nonzero
   containerId/instanceId; resolve their portIndex using the instance name API.
   Owner-thread only; no implicit broadcast or cross-host fallback. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_instance_target(
    LibraSpawnableHostHandle host, const uint8_t containerId[16],
    LibraGeneratorInstance instance, uint64_t* outGeneration);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_instance_property(
    LibraSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LibraGeneratorInstance instance, const char* name, const double* values, uint32_t width);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_get_instance_property(
    LibraSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LibraGeneratorInstance instance, const char* name, double values[16], uint32_t* outWidth);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_fire_instance_signal(
    LibraSpawnableHostHandle host, uint64_t generation, const uint8_t containerId[16],
    LibraGeneratorInstance instance, const char* name);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_copy_instance_game_io_port_name(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint32_t index,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_owner_matrix(
    LibraSpawnableHostHandle host, const double values[16]);
// World Field (#82): row-major effect-to-world transform (translation at 3, 7, 11)
// in host coordinates. Read by libra_effect_world_advance at the start of each frame.
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_world_matrix(
    LibraSpawnableHostHandle host, const double values[16]);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_coordinate_basis(
    LibraSpawnableHostHandle host, const LibraCoordinateBasis* basis);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_game_spatial_property(
    LibraSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_quality(
    LibraSpawnableHostHandle host, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_set_node_parameter(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], const uint8_t nodeId[16],
    uint32_t inputSlot, uint32_t component, uint8_t isInt32, int32_t intValue, double floatValue);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_apply_parameter_delta(
    LibraSpawnableHostHandle host, const char* jsonUtf8, uint64_t length);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_request_natural_end(
    LibraSpawnableHostHandle host);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_stop(
    LibraSpawnableHostHandle host);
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
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_force_terminate(
    LibraSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LibraGeneratorInstance instance);
/* Notification only: each call dispatches one arrival to userSignalNodeId.
   No natural end, fixed phase mode, Lifetime change, or implicit Destroy. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_notify_end_request(
    LibraSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LibraGeneratorInstance instance, const uint8_t userSignalNodeId[16]);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_root_value(
    LibraSpawnableHostHandle host, const uint8_t nodeId[16], LibraValue* outValue);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_child_value(
    LibraSpawnableHostHandle host, const uint8_t containerId[16],
    LibraGeneratorInstance instance, const uint8_t nodeId[16], LibraValue* outValue);
/* Additive: effect time after which the scope creates no new particles, or
   +infinity while no end is known (root natural end/stop/finish; child Life
   Time deadline). Released child scopes return INVALID_HANDLE. Do not sample
   emission inputs for a frame starting at or after this time. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_scope_emission_end(
    LibraSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16],
    LibraGeneratorInstance instance, double* outEndTime);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_next_event(
    LibraSpawnableHostHandle host, LibraSpawnableHostEvent* outEvent, uint32_t* hasEvent);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_next_game_io_event(
    LibraSpawnableHostHandle host, LibraGameIoEvent* outEvent, uint32_t* hasEvent);
/* Copies a root Game I/O port name as strict UTF-8 without a trailing NUL.
   Query with destination=NULL/capacity=0; short buffers are left unchanged and
   return INSUFFICIENT_WORK with the required byte count. Invalid indices return
   INVALID_ARGUMENT. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_copy_game_io_port_name(
    LibraSpawnableHostHandle host, uint32_t index, uint8_t* destination,
    uint64_t capacity, uint64_t* outByteCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_active_count(
    LibraSpawnableHostHandle host, uint64_t* outCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_root_finished(
    LibraSpawnableHostHandle host, uint32_t* outFinished);
enum {
    LIBRA_SPAWNABLE_RENDER_CONFIGURATION = 0,
    LIBRA_SPAWNABLE_GPU_CONTAINERS = 1,
    LIBRA_SPAWNABLE_GPU_PROGRAMS = 2
};
/* Immutable template metadata is available before advance and after stop.
   IDs use compiler big-endian byte order. Payloads are opaque bytes, without
   an added terminator. All returned data is copied into caller-owned storage. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_template_count(
    LibraSpawnableHostHandle host, uint64_t* outCount);
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_template_id(
    LibraSpawnableHostHandle host, uint64_t index, uint8_t outContainerId[16]);
/* Query required bytes with destination=NULL and capacity=0. A short buffer
   returns INSUFFICIENT_WORK and the required size without changing its bytes.
   Unknown containers return NODE_NOT_FOUND. No native pointer is retained. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_copy_template_payload(
    LibraSpawnableHostHandle host, const uint8_t containerId[16], uint32_t kind,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* Same copy/query rules for effect-root metadata. Legacy LFXP v1 has no root
   payloads and returns zero bytes; re-export to recover authored root data. */
LIBRA_INTEROP_API LibraResult LIBRA_INTEROP_CALL libra_spawnable_host_copy_root_payload(
    LibraSpawnableHostHandle host, uint32_t kind, uint8_t* destination,
    uint64_t capacity, uint64_t* outByteCount);

#ifdef __cplusplus
}
#endif
#endif
