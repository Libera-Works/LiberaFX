#ifndef LIBERAFX_TOPOLOGY_COMPUTE_H
#define LIBERAFX_TOPOLOGY_COMPUTE_H

/* #88 Topology backend (docs/design/topology-backend.md): a CPU particle topology (libera_ribbon_topology_*) built by
   the GPU topology kernels (Runtime/Shared/Shaders/GpuTopology/GpuTopology.lsl) instead of the CPU.

   Core prepares a frame (the particle records, the kernels' constants and the dispatch list); the engine runs it and
   reads the points back; Core turns the readback into the same strips libera_ribbon_topology_update builds. The
   choice is the host option LiberaSpawnableHostOptions::topologyBackend. GPU particles are not affected: their
   topology always runs on the GPU. */

#include "liberafx/LbRibbonDraw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* LiberaSpawnableHostOptions::topologyBackend. Parent (the default): CPU particles build their topology on the CPU,
   GPU particles on the GPU. ComputeOnly: CPU particles build theirs with the compute kernels too. */
enum { LIBERA_TOPOLOGY_BACKEND_PARENT = 0, LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY = 1 };

/* Why a ComputeOnly topology ran on the CPU (the result is the same; see the design doc). */
enum {
    LIBERA_TOPOLOGY_FALLBACK_NONE = 0,
    LIBERA_TOPOLOGY_FALLBACK_NO_COMPUTE = 1,          /* the engine set no executor (no compute available) */
    LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE = 2, /* Custom Topology */
    LIBERA_TOPOLOGY_FALLBACK_TOO_MANY_PARTICLES = 3,  /* neighbour rule over LIBERA_TOPOLOGY_COMPUTE_MAX_NEIGHBOUR_PARTICLES */
    LIBERA_TOPOLOGY_FALLBACK_TRAIL_TOO_LARGE = 4,     /* maxParticles x trailPoints over LIBERA_TOPOLOGY_COMPUTE_MAX_TRAIL_POINTS */
    LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL = 5,    /* more drawn Trail particles than slots, or 2^24 updates */
    LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED = 6,      /* the executor failed or its readback was malformed */
    LIBERA_TOPOLOGY_FALLBACK_PARTICLE_VALUES = 7      /* a Trail whose material reads particle values (#341) */
};

enum {
    LIBERA_TOPOLOGY_COMPUTE_MAX_NEIGHBOUR_PARTICLES = 8192,
    LIBERA_TOPOLOGY_COMPUTE_MAX_TRAIL_POINTS = 1 << 20,
    /* The kernels of gpu-topology, in dispatch-list order of use. */
    LIBERA_TOPOLOGY_KERNEL_TRAIL = 0, LIBERA_TOPOLOGY_KERNEL_NEIGHBORS = 1, LIBERA_TOPOLOGY_KERNEL_SEED = 2,
    LIBERA_TOPOLOGY_KERNEL_RELAX = 3, LIBERA_TOPOLOGY_KERNEL_BUILD = 4,
    LIBERA_TOPOLOGY_COMPUTE_THREADS = 64, /* threads per group of every kernel */
    LIBERA_TOPOLOGY_COMPUTE_VERSION = 1   /* the gpu-topology module layout this header describes */
};

/* The shader's LiberaParticle; the C copy of gpu/LbGpuLayout.generated.h (Core asserts that they are the same). */
typedef struct LiberaTopologyComputeParticle {
    float positionAge[4];
    float velocityLifetime[4];
    float color[4];
    float sizeRotation[4];
    uint32_t seedAlive[4];
} LiberaTopologyComputeParticle;

/* gpu-topology's constants, in the shader's order (128 bytes, Godot's push constant block). */
typedef struct LiberaTopologyComputeConstants {
    uint32_t capacity, rule, trailPoints, pointCapacity, segmentCapacity, subdivisions, planes, uvMode, reset;
    float time, maxAge, minDistance, maxSegment, tailWidth, tailAlpha, widthScale;
    float uv[4], tint[4], center[4], neighbors[4];
} LiberaTopologyComputeConstants;

