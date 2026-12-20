#ifndef LIBERAFX_RIBBON_DRAW_H
#define LIBERAFX_RIBBON_DRAW_H

#include "liberafx/LbInterop.h"

#if !defined(LIBERA_RIBBON_API) && defined(LIBERA_RIBBON_STATIC)
#define LIBERA_RIBBON_API
#elif !defined(LIBERA_RIBBON_API)
#define LIBERA_RIBBON_API LIBERA_INTEROP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* All positions, widths, up and camera are in one caller-selected coordinate
   system. Width is the full width. Colors are linear, unpremultiplied RGBA. */
#pragma pack(push, 8)
typedef struct LiberaRibbonPoint {
    float x, y, z, width;
    float r, g, b, a;
} LiberaRibbonPoint;

/* U along a strip (#89, LbRibbonUv.h): uvMode 0 Stretch (0..1 over the length),
   1 Tile (distance / repeatLength), 2 3-Slice Length (head and tail of
   headLength / tailLength world units), 3 3-Slice Ratio (head and tail of
   headRatio / tailRatio of the length). 3-Slice maps the head to U 0..headU,
   the tail to 1 - tailU..1 and stretches the body between them. 4 Tile (World)
   (#149): (uvOrigin + distance) / repeatLength, where uvOrigin is the length the
   source has already trimmed off the strip's first point, so the texture stays
   pinned where it was laid down instead of sliding as old points drop. */
typedef struct LiberaRibbonOptions {
    /* 0: fixed up; 1: toward the camera position (camera = position); 2: along a camera direction (camera = the
       unit direction toward the viewer, -Forward: what 1 becomes under an orthographic camera, #124) */
    uint32_t facing;
    uint32_t uvMode; /* LIBERA_RIBBON_UV_* */
    float upX, upY, upZ;
    float cameraX, cameraY, cameraZ;
    float repeatLength;            /* Tile: > 0 */
    float headLength, tailLength;  /* 3-Slice Length: >= 0 */
    float headRatio, tailRatio;    /* 3-Slice Ratio: 0..1, sum <= 1 */
    float headU, tailU;            /* 3-Slice: 0..1, sum <= 1 */
    /* Tile (World): finite >= 0, the distance already trimmed off the strip's first point (callers keep it in
       [0, repeatLength)); the ribbon sources set it per strip, a description leaves it 0. Other modes ignore it. */
    float uvOrigin;
} LiberaRibbonOptions;

typedef struct LiberaRibbonCounts {
    uint32_t vertices, indices;
} LiberaRibbonCounts;

typedef struct LiberaRibbonTimedPoint {
    double time;
    LiberaRibbonPoint point;
} LiberaRibbonTimedPoint;

/* Zero-initialize or reset before first use and whenever an instance is reused.
   The caller owns both state and the storage passed to every update/copy. */
typedef struct LiberaRibbonHistory {
    uint32_t count;
    uint32_t flags;   /* LIBERA_RIBBON_HISTORY_HEAD: the newest point follows the source (Min Distance) */
    double lastTime;
    double emitted;   /* #149: the length trimmed off the tail since the history began (Tile (World) U origin) */
} LiberaRibbonHistory;

/* #149: how long a history trail is. A point is dropped by whichever limit it meets first. */
typedef struct LiberaRibbonHistoryLimits {
    double maxAge;      /* finite > 0 seconds */
    double maxLength;   /* finite >= 0 world units, 0 off: the tail is cut (interpolated) to this length */
    double minDistance; /* finite >= 0, 0 off: the newest point follows the source until it is this far from the
                           point before it, then stays and a new one follows */
} LiberaRibbonHistoryLimits;
#pragma pack(pop)

enum { LIBERA_RIBBON_MAX_POINTS = 4096 };
enum { LIBERA_RIBBON_UV_STRETCH = 0, LIBERA_RIBBON_UV_TILE = 1, LIBERA_RIBBON_UV_THREE_SLICE_LENGTH = 2,
    LIBERA_RIBBON_UV_THREE_SLICE_RATIO = 3, LIBERA_RIBBON_UV_TILE_WORLD = 4 };
