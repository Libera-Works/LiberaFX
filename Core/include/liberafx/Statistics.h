#ifndef LIBERAFX_STATISTICS_H
#define LIBERAFX_STATISTICS_H

/* LIBERA FX C interface: Counters, limits and profiling hooks. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

/* ---- Profiling hooks: begin / end markers around runtime work ---- */

enum {
    LIBERA_PROFILE_EVENT_LOAD = 0, LIBERA_PROFILE_EVENT_INITIALIZE = 1, LIBERA_PROFILE_EVENT_CLEANUP = 2,
    LIBERA_PROFILE_EVENT_SCHEDULE = 3, LIBERA_PROFILE_EVENT_EVALUATE = 4, LIBERA_PROFILE_EVENT_NODE = 5,
    LIBERA_PROFILE_EVENT_SIGNAL = 6, LIBERA_PROFILE_EVENT_BIND = 7, LIBERA_PROFILE_EVENT_READ_VALUE = 8,
    LIBERA_PROFILE_EVENT_READ_PARAMETER = 9, LIBERA_PROFILE_EVENT_WRITE_PARAMETER = 10,
    LIBERA_PROFILE_EVENT_RENDER_SUBMIT = 11, LIBERA_PROFILE_EVENT_COUNT = 12
};
enum { LIBERA_PROFILE_NO_NODE = 0xffffffffu };

/* begin returns a token (0 = not traced: end is not called); a traced begin is ended on the same thread. */
typedef uint64_t (LIBERA_INTEROP_CALL *LiberaProfileBegin)(void* context, uint32_t event, uint32_t nodeIndex);
typedef void (LIBERA_INTEROP_CALL *LiberaProfileEnd)(void* context, uint64_t token);

typedef struct LiberaProfilingHooks {
    uint32_t structSize;
    uint32_t nodes;     /* 1: a NODE event per node evaluation */
    uint32_t accessors; /* 1: BIND / READ_* / WRITE_PARAMETER events */
    uint32_t reserved;
    LiberaProfileBegin begin; /* begin and end both set, or both NULL (removes the hooks) */
    LiberaProfileEnd end;
    void* context;
} LiberaProfilingHooks;

/* The event's marker name ("Libera.Evaluate", ...), a static NUL-terminated string. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_profile_event_name(uint32_t event);
/* Profiles a standalone instance. BUSY while it evaluates. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_profiling(LiberaInstance instance,
    const LiberaProfilingHooks* hooks);

/* Counters, the "counters" of Limits.json in order. */
enum {
    LIBERA_STATISTICS_CPU_SPAWNS = 0,                 /* spawns beyond a CPU system's capacity (dropped) */
    LIBERA_STATISTICS_CPU_EVENTS = 1,                 /* particle events beyond the event queue (dropped) */
    LIBERA_STATISTICS_CPU_SIGNALS = 2,                /* signals beyond a system's signal queue (dropped) */
    LIBERA_STATISTICS_FIELD_TRUNCATIONS = 3,          /* Field binds that left sources out (Max Sources) */
    LIBERA_STATISTICS_PARTICLE_FIELD_TRUNCATIONS = 4, /* Particle Field gathers beyond 65536 particles */
    LIBERA_STATISTICS_FLUID_DROPS = 5,                /* engine: fluids that did not run (fluid memory cap) */
    LIBERA_STATISTICS_VISIBILITY_SKIPS = 6,           /* engine: render data builds skipped (not visible) */
    LIBERA_STATISTICS_QUALITY_STOP_SPAWNS = 7,        /* spawns dropped while their Spawnable Group is stopped at the quality tier (#254) */
    LIBERA_STATISTICS_SIGNAL_VALUE_REJECTS = 8,       /* signal firings with a value rejected over the per-frame limit (#257) */
    LIBERA_STATISTICS_GROUP_INSTANCE_REJECTS = 9,     /* spawns left out: a Spawnable Group ran as many instances as it may (#376) */
    LIBERA_STATISTICS_GROUP_MEMORY_REJECTS = 10,      /* spawns left out: a Spawnable Group's instances use all the memory they may (#376) */
    LIBERA_STATISTICS_SIGNAL_PROPERTY_DROPS = 11,     /* Output Signals that came without Output Properties: too many were unread (#290) */
    LIBERA_STATISTICS_RENDERER_MISSING = 12,          /* engine: draws whose project renderer is not registered, once per scope instance (#302) */
    LIBERA_STATISTICS_GPU_EVENT_SPAWNS = 13,          /* engine: children of GPU Event Points beyond the reader's capacity in one step (#399) */
    LIBERA_STATISTICS_COUNTER_COUNT = 14,
    LIBERA_STATISTICS_COUNTER_SLOTS = 16              /* room in LiberaEffectStatistics.counters */
};