/* Run `kernel` `repeat` times, each over ceil(constants.capacity / 64) groups (at least one), with constants.rule
   replaced by `rule`. */
typedef struct LiberaTopologyComputeDispatch {
    uint32_t kernel, rule, repeat, reserved;
} LiberaTopologyComputeDispatch;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaTopologyComputeFrame {
    uint32_t structSize, version;            /* version: LIBERA_TOPOLOGY_COMPUTE_VERSION */
    LiberaTopologyComputeConstants constants;
    float pointRows[12];                     /* the PointRows buffer: 3 float4 */
    const LiberaTopologyComputeParticle* particles; /* particleCount records: upload to Particles */
    uint32_t particleCount;                  /* constants.capacity (0: nothing to dispatch) */
    uint32_t historyCount;                   /* History float4s */
    uint32_t metaCount;                      /* Meta uint4s */
    uint32_t pointCount;                     /* Points float4s (3 per point) */
    uint32_t segmentCount;                   /* Segments uints */
    uint32_t counterCount;                   /* Counters uints: zero them before the first dispatch */
    uint32_t keepState;                      /* 1: keep History and Meta from this topology's previous frame */
    uint32_t dispatchCount;
    const LiberaTopologyComputeDispatch* dispatches;
} LiberaTopologyComputeFrame;

/* What the engine read back after the dispatches: Counters (at least the first one) and the first counters[0] * 3
   float4s of Points (pointFloats = 4 floats each). Owned by the engine; read during the complete call only. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaTopologyComputeReadback {
    uint32_t structSize, counterCount;
    const uint32_t* counters;
    const float* points;
    uint64_t pointFloats;
} LiberaTopologyComputeReadback;

/* An engine's compute executor (one per topology: it keeps that topology's buffers). Runs the frame synchronously on
   the calling thread and fills the readback; LIBERA_OK or an error (the topology then falls back to the CPU). */
typedef LiberaResult (LIBERA_INTEROP_CALL* LiberaTopologyComputeRun)(void* user, const LiberaTopologyComputeFrame* frame,
    LiberaTopologyComputeReadback* readback);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaTopologyComputeExecutor {
    uint32_t structSize, reserved;
    LiberaTopologyComputeRun run;
    void* user;
} LiberaTopologyComputeExecutor;

/* A fallback reason's name for logs ("NoCompute", ...); "Unknown" for other values. */
LIBERA_RIBBON_API const char* LIBERA_INTEROP_CALL libera_topology_fallback_name(uint32_t fallback);

/* Prepares this update for the compute kernels: the same arguments as libera_ribbon_topology_update. On LIBERA_OK
   either *outFrame is the frame to run (borrowed until the next call on the topology) and *outFallback is NONE, or
   *outFrame is NULL and *outFallback says why: call libera_ribbon_topology_update instead. Errors are those of
   libera_ribbon_topology_update. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_compute_prepare(
    LiberaRibbonTopologyHandle topology, double time, const LiberaCpuParticleSnapshot* particles, uint32_t count,
    const LiberaTopologyComputeFrame** outFrame, uint32_t* outFallback);
/* Builds the strips from the readback of the prepared frame (as libera_ribbon_topology_update would have).
   LIBERA_INVALID_ARGUMENT for a malformed readback, LIBERA_NOT_READY without a prepared frame; on failure the strips
   are empty and the caller should abandon. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_compute_complete(
    LiberaRibbonTopologyHandle topology, const LiberaTopologyComputeReadback* readback);
/* The executor failed: stop using compute until libera_ribbon_topology_reset (prepare then reports COMPUTE_FAILED).
   Trails restart on the CPU. */
LIBERA_RIBBON_API void LIBERA_INTEROP_CALL libera_ribbon_topology_compute_abandon(LiberaRibbonTopologyHandle topology);

#ifdef __cplusplus
}
#endif

#endif