enum { LIBERA_RIBBON_HISTORY_HEAD = 1 };
/* #186 strip flags. LIBERA_RIBBON_STRIP_CLOSED: the strip is a ring. Its last point joins its first with one more
   segment (a last point that repeats the first is that seam, not a segment of its own), the direction, side, width
   and color run on across the seam, and U runs over the full loop length (Stretch 0..1 over the loop; Tile repeats
   per loop length). A strip of fewer than three distinct points never closes and is drawn open. */
enum { LIBERA_RIBBON_STRIP_CLOSED = 1, LIBERA_RIBBON_STRIP_FLAGS = 1 };
/* #193, only among a topology's own flags (libera_ribbon_topology_strip_flags): a broken link cut this strip, so the
   renderer's Loop does not close it. */
enum { LIBERA_RIBBON_STRIP_TORN = 2 };

/* Duplicate consecutive positions are collapsed. Fewer than two distinct
   positions is a successful empty draw. Counts are returned on insufficient
   work; vertex/index storage is never changed on any failure. No aliasing. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate(
    const LiberaRibbonPoint* points, uint32_t pointCount,
    const LiberaRibbonOptions* options, LiberaSpriteVertex* vertices,
    uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LiberaRibbonCounts* counts);

LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_ribbon(
    const LiberaRibbonPoint* points, uint32_t pointCount,
    const LiberaRibbonOptions* options, uint32_t ribbonMode,
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts);

/* #127: libera_ribbon_generate_ribbon with a per-point normal (3 floats per point, may be null): a nonzero normal is
   the ribbon surface's normal there (the side is tangent x normal, which twists the ribbon); a zero normal uses
   options' facing. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_ribbon_normals(
    const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode,
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts);

/* #186: libera_ribbon_generate_ribbon_normals with strip flags (LIBERA_RIBBON_STRIP_*). A closed strip of n distinct
   points makes n segments: n + 1 vertex rings per plane, the last one at the first point's place with U at the loop
   length, and 6n indices per plane. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_strip(
    const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, uint32_t stripFlags,
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts);

/* #341: the point of each vertex ring libera_ribbon_generate_strip makes of these points, in order (one plane; a cross
   ribbon's second plane repeats them): points at the same place make one ring, a closed strip repeats its first point at
   the end. 0 rings when nothing is drawn; count is returned on insufficient work. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_strip_rings(
    const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, uint32_t* rings, uint32_t capacity,
    uint32_t* count);

/* #128: each point's direction along the strip, as the generator's frame uses it: from the previous to the next
   distinct point (one-sided at the ends), unit length; a point that repeats its predecessor takes that point's
   direction and a strip of one distinct point gets zero. tangents holds 3 floats per point. Ribbon hosts pass it
   to the Render Graph as Render Particle Tangent. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_tangents(
    const LiberaRibbonPoint* points, uint32_t pointCount, float* tangents);

/* #186: libera_ribbon_tangents with strip flags: on a closed strip the first and last points see each other. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_tangents_strip(
    const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, float* tangents);

LIBERA_RIBBON_API void LIBERA_INTEROP_CALL libera_ribbon_history_reset(
    LiberaRibbonHistory* history);

/* Times are finite seconds. Older than limits->maxAge is removed, full storage
   drops oldest, equal time replaces newest, backward time resets then inserts.
   With minDistance the newest point follows the source until it is that far
   from the point before it. With maxLength the oldest points are dropped and the
   oldest kept one moves along its segment (position, width and color
   interpolated; it keeps its time) so the strip is exactly maxLength long and its tail never pops.
   Every length dropped adds to history->emitted. Storage is contiguous oldest first. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_history_update(
    LiberaRibbonHistory* history, LiberaRibbonTimedPoint* storage,
    uint32_t capacity, double time, const LiberaRibbonHistoryLimits* limits, const LiberaRibbonPoint* point);

LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_history_copy(
    const LiberaRibbonHistory* history, const LiberaRibbonTimedPoint* storage,
    uint32_t capacity, LiberaRibbonPoint* points, uint32_t pointCapacity,
    uint32_t* count);

/* Ribbons of a particle topology (world-layers.md W3-2). The caller reads the
   live particles of one system each frame (for example with
   libera_spawnable_host_scoped_cpu_particle_read) and passes them in any order;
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
   Neighbour rules: particles closer than radius are neighbours, each keeping its
   maxNeighbors nearest (the union is symmetric).
     rule 3 Spatial: one two-point strip per neighbour pair (older particle at the tail).
     rule 4 Shortest Path: from the oldest live particle (the seed) along neighbour
       edges, metric 0 euclidean or 1 hops, up to maxDistance (0: unlimited); one
       strip per reached particle from its predecessor. Alpha is multiplied by the
       seed influence: falloff 0 none, 1 linear, 2 smooth (over maxDistance, or the
       farthest reached distance when unlimited).
     rule 5 Neighbor Propagation: particle colours spread along neighbour edges for
       passes (1..4): each pass mixes a colour toward the aggregate of its
       neighbours (aggregate 0 average, 1 max, 2 min, 3 sum; includeSelf adds the
       particle itself) by blendWeight. The neighbour pairs are drawn with the
       propagated colours.
     rule 6 Sequential: the chain in spawn order without breaks, coloured red ->
       green -> blue along the order (a diagnostic of the spawn sequence).
   Other rules keep radius, maxNeighbors and the neighbour settings 0.
   filterLength (every rule, 0 off) drops segments longer than it: strips split there.
   A handle is used from one thread at a time. */
