#ifndef LIBERAFX_RIBBON_DRAW_H
#define LIBERAFX_RIBBON_DRAW_H

#include "liberafx/LbInterop.h"

#if !defined(LIBRA_RIBBON_API) && defined(LIBRA_RIBBON_STATIC)
#define LIBRA_RIBBON_API
#elif !defined(LIBRA_RIBBON_API)
#define LIBRA_RIBBON_API LIBRA_INTEROP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* All positions, widths, up and camera are in one caller-selected coordinate
   system. Width is the full width. Colors are linear, unpremultiplied RGBA. */
#pragma pack(push, 8)
typedef struct LibraRibbonPoint {
    float x, y, z, width;
    float r, g, b, a;
} LibraRibbonPoint;

typedef struct LibraRibbonOptions {
    uint32_t facing; /* 0: fixed up, 1: camera position */
    uint32_t uvMode; /* 0: stretch, 1: repeat */
    float upX, upY, upZ;
    float cameraX, cameraY, cameraZ;
    float repeatLength;
} LibraRibbonOptions;

typedef struct LibraRibbonCounts {
    uint32_t vertices, indices;
} LibraRibbonCounts;

typedef struct LibraRibbonTimedPoint {
    double time;
    LibraRibbonPoint point;
} LibraRibbonTimedPoint;

/* Zero-initialize or reset before first use and whenever an instance is reused.
   The caller owns both state and the storage passed to every update/copy. */
typedef struct LibraRibbonHistory {
    uint32_t count;
    uint32_t reserved;
    double lastTime;
} LibraRibbonHistory;
#pragma pack(pop)

enum { LIBRA_RIBBON_MAX_POINTS = 4096 };

/* Duplicate consecutive positions are collapsed. Fewer than two distinct
   positions is a successful empty draw. Counts are returned on insufficient
   work; vertex/index storage is never changed on any failure. No aliasing. */
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_generate(
    const LibraRibbonPoint* points, uint32_t pointCount,
    const LibraRibbonOptions* options, LibraSpriteVertex* vertices,
    uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LibraRibbonCounts* counts);

LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_generate_ribbon(
    const LibraRibbonPoint* points, uint32_t pointCount,
    const LibraRibbonOptions* options, uint32_t ribbonMode,
    LibraSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LibraRibbonCounts* counts);

LIBRA_RIBBON_API void LIBRA_INTEROP_CALL libra_ribbon_history_reset(
    LibraRibbonHistory* history);

/* maxAge is finite and > 0 seconds. Times are finite seconds. Older than
   maxAge is removed, full storage drops oldest, equal time replaces newest,
   backward time resets then inserts. Storage is contiguous oldest first. */
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_history_update(
    LibraRibbonHistory* history, LibraRibbonTimedPoint* storage,
    uint32_t capacity, double time, double maxAge, const LibraRibbonPoint* point);

LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_history_copy(
    const LibraRibbonHistory* history, const LibraRibbonTimedPoint* storage,
    uint32_t capacity, LibraRibbonPoint* points, uint32_t pointCapacity,
    uint32_t* count);

/* Ribbons of a particle topology (world-layers.md W3-2). The caller reads the
   live particles of one system each frame (for example with
   libra_spawnable_host_scoped_cpu_particle_read) and passes them in any order;
   ids are unique within a system and increase with spawn order.
     rule 0 Chain: one strip through the live particles in spawn order, split
       where consecutive particles are farther apart than maxSegment (0: never).
     rule 1 Trail: one strip per particle through its recent positions
       (trailPoints per particle, maxAge seconds). A particle that dies stops
       adding points and its trail shrinks until it is gone.
   Width is the particle size x, color the particle color; generate multiplies
   them by widthScale and tint. Along each strip (head 0 = newest particle or
   position, tail 1) width and alpha are multiplied by lerp(1, tailWidth, along)
   and lerp(1, tailAlpha, along). Trail adds a point only after the particle
   moved minDistance (the head follows it in between). subdivisions > 1 inserts
   Catmull-Rom points between neighbours.
     rule 2 Radial (W4): one strip per particle from center (tail) to the
       particle (head), for example lines from a Field's center to what it
       captured. Like chain, trailPoints, maxAge, maxSegment and minDistance are 0.
   A handle is used from one thread at a time. */
typedef struct LibraRibbonTopology* LibraRibbonTopologyHandle;
#pragma pack(push, 8)
typedef struct LibraRibbonTopologyDesc {
    uint32_t rule;          /* 0 chain, 1 trail */
    uint32_t trailPoints;   /* trail: 2..LIBRA_RIBBON_MAX_POINTS; chain: 0 */
    double maxAge;          /* trail: finite > 0 seconds; chain: 0 */
    float maxSegment;       /* chain: finite >= 0; trail: 0 */
    uint32_t maxParticles;  /* 1..65536: more live particles is an error */
    float tailWidth;        /* 0..1e6 width multiplier at the tail (1: constant) */
    float tailAlpha;        /* 0..1 alpha multiplier at the tail (1: constant) */
    float minDistance;      /* trail: 0..1e6; chain: 0 */
    uint32_t subdivisions;  /* 1..16 (1: straight segments) */
    float centerX, centerY, centerZ; /* radial: finite; others: 0 */
} LibraRibbonTopologyDesc;
#pragma pack(pop)
enum { LIBRA_RIBBON_TOPOLOGY_CHAIN = 0, LIBRA_RIBBON_TOPOLOGY_TRAIL = 1, LIBRA_RIBBON_TOPOLOGY_RADIAL = 2, LIBRA_RIBBON_TOPOLOGY_MAX_PARTICLES = 65536 };
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_topology_create(
    const LibraRibbonTopologyDesc* desc, LibraRibbonTopologyHandle* output);
LIBRA_RIBBON_API void LIBRA_INTEROP_CALL libra_ribbon_topology_destroy(LibraRibbonTopologyHandle topology);
/* Forget every trail (seek, reuse or a restarted system). */
LIBRA_RIBBON_API void LIBRA_INTEROP_CALL libra_ribbon_topology_reset(LibraRibbonTopologyHandle topology);
/* time is finite seconds; going back in time resets. On failure the state is unchanged. */
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_topology_update(
    LibraRibbonTopologyHandle topology, double time,
    const LibraCpuParticleSnapshot* particles, uint32_t count);
/* All strips of the last update in one buffer (indices refer to it). Counts are
   returned on insufficient work; storage is never changed on any failure. */
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_topology_generate(
    LibraRibbonTopologyHandle topology, const LibraRibbonOptions* options, uint32_t ribbonMode,
    float widthScale, const float tint[4], LibraSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LibraRibbonCounts* counts);
#ifdef __cplusplus
}
#endif
#endif