/* Limit classes. */
enum {
    LIBERA_LIMIT_TEMPORARY = 0,  /* to be lifted later */
    LIBERA_LIMIT_GUARD = 1,      /* a feature that does not exist yet */
    LIBERA_LIMIT_CONSTRAINT = 2  /* a real memory, API, index or capacity limit */
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEffectStatistics {
    uint32_t structSize;    /* in: sizeof(LiberaEffectStatistics) as the caller knows it; out: bytes written */
    uint32_t systems;       /* CPU Particle systems with a live scope */
    uint32_t scopes;        /* live scopes with CPU Particle worlds */
    uint32_t counterCount;  /* counters[] entries in use (LIBERA_STATISTICS_COUNTER_COUNT) */
    uint64_t cpuParticles;
    uint64_t cpuCapacity;
    uint64_t cpuBytes;      /* CPU particle storage */
    uint64_t advanceCount;  /* advances measured since the host started */
    uint64_t advanceLastNs; /* CPU time of the last advance */
    uint64_t advanceMaxNs;
    uint64_t advanceTotalNs;
    uint64_t gpuCapacity;   /* engine report: GPU particle slots */
    uint64_t gpuBytes;      /* engine report: GPU buffers and textures of the effect */
    uint64_t gpuTimeNs;     /* engine report: GPU time of the last frame, when gpuTimeValid */
    uint64_t vertices;      /* engine report: vertices Libera built in the last frame (ribbons, metaballs) */
    uint64_t renderBytes;   /* engine report: CPU-side render data */
    uint64_t instances;     /* engine report: sprite and model instances submitted in the last frame */
    uint32_t gpuTimeValid;
    uint32_t reserved;
    uint64_t counters[LIBERA_STATISTICS_COUNTER_SLOTS];
    /* #251 (thread-provider.md §6a/§6b), written when structSize reaches them: what a parallel effect world orders this
       effect by: its work estimate, the compiled cost weight from the package (0 = none) and its measured effect-world
       advance time (EWMA, ns; 0 until an effect world has measured it). */
    uint64_t scheduleWork;
    uint64_t scheduleWeight;
    uint64_t scheduleCostNs;
    /* #264, written when structSize reaches them: how the CPU particle worlds of one Spawnable template's instances
       advanced together in the last advance that ran a group: LIBERA_CPU_GROUP_FALLBACK_NONE (on the game's threads) or why one after
       another; the custom node that caused it (PROJECT_CUSTOM_NODE); worlds in the largest group and the threads it
       ran on; groups of two or more worlds since the host started, and of those the ones that ran one after another. */
    uint8_t groupFallback;
    uint8_t groupLanes;
    uint8_t reservedGroup[2];
    uint32_t groupWorlds;
    uint8_t groupFallbackNode[16];
    uint64_t groups;
    uint64_t serialGroups;
} LiberaEffectStatistics;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSystemStatistics {
    uint32_t structSize;    /* written by the runtime: bytes of each element it filled */
    uint32_t scopes;        /* live scopes running the system (0: only ended scopes; drop counts kept) */
    uint8_t systemId[16];
    uint64_t particles;
    uint64_t capacity;
    uint64_t bytes;
    uint64_t droppedSpawns;
    uint64_t droppedEvents;
    uint64_t droppedSignals;
    /* #151: what each stage's last step ran on: LIBERA_CPU_BATCH_FALLBACK_NONE (the batch path) or why it ran on the
       interpreter; the program node that caused it (zero when no single node does); particle evaluations on each path
       since the scope started (summed over live scopes). */
    uint8_t spawnFallback;
    uint8_t updateFallback;
    uint8_t updateLanes;          /* threads the last batched Update step ran on (0 when not batched) */
    uint8_t reservedFallback[5];
    uint8_t spawnFallbackNode[16];
    uint8_t updateFallbackNode[16];
    uint64_t spawnBatchedRuns;
    uint64_t spawnInterpretedRuns;
    uint64_t updateBatchedRuns;
    uint64_t updateInterpretedRuns;
} LiberaSystemStatistics;

/* #151: LiberaSystemStatistics.spawnFallback / updateFallback (liberafx/engine/Host/LbStatistics.h CpuBatchFallback). */
enum {
    LIBERA_CPU_BATCH_FALLBACK_NONE = 0,               /* the batch path (blocks of 32 particles) */
    LIBERA_CPU_BATCH_FALLBACK_NOT_RUN = 1,
    LIBERA_CPU_BATCH_FALLBACK_DISABLED = 2,           /* the host turned batching off */
    LIBERA_CPU_BATCH_FALLBACK_GAME_IO = 3,
    LIBERA_CPU_BATCH_FALLBACK_ENUM_SELECT = 4,
    LIBERA_CPU_BATCH_FALLBACK_LOGICAL = 5,
    LIBERA_CPU_BATCH_FALLBACK_BRANCH_GUARD = 6,
    LIBERA_CPU_BATCH_FALLBACK_STATEFUL_NODE = 7,
    LIBERA_CPU_BATCH_FALLBACK_CUSTOM_NODE_STATE = 8,
    LIBERA_CPU_BATCH_FALLBACK_PARTICLE_READ = 9,
    LIBERA_CPU_BATCH_FALLBACK_OPERATION = 10,
    LIBERA_CPU_BATCH_FALLBACK_SIGNAL_FLOW = 11,
    LIBERA_CPU_BATCH_FALLBACK_BOUND_CUSTOM_INPUT = 12,
    LIBERA_CPU_BATCH_FALLBACK_COLUMNS = 13,
    LIBERA_CPU_BATCH_FALLBACK_OUT_OF_MEMORY = 14,
    LIBERA_CPU_BATCH_FALLBACK_SPAWN_NEEDS_UPDATE = 15,
    LIBERA_CPU_BATCH_FALLBACK_EVENTS = 16,
    LIBERA_CPU_BATCH_FALLBACK_VALUE_ERROR = 17,
    LIBERA_CPU_BATCH_FALLBACK_TIME_CONTEXT = 18,
    LIBERA_CPU_BATCH_FALLBACK_COUNT = 19
};

/* #264: LiberaEffectStatistics.groupFallback (liberafx/engine/Host/LbStatistics.h CpuGroupFallback). */
enum {
    LIBERA_CPU_GROUP_FALLBACK_NONE = 0,                /* on the game's threads */
    LIBERA_CPU_GROUP_FALLBACK_NOT_RUN = 1,             /* no group of two or more worlds has advanced yet */
    LIBERA_CPU_GROUP_FALLBACK_DISABLED = 2,            /* the host turned instance groups off */
    LIBERA_CPU_GROUP_FALLBACK_ONE_THREAD = 3,          /* the game gave one thread (or none) */
    LIBERA_CPU_GROUP_FALLBACK_SMALL = 4,               /* too few particles for a second thread */
    LIBERA_CPU_GROUP_FALLBACK_PROJECT_CUSTOM_NODE = 5, /* a project custom node not declared worker-safe */
    LIBERA_CPU_GROUP_FALLBACK_PHASE_TIMERS = 6,        /* a phase-timer build (benchmarks) */
    LIBERA_CPU_GROUP_FALLBACK_COUNT = 7
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaEngineStatistics {
    uint32_t structSize;
    uint32_t gpuTimeValid;
    uint64_t gpuCapacity;
    uint64_t gpuBytes;
    uint64_t gpuTimeNs;
    uint64_t vertices;
    uint64_t renderBytes;
    uint64_t instances;
} LiberaEngineStatistics;

/* statistics->structSize must be at least 8. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_statistics(
    LiberaSpawnableHostHandle host, LiberaEffectStatistics* outStatistics);
/* #257: only the counters of libera_spawnable_host_statistics (LIBERA_STATISTICS_*), without allocating: what an
   engine reads every frame to warn about the first drop of each kind. Writes min(capacity, *outCount) values; *outCount =
   LIBERA_STATISTICS_COUNTER_COUNT. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_counters(
    LiberaSpawnableHostHandle host, uint64_t counters[], uint32_t capacity, uint32_t* outCount);
/* #376: the Spawnable Group that left out the most spawns at one of its two limits since the host started: running
   instances (memory 0, limit = instances) or their memory (memory 1, limit = bytes). LIBERA_NOT_READY: none did. It
   searches, so call it when LIBERA_STATISTICS_GROUP_INSTANCE_REJECTS or _GROUP_MEMORY_REJECTS leaves zero. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaInstanceLimitReport {
    uint8_t containerId[16];
    uint64_t rejected;
    uint64_t limit;
} LiberaInstanceLimitReport;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_limit_report(
    LiberaSpawnableHostHandle host, uint32_t memory, LiberaInstanceLimitReport* out);
/* The warning about it (#647): group and setting (your own setting that lowers this limit) are UTF-8 with a NUL. *outBytes: its length
   without the NUL; text receives it, NUL-terminated and cut to capacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_limit_text(const LiberaInstanceLimitReport* report, uint32_t memory,
    const char* group, const char* setting, char* text, uint32_t capacity, uint32_t* outBytes);
/* #445, #352: what the editor's preview shows of a playing effect, as UTF-8 JSON (docs/design/preview-report.md):
   {"failure":{"result":9,"nodes":["uuid"]},"signals":[{"node":"uuid","count":3}]}.
   error: what the last advance or signal returned; with LIBERA_OK there is no "failure". nodes: the node that gave the error,
   then the nodes around it. signals: the Output Signals sent since the effect started. outByteCount gets the size without a
   terminator; destination null asks for the size only. Owner thread, between advances, before the host is released. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_preview_report(
    LiberaSpawnableHostHandle host, LiberaResult error, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* #581: a rate (burst 0) or the number of a burst (burst 1) that a graph wires into GPU particles, as every engine takes it: a rate
   from 0 to 1000000, a burst rounded down; below 0 and not a number are 0. A wrong value is told once, like those of CPU
   particles. containerId: null at the root. nodeId: where the value was read. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_births(
    LiberaSpawnableHostHandle host, uint32_t burst, const uint8_t containerId[16], const uint8_t nodeId[16], double value, double* out);
/* #376: the name of a Spawnable Group or Effect node for a message, UTF-8 without a closing 0, its owners before it
   ("Rocket / Burst"); its id as text when the package has no name for it. destination 0: only the size.
   LIBERA_INSUFFICIENT_WORK: capacity is too small. LIBERA_NODE_NOT_FOUND: no such group. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_copy_group_name(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint8_t destination[], uint64_t capacity,
    uint64_t* outByteCount);
/* #271: the editor's CPU cost measurement of one host (docs/design/thread-provider.md has the threads; the sections
   are in Core/Source/Host/LbCostTiming.h). set_cost_timing(1) starts counting from zero, 0 (the default) stops: off, no
   clock is read. Owner thread, between advances. cost_timing copies the cumulative nanoseconds since it was turned on
   (zeros while off); costTiming->structSize at least 8. The rest of each advance (parent graph, Spawn and Signal
   routing, scheduling) is totalNs minus the three sections. An effect world counts each timed host's share of its
   shared World Field and Point Set work in fieldTopologyNs and totalNs. #298: worldFieldsNs is the World Field part of
   fieldTopologyNs; the lingering wind and the Simulation Fields' steps are inside it. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCostTiming {
    uint32_t structSize;
    uint32_t reserved;
    uint64_t frames;
    uint64_t totalNs;
    uint64_t particlesNs;
    uint64_t childrenNs;
    uint64_t fieldTopologyNs;
    uint64_t worldFieldsNs;
    uint64_t lingeringWindNs;
    uint64_t simulationFieldsNs;
} LiberaCostTiming;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_cost_timing(
    LiberaSpawnableHostHandle host, uint32_t on);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cost_timing(
    LiberaSpawnableHostHandle host, LiberaCostTiming* outCostTiming);
/* Per CPU Particle system, merged over scopes. stride = sizeof(LiberaSystemStatistics) as the caller knows it (at
   least 24). Writes min(capacity, *outCount) elements; *outCount = all systems. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_system_statistics(
    LiberaSpawnableHostHandle host, void* systems, uint32_t stride, uint32_t capacity, uint32_t* outCount);
/* #151: the stable name of a LIBERA_CPU_BATCH_FALLBACK_* value ("batch", "enumSelect", ...; "unknown" past the end).
   Static string. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_cpu_batch_fallback_name(uint32_t fallback);
/* #264: the stable name of a LIBERA_CPU_GROUP_FALLBACK_* value ("threads", "oneThread", ...; "unknown" past the end).
   Static string. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_cpu_group_fallback_name(uint32_t fallback);
/* *outNow: 1 when the engine collects now: its report, its counts and the warnings about losses. Once a frame, after the advance; it is 1 in the
   first frame, four times a second, after a group started or ended, with a message that waits and when the effect is over. Who reads the
   statistics collects first, whatever this says. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_take_statistics_turn(
    LiberaSpawnableHostHandle host, uint32_t* outNow);
/* The engine's numbers of the last frame; replaces the previous report. values->structSize at least 8. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_report_engine_statistics(
    LiberaSpawnableHostHandle host, const LiberaEngineStatistics* values);
/* Adds to an engine-counted counter (LIBERA_STATISTICS_FLUID_DROPS, LIBERA_STATISTICS_VISIBILITY_SKIPS,
   LIBERA_STATISTICS_RENDERER_MISSING, LIBERA_STATISTICS_GPU_EVENT_SPAWNS). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_add_engine_count(
    LiberaSpawnableHostHandle host, uint32_t counter, uint64_t count);
/* The engine's fluid pool had no room for a fluid of this effect under its cap (bytes; fluidMemoryMiB of the profile): it does not run. Counts it in
   LIBERA_STATISTICS_FLUID_DROPS; libera_spawnable_host_point_set_message has the text, once. depth: 0 for a Fluid 2D. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_left_out(
    LiberaSpawnableHostHandle host, uint32_t width, uint32_t height, uint32_t depth, uint64_t cap);
/* The mesh that the engine gives for a model has no material in this slot, and the effect gives none: the engine draws the slot with a plain look
   of its own, and never refuses the effect. libera_spawnable_host_point_set_message has the text. mesh: its identity in the effect, UTF-8. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_model_without_material(
    LiberaSpawnableHostHandle host, const char* mesh, uint32_t slot);
/* A fluid of this effect waited for room on the graphics card, or lost time there (libera_fluid2d_pace, libera_fluid3d_pace): libera_spawnable_host_point_set_message
   has the text, once. depth: 0 for a Fluid 2D. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_held_back(
    LiberaSpawnableHostHandle host, uint32_t width, uint32_t height, uint32_t depth);

/* The limit registry. Strings are static (valid for the life of the library). */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_limit_count(void);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_limit_info(
    uint32_t index, const char** outId, uint32_t* outLimitClass, const char** outTitle, const char** outValue);
/* A counter's id, kind (drop, truncation, skip), the limit id that causes it ("" when none) and whether the engine
   counts it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_statistics_counter_info(
    uint32_t counter, const char** outId, const char** outKind, const char** outLimit, uint8_t* outEngine);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_STATISTICS_H */