typedef struct LiberaRibbonTopology* LiberaRibbonTopologyHandle;
#pragma pack(push, 8)
typedef struct LiberaRibbonTopologyDesc {
    uint32_t rule;          /* 0 chain, 1 trail */
    uint32_t trailPoints;   /* trail: 2..LIBERA_RIBBON_MAX_POINTS; chain: 0 */
    double maxAge;          /* trail: finite > 0 seconds; chain: 0 */
    float maxSegment;       /* chain: finite >= 0; trail: 0 */
    uint32_t maxParticles;  /* 1..65536: more live particles is an error */
    float tailWidth;        /* 0..1e6 width multiplier at the tail (1: constant) */
    float tailAlpha;        /* 0..1 alpha multiplier at the tail (1: constant) */
    float minDistance;      /* trail: 0..1e6; chain: 0 */
    uint32_t subdivisions;  /* 1..16 (1: straight segments) */
    float centerX, centerY, centerZ; /* radial: finite; others: 0 */
    float radius;           /* neighbour rules: finite, 0 < radius <= 1e15 */
    uint32_t maxNeighbors;  /* neighbour rules: 1..64 */
    float maxDistance;      /* shortest path: finite >= 0 (0 unlimited) */
    uint32_t metric;        /* shortest path: 0 euclidean, 1 hops */
    uint32_t falloff;       /* shortest path: 0 none, 1 linear, 2 smooth */
    uint32_t aggregate;     /* propagation: 0 average, 1 max, 2 min, 3 sum */
    uint32_t passes;        /* propagation: 1..4 */
    float blendWeight;      /* propagation: 0..1 */
    uint32_t includeSelf;   /* propagation: 0 or 1 */
    float filterLength;     /* every rule: finite >= 0, 0 off */
    float maxLength;        /* trail: 0..1e15 world units, 0 off (#149, the tail is cut to it); others: 0 */
    uint32_t closed;        /* point order (#183): 0 or 1, every strip a ring (LIBERA_RIBBON_STRIP_CLOSED); others: 0 */
} LiberaRibbonTopologyDesc;
#pragma pack(pop)
enum { LIBERA_RIBBON_TOPOLOGY_CHAIN = 0, LIBERA_RIBBON_TOPOLOGY_TRAIL = 1, LIBERA_RIBBON_TOPOLOGY_RADIAL = 2,
    LIBERA_RIBBON_TOPOLOGY_SPATIAL = 3, LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH = 4, LIBERA_RIBBON_TOPOLOGY_PROPAGATION = 5,
    LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL = 6, LIBERA_RIBBON_TOPOLOGY_CUSTOM = 7, LIBERA_RIBBON_TOPOLOGY_POINT_ORDER = 8,
    LIBERA_RIBBON_TOPOLOGY_MAX_NEIGHBORS = 64, LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES = 65536 };
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_create(
    const LiberaRibbonTopologyDesc* desc, LiberaRibbonTopologyHandle* output);
LIBERA_RIBBON_API void LIBERA_INTEROP_CALL libera_ribbon_topology_destroy(LiberaRibbonTopologyHandle topology);
/* Custom rule (7): the editor's LFTP binary (a per-point rule graph). Required
   before the first update of a custom topology; invalid for the other rules. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_program(
    LiberaRibbonTopologyHandle topology, const void* bytes, uint32_t size);
/* #193: the links a Constraint broke (2 ids a link, any order), copied; the next updates end a strip where it would
   join such a pair and start a new one after it. Trail and Radial join no pairs. count 0 (or a reset) mends all. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_broken_links(
    LiberaRibbonTopologyHandle topology, const uint64_t* pairs, uint32_t count);
/* Forget every trail (seek, reuse or a restarted system). */
LIBERA_RIBBON_API void LIBERA_INTEROP_CALL libera_ribbon_topology_reset(LiberaRibbonTopologyHandle topology);
/* time is finite seconds; going back in time resets. On failure the state is unchanged. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_update(
    LiberaRibbonTopologyHandle topology, double time,
    const LiberaCpuParticleSnapshot* particles, uint32_t count);
/* #341 (docs/design/ribbon-materials.md): the particles' values for a material, stride floats (4 or more; 0: none)
   per particle of the next update's array, set again before every update that has any. A strip point Subdivisions or
   the length cut puts between two particles interpolates them; lane 3 (Particle Random) is the older one's. A Trail's
   points keep the values of the moment they were laid. Another stride starts the trails again. */
enum { LIBERA_RIBBON_TOPOLOGY_MAX_VALUE_FLOATS = 4096 };
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_values(
    LiberaRibbonTopologyHandle topology, const float* values, uint32_t count, uint32_t stride);
/* The last update's values, stride floats per point of libera_ribbon_topology_strips, in its order. floats is returned on
   insufficient work, and 0 when no values were set. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_point_values(
    LiberaRibbonTopologyHandle topology, float* values, uint32_t capacity, uint32_t* floats);
/* #103 Topology Points: the strips of the last update, borrowed until the next
   update, reset or destroy. Strip i is points[starts[i] .. starts[i + 1]) (the
   last one runs to pointCount). Width and color are the particle's, before the
   tail multipliers of generate. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_strips(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint** points, uint32_t* pointCount,
    const uint32_t** starts, uint32_t* stripCount);
/* #186: each strip's LIBERA_RIBBON_STRIP_* flags of the last update, borrowed like libera_ribbon_topology_strips:
   flags[i] belongs to strip i, stripCount matches that call's. A rule that makes rings (closed strips) sets
   LIBERA_RIBBON_STRIP_CLOSED there; a strip the Filter or the 4096-point limit splits is open. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_strip_flags(
    LiberaRibbonTopologyHandle topology, const uint32_t** flags, uint32_t* stripCount);
/* All strips of the last update in one buffer (indices refer to it). Counts are
   returned on insufficient work; storage is never changed on any failure. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonOptions* options, uint32_t ribbonMode,
    float widthScale, const float tint[4], LiberaSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LiberaRibbonCounts* counts);
/* #127: libera_ribbon_topology_generate from the caller's strip points (a Render Graph's outputs):
   pointCount equals the strips' point count (libera_ribbon_topology_strips), points null uses the topology's own;
   normals (3 floats per point, may be null) as in libera_ribbon_generate_ribbon_normals. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate_points(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, float widthScale, const float tint[4],
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LiberaRibbonCounts* counts);
/* #186: libera_ribbon_topology_generate_points where stripFlags (LIBERA_RIBBON_STRIP_*) apply to every strip on top
   of its own flags: the Ribbon renderer's Loop passes LIBERA_RIBBON_STRIP_CLOSED. */
LIBERA_RIBBON_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate_strips(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, uint32_t stripFlags, float widthScale, const float tint[4],
    LiberaSpriteVertex* vertices, uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LiberaRibbonCounts* counts);
#ifdef __cplusplus
}
#endif
#endif
