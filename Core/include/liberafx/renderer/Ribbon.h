#ifndef LIBERAFX_RENDERER_RIBBON_H
#define LIBERAFX_RENDERER_RIBBON_H

/* LIBERA FX C interface: Ribbons: strips, history, the ribbon adapter, and ribbons along topology with their compute fallback. */

#include "liberafx/Base.h"
#include "liberafx/Particles.h"
#include "liberafx/renderer/Draw.h"
#include "liberafx/renderer/Sprite.h"
#include "liberafx/renderer/Procedural.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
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

enum { LIBERA_RIBBON_MAX_POINTS = 4096 };
enum { LIBERA_RIBBON_UV_STRETCH = 0, LIBERA_RIBBON_UV_TILE = 1, LIBERA_RIBBON_UV_THREE_SLICE_LENGTH = 2,
    LIBERA_RIBBON_UV_THREE_SLICE_RATIO = 3, LIBERA_RIBBON_UV_TILE_WORLD = 4 };
/* #647: 1 where a strip shows its texture again in every repeat (Tile, Tile (World)): the host samples it with a U that
   wraps, whatever the texture says of its own edges. 0 otherwise. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_ribbon_uv_repeats(uint32_t uvMode);
enum { LIBERA_RIBBON_HISTORY_HEAD = 1 };
/* #186 strip flags. LIBERA_RIBBON_STRIP_CLOSED: the strip is a ring. Its last point joins its first with one more
   segment (a last point that repeats the first is that seam, not a segment of its own), the direction, side, width
   and color run on across the seam, and U runs over the full loop length (Stretch 0..1 over the loop; Tile repeats
   per loop length). A strip of fewer than three distinct points never closes and is drawn open. */
enum { LIBERA_RIBBON_STRIP_CLOSED = 1, LIBERA_RIBBON_STRIP_FLAGS = 1 };
/* #193, #451, only among a topology's own flags (libera_ribbon_topology_strip_flags): a broken link, filterLength or
   maxSegment cut this strip, so the renderer's Loop does not close it. */
enum { LIBERA_RIBBON_STRIP_TORN = 2 };

/* Duplicate consecutive positions are collapsed. Fewer than two distinct
   positions is a successful empty draw. Counts are returned on insufficient
   work; vertex/index storage is never changed on any failure. No aliasing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate(
    const LiberaRibbonPoint* points, uint32_t pointCount,
    const LiberaRibbonOptions* options, LiberaSpriteVertex vertices[],
    uint32_t vertexCapacity, uint32_t indices[], uint32_t indexCapacity,
    LiberaRibbonCounts* outCounts);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_ribbon(
    const LiberaRibbonPoint* points, uint32_t pointCount,
    const LiberaRibbonOptions* options, uint32_t ribbonMode,
    LiberaSpriteVertex vertices[], uint32_t vertexCapacity,
    uint32_t indices[], uint32_t indexCapacity, LiberaRibbonCounts* outCounts);

/* #127: libera_ribbon_generate_ribbon with a per-point normal (3 floats per point, may be null): a nonzero normal is
   the ribbon surface's normal there (the side is tangent x normal, which twists the ribbon); a zero normal uses
   options' facing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_ribbon_normals(
    const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode,
    LiberaSpriteVertex vertices[], uint32_t vertexCapacity,
    uint32_t indices[], uint32_t indexCapacity, LiberaRibbonCounts* outCounts);

/* #186: libera_ribbon_generate_ribbon_normals with strip flags (LIBERA_RIBBON_STRIP_*). A closed strip of n distinct
   points makes n segments: n + 1 vertex rings per plane, the last one at the first point's place with U at the loop
   length, and 6n indices per plane.
   #494: widthDirections (3 floats per point, may be null): where it is not zero, the two edges are the point -/+ its unit
   direction times half the width, slanted to the strip or not. It wins over the normal, keeps its sign, and a tight bend does
   not shorten it.
   #501 surfaceNormals (3 floats per vertex, vertexCapacity vertices; may be null): the way the strip's surface looks at the
   vertex, across the side and the tangent of its point, as a GPU ribbon's. Length 1. Between two points it turns evenly, so
   a bent strip shows no pieces. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_generate_strip(
    const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals, const float* widthDirections,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, uint32_t stripFlags,
    LiberaSpriteVertex vertices[], uint32_t vertexCapacity,
    uint32_t indices[], uint32_t indexCapacity, float surfaceNormals[], LiberaRibbonCounts* outCounts);

/* #341: the point of each vertex ring libera_ribbon_generate_strip makes of these points, in order (one plane; a cross
   ribbon's second plane repeats them): points at the same place make one ring, a closed strip repeats its first point at
   the end. 0 rings when nothing is drawn; count is returned on insufficient work. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_strip_rings(
    const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, uint32_t rings[], uint32_t capacity,
    uint32_t* outCount);

/* #128: each point's direction along the strip, as the generator's frame uses it: from the previous to the next
   distinct point (one-sided at the ends), unit length; a point that repeats its predecessor takes that point's
   direction and a strip of one distinct point gets zero. tangents holds 3 floats per point. Ribbon hosts pass it
   to the Render Graph as Render Particle Tangent. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_tangents(
    const LiberaRibbonPoint* points, uint32_t pointCount, float tangents[]);

/* #186: libera_ribbon_tangents with strip flags: on a closed strip the first and last points see each other. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_tangents_strip(
    const LiberaRibbonPoint* points, uint32_t pointCount, uint32_t stripFlags, float tangents[]);

LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_ribbon_history_reset(
    LiberaRibbonHistory* inOutHistory);

/* Times are finite seconds. Older than limits->maxAge is removed, full storage
   drops oldest, equal time replaces newest, backward time resets then inserts.
   With minDistance the newest point follows the source until it is that far
   from the point before it. With maxLength the oldest points are dropped and the
   oldest kept one moves along its segment (position, width and color
   interpolated; it keeps its time) so the strip is exactly maxLength long and its tail never pops.
   Every length dropped adds to inOutHistory->emitted. Storage is contiguous oldest first. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_history_update(
    LiberaRibbonHistory* inOutHistory, LiberaRibbonTimedPoint storage[],
    uint32_t capacity, double time, const LiberaRibbonHistoryLimits* limits, const LiberaRibbonPoint* point);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_history_copy(
    const LiberaRibbonHistory* history, const LiberaRibbonTimedPoint* storage,
    uint32_t capacity, LiberaRibbonPoint points[], uint32_t pointCapacity,
    uint32_t* outCount);

/* Ribbons of a particle topology (world-layers.md W3-2). The caller reads the
   live particles of one system each frame (for example with
   libera_spawnable_host_scoped_cpu_particle_read) and passes them in any order;
   ids are unique within a system and increase with spawn order.
     rule 0 Chain: one strip through the live particles in spawn order, split
       where consecutive particles are farther apart than maxSegment (0: never).
       With trailPoints n each n births are a line of their own; it is a ring
       with the renderer's Loop as soon as all n are there.
     rule 1 Trail: one strip per particle through its recent positions
       (trailPoints per particle, maxAge seconds). A particle that dies stops
       adding points and its trail shrinks until it is gone.
   Width is the particle size x, color the particle color; generate multiplies
   them by widthScale and tint. Along each strip (head 0 = newest particle or
   position, tail 1) width and alpha are multiplied by lerp(1, tailWidth, along)
   and lerp(1, tailAlpha, along). Trail adds a point only after the particle
   moved minDistance (the head follows it in between). subdivisions > 1 puts
   points between neighbours, along the curve (LIBERA_RIBBON_CURVE_*, #409).
     rule 2 Radial (W4): one strip per particle from center (tail) to the
       particle (head), for example lines from a Field's center to what it
       captured. Its trailPoints, maxAge, maxSegment and minDistance are 0.
   Neighbour rules: particles closer than radius are neighbours, each keeping its
   maxNeighbors nearest (the union is symmetric). Those nearer than minDistance, and those that joinGroup
   keeps apart, are no neighbours and take no place among the nearest (#524).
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
     rule 9 Surface Edges (#479): the particle whose id is k (they count from 1) sits on corner k mod n of a surface with n
       corners, where Point Set Sample puts it; every n births make a round. Two particles of one round are joined where an edge joins their corners
       (libera_ribbon_topology_set_surface). One two-point strip an edge, the lower corner at the tail. Its settings are
       tailWidth, tailAlpha, the pieces and filterLength.
   Other rules keep radius, maxNeighbors and the neighbour settings 0.
   filterLength (every rule, 0 off) drops segments longer than it: strips split there.
   A handle is used from one thread at a time. */
typedef struct LiberaRibbonTopology* LiberaRibbonTopologyHandle;
typedef struct LiberaRibbonTopologyDesc {
    uint32_t rule;          /* 0 chain, 1 trail */
    uint32_t trailPoints;   /* trail: 2..LIBERA_RIBBON_MAX_POINTS; chain: points of a line, 0 (one line) or 2..65536; others: 0 */
    double maxAge;          /* trail: finite > 0 seconds; chain: 0 */
    float maxSegment;       /* chain: finite >= 0; trail: 0 */
    uint32_t maxParticles;  /* 1..65536: more live particles is an error */
    float tailWidth;        /* 0..1e6 width multiplier at the tail (1: constant) */
    float tailAlpha;        /* 0..1 alpha multiplier at the tail (1: constant) */
    float minDistance;      /* trail and neighbour rules: 0..1e6; others: 0 */
    uint32_t subdivisions;  /* pieces per link: 1..64 (1: no added points) */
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
    uint32_t curve;         /* LIBERA_RIBBON_CURVE_*: where the points between two points lie; 0 with subdivisions 1 */
    uint32_t loop;          /* 0 or 1: the caller draws every strip with LIBERA_RIBBON_STRIP_CLOSED (the renderer's Loop), so
                               the added points round the join too. The strips' own flags do not change. */
    uint32_t joinGroup;     /* neighbour rules (#524): LIBERA_RIBBON_JOIN_*, with libera_ribbon_topology_set_groups; others: 0 */
} LiberaRibbonTopologyDesc;
/* #524: which particles may be neighbours: all, those of another group, or those of the same group. */
enum { LIBERA_RIBBON_JOIN_ALL = 0, LIBERA_RIBBON_JOIN_OTHER_GROUP = 1, LIBERA_RIBBON_JOIN_SAME_GROUP = 2 };
/* #409: goes through every point; passes near them (the ends of an open strip stay); keeps the straight links. */
enum { LIBERA_RIBBON_CURVE_CATMULL_ROM = 0, LIBERA_RIBBON_CURVE_B_SPLINE = 1, LIBERA_RIBBON_CURVE_LINEAR = 2,
    LIBERA_RIBBON_TOPOLOGY_MAX_SUBDIVISIONS = 64 };
enum { LIBERA_RIBBON_TOPOLOGY_CHAIN = 0, LIBERA_RIBBON_TOPOLOGY_TRAIL = 1, LIBERA_RIBBON_TOPOLOGY_RADIAL = 2,
    LIBERA_RIBBON_TOPOLOGY_SPATIAL = 3, LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH = 4, LIBERA_RIBBON_TOPOLOGY_PROPAGATION = 5,
    LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL = 6, LIBERA_RIBBON_TOPOLOGY_CUSTOM = 7, LIBERA_RIBBON_TOPOLOGY_POINT_ORDER = 8,
    LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES = 9,
    LIBERA_RIBBON_TOPOLOGY_MAX_NEIGHBORS = 64, LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES = 65536 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_create(
    const LiberaRibbonTopologyDesc* desc, LiberaRibbonTopologyHandle* outOutput);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_ribbon_topology_destroy(LiberaRibbonTopologyHandle topology);
/* Custom rule (7): the editor's LFTP binary (a per-point rule graph). Required
   before the first update of a custom topology; invalid for the other rules. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_program(
    LiberaRibbonTopologyHandle topology, const void* bytes, uint32_t size);
/* #193: the links a Constraint broke (2 ids a link, any order), copied; the next updates end a strip where it would
   join such a pair and start a new one after it. Trail and Radial join no pairs. count 0 (or a reset) mends all. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_broken_links(
    LiberaRibbonTopologyHandle topology, const uint64_t* pairs, uint32_t count);
/* Surface Edges (9): the edges of the surface, two corners each (the smaller first, both < points), any order, each once;
   copied, and kept through a reset. Until it is set, and with points 0, nothing is joined. own 1: the points are the
   surface's own (a Point Set's: the low word of an id is the corner + 1); own 0: particles, whose ids count births from 1. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_surface(
    LiberaRibbonTopologyHandle topology, const uint32_t* edges, uint32_t count, uint32_t points, uint32_t own);
/* Forget every trail (seek, reuse or a restarted system). */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_ribbon_topology_reset(LiberaRibbonTopologyHandle topology);
/* time is finite seconds; going back in time resets. On failure the state is unchanged. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_update(
    LiberaRibbonTopologyHandle topology, double time,
    const LiberaCpuParticleSnapshot* particles, uint32_t count);
/* #341 (docs/design/ribbon-materials.md): the particles' values for a material, stride floats (4 or more; 0: none)
   per particle of the next update's array, set again before every update that has any. A strip point Subdivisions or
   the length cut puts between two particles interpolates them; lane 3 (Particle Random) is the older one's. A Trail's
   points keep the values of the moment they were laid. Another stride starts the trails again. */
enum { LIBERA_RIBBON_TOPOLOGY_MAX_VALUE_FLOATS = 4096 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_values(
    LiberaRibbonTopologyHandle topology, const float* values, uint32_t count, uint32_t stride);
/* #524: the group of each particle of the next update's array, a finite number; set again before every update of a topology with a
   joinGroup. Two are of one group when the numbers are equal. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_groups(
    LiberaRibbonTopologyHandle topology, const float* groups, uint32_t count);
/* #98: whether the program of a custom rule (libera_ribbon_topology_set_program) reads the age or the life of its points. Such a
   topology needs set_timing, the age and life of each particle of the next update's array, again before every update. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_ribbon_topology_reads_timing(LiberaRibbonTopologyHandle topology);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_set_timing(
    LiberaRibbonTopologyHandle topology, const LiberaCpuParticleTiming* timing, uint32_t count);
/* The last update's values, stride floats per point of libera_ribbon_topology_strips, in its order. floats is returned on
   insufficient work, and 0 when no values were set. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_point_values(
    LiberaRibbonTopologyHandle topology, float values[], uint32_t capacity, uint32_t* outFloats);
/* #103 Topology Points: the strips of the last update, borrowed until the next
   update, reset or destroy. Strip i is outPoints[outStarts[i] .. outStarts[i + 1]) (the
   last one runs to outPointCount). Width and color are the particle's, before the
   tail multipliers of generate. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_strips(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint** outPoints, uint32_t* outPointCount,
    const uint32_t** outStarts, uint32_t* outStripCount);
/* #186: each strip's LIBERA_RIBBON_STRIP_* flags of the last update, borrowed like libera_ribbon_topology_strips:
   outFlags[i] belongs to strip i, outStripCount matches that call's. A rule that makes rings (closed strips) sets
   LIBERA_RIBBON_STRIP_CLOSED there; a strip the Filter or the 4096-point limit splits is open. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_strip_flags(
    LiberaRibbonTopologyHandle topology, const uint32_t** outFlags, uint32_t* outStripCount);
/* All strips of the last update in one buffer (indices refer to it). Counts are
   returned on insufficient work; storage is never changed on any failure. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonOptions* options, uint32_t ribbonMode,
    float widthScale, const float tint[4], LiberaSpriteVertex vertices[], uint32_t vertexCapacity,
    uint32_t indices[], uint32_t indexCapacity, LiberaRibbonCounts* outCounts);
/* #127: libera_ribbon_topology_generate from the caller's strip points (a Render Graph's outputs):
   pointCount equals the strips' point count (libera_ribbon_topology_strips), points null uses the topology's own;
   normals (3 floats per point, may be null) as in libera_ribbon_generate_ribbon_normals. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate_points(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, float widthScale, const float tint[4],
    LiberaSpriteVertex vertices[], uint32_t vertexCapacity, uint32_t indices[], uint32_t indexCapacity,
    LiberaRibbonCounts* outCounts);
/* #186: libera_ribbon_topology_generate_points where stripFlags (LIBERA_RIBBON_STRIP_*) apply to every strip on top
   of its own flags: the Ribbon renderer's Loop passes LIBERA_RIBBON_STRIP_CLOSED.
   widthDirections (#494) as in libera_ribbon_generate_strip. surfaceNormals (#501) too. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_generate_strips(
    LiberaRibbonTopologyHandle topology, const LiberaRibbonPoint* points, uint32_t pointCount, const float* normals,
    const float* widthDirections,
    const LiberaRibbonOptions* options, uint32_t ribbonMode, uint32_t stripFlags, float widthScale, const float tint[4],
    LiberaSpriteVertex vertices[], uint32_t vertexCapacity, uint32_t indices[], uint32_t indexCapacity,
    float surfaceNormals[], LiberaRibbonCounts* outCounts);

/* A ribbon's geometry settings (the definition the libera_ribbon_* calls take). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawRibbon {
    uint32_t structSize;
    uint32_t history, particles, crossRibbon, capacity, hasSourceDrawRows;
    int32_t field; /* Field index, kLbPointSetTopologySource + Point Set index, or -1 */
    uint32_t loop; /* #186: 1 closes every strip (LIBERA_RIBBON_STRIP_CLOSED) */
    double maxAge;
    uint8_t source[16];
    uint8_t sourceDrawRows[4][16];
    LiberaRibbonOptions options;
    LiberaRibbonTopologyDesc topology;
} LiberaDrawRibbon;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_ribbon(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawRibbon* outRibbon);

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
    LIBERA_TOPOLOGY_KERNEL_RELAX = 3, LIBERA_TOPOLOGY_KERNEL_COUNT = 4, LIBERA_TOPOLOGY_KERNEL_BUILD = 5,
    LIBERA_TOPOLOGY_COMPUTE_THREADS = 64, /* threads per group of every kernel */
    LIBERA_TOPOLOGY_COMPUTE_VERSION = 1   /* the gpu-topology module layout this header describes */
};

/* A GPU particle with the rows that a topology needs, constants.particleLayout (Core asserts that this is its record). A dead one has
   lifetime 0. */
typedef struct LiberaTopologyComputeParticle {
    float position[3], age;
    float lifetime;
    uint32_t seed;
    float size[2];
    float color[4];
} LiberaTopologyComputeParticle;

/* gpu-topology's constants, in the shader's order (128 bytes, Godot's push constant block). */
typedef struct LiberaTopologyComputeConstants {
    uint32_t capacity, rule, trailPoints, pointCapacity, segmentCapacity, planes, uvMode, reset;
    float time, maxAge, minDistance, maxSegment, tailWidth, tailAlpha, widthScale;
    uint32_t particleLayout; /* which rows a particle has; then the vectors start at a multiple of 16 bytes */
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
    const LiberaTopologyComputeParticle* particles; /* particleCount records: upload to Particles, and bind that buffer as Drawn too */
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
    LiberaTopologyComputeReadback* outReadback);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaTopologyComputeExecutor {
    uint32_t structSize, reserved;
    LiberaTopologyComputeRun run;
    void* user;
} LiberaTopologyComputeExecutor;

/* A fallback reason's name for logs ("NoCompute", ...); "Unknown" for other values. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_topology_fallback_name(uint32_t fallback);

/* Prepares this update for the compute kernels: the same arguments as libera_ribbon_topology_update. On LIBERA_OK
   either *outFrame is the frame to run (borrowed until the next call on the topology) and *outFallback is NONE, or
   *outFrame is NULL and *outFallback says why: call libera_ribbon_topology_update instead. Errors are those of
   libera_ribbon_topology_update. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_compute_prepare(
    LiberaRibbonTopologyHandle topology, double time, const LiberaCpuParticleSnapshot* particles, uint32_t count,
    const LiberaTopologyComputeFrame** outFrame, uint32_t* outFallback);
/* Builds the strips from the readback of the prepared frame (as libera_ribbon_topology_update would have).
   LIBERA_INVALID_ARGUMENT for a malformed readback, LIBERA_NOT_READY without a prepared frame; on failure the strips
   are empty and the caller should abandon. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_topology_compute_complete(
    LiberaRibbonTopologyHandle topology, const LiberaTopologyComputeReadback* readback);
/* The executor failed: stop using compute until libera_ribbon_topology_reset (prepare then reports COMPUTE_FAILED).
   Trails restart on the CPU. */
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_ribbon_topology_compute_abandon(LiberaRibbonTopologyHandle topology);

/* ---- Ribbon (a LIBERA_DRAW_RIBBON draw) ---- */

typedef struct LiberaRibbonAdapter* LiberaRibbonAdapterHandle;

/* The drawing camera in the ribbon's own space: position, back (unit direction toward the viewer, -Forward) and the
   effect-space RenderProjection (libera_render_projection_from_host; {0,0,0,0} is not valid). */
typedef struct LiberaRibbonCamera {
    uint32_t structSize, reserved;
    float position[3];
    float back[3];
    double projection[4];
} LiberaRibbonCamera;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_create(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaRibbonAdapterHandle* outAdapter);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_ribbon_adapter_destroy(LiberaRibbonAdapterHandle adapter);
/* Seek, reuse or a restarted system: forgets trail history and topology state. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_reset(LiberaRibbonAdapterHandle adapter);
/* Reads the ribbon's inputs (and its particle system or Field for particle / Field topologies) from the host's scope
   at the host's current state and rebuilds the strip. Quality follows the host's quality tier. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_update(LiberaRibbonAdapterHandle adapter,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time, const LiberaRibbonCamera* camera);
/* The strip built by the last update: counts.vertices vertices and counts.indices triangle indices. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_geometry(LiberaRibbonAdapterHandle adapter,
    const LiberaSpriteVertex** outVertices, const uint32_t** outIndices, LiberaRibbonCounts* outCounts);

/* #285 (docs/design/camera-views.md, "Per-view evaluation"): the last update's strip again for another camera: it faces
   that camera and its Render Graph reads it. Trail history and the topology do not move. Only a draw whose
   viewDependent is not 0 needs it, once per further camera that draws it. slot 0 .. LIBERA_RIBBON_MAX_FURTHER_VIEWS - 1,
   valid until that slot is built again, the adapter is updated or destroyed. INVALID_ARGUMENT when the last update
   built no strip.
   #254 set_build_mesh: 0 = the next updates keep Trail history and the topology running but build no strip (counts 0),
   for a ribbon no view draws; 1 (the default) builds again.
   #487 build_pending: the strip that the last update did not build, for a view that sees the ribbon after all, in the same
   frame and scope: the same as with 1. Read it with libera_ribbon_adapter_geometry. INVALID_ARGUMENT when the last update
   left nothing to build. */
#define LIBERA_RIBBON_MAX_FURTHER_VIEWS 15u
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_view(LiberaRibbonAdapterHandle adapter,
    uint32_t slot, const LiberaRibbonCamera* camera, const LiberaSpriteVertex** outVertices, const uint32_t** outIndices,
    LiberaRibbonCounts* outCounts);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_build_mesh(LiberaRibbonAdapterHandle adapter,
    uint8_t build);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_pending(LiberaRibbonAdapterHandle adapter,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaRibbonCamera* camera);

/* #341 (docs/design/ribbon-materials.md): what the ribbon's Procedural Material reads of the particles it joins.
   set_particle_values 1: the next updates (and build_view) also give the particle values, and then every quad has four
   vertices of its own (A left, A right, B left, B right). Without effect on a ribbon whose material reads none, so a host
   that draws Procedural Materials in the strip's pixels always sets it. 0 is the default.
   particle_values: slot LIBERA_RIBBON_OWN_STRIP the last update's, else that of build_view. rowCount LiberaParticle-
   MaterialValues (standard[4] normalized age, age, life, random; color[4]; custom[16]) and, per row, extraCount further
   custom floats; vertexRows two floats per vertex: the row its segment starts at and the place along the segment, 0 to 1
   (the segment ends at the next row). rowCount 0 when there are none. */
#define LIBERA_RIBBON_OWN_STRIP 0xFFFFFFFFu
typedef struct LiberaRibbonParticleValues {
    uint32_t structSize, rowCount, extraCount, vertexCount;
    const LiberaParticleMaterialValues* values;
    const float* extra;
    const float* vertexRows;
} LiberaRibbonParticleValues;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_particle_values(
    LiberaRibbonAdapterHandle adapter, uint8_t enabled);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_particle_values(
    LiberaRibbonAdapterHandle adapter, uint32_t slot, LiberaRibbonParticleValues* outValues);

/* #501: how the surface of the strip looks at each vertex, for a material that reads the normal (libera_ribbon_generate_strip).
   set_surface_normals 1: the next updates (and build_view) also give it; 0 is the default and costs nothing.
   surface_normals: 3 floats per vertex of the strip in slot (LIBERA_RIBBON_OWN_STRIP: the last update's). vertexCount 0 when
   there are none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_surface_normals(
    LiberaRibbonAdapterHandle adapter, uint8_t enabled);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_surface_normals(
    LiberaRibbonAdapterHandle adapter, uint32_t slot, const float** outNormals, uint32_t* outVertexCount);

/* #574 (docs/design/shared-plugin-code.md 2.8): the rest of the way to the engine's buffers, one rule for every engine.
   A frame: decide_strip, camera, update, strip_info, write_strip; for each further view build_view, strip_info, write_strip. */

/* The camera a strip is drawn for, as the engine has it, and where the ribbon's space stands in the engine's world. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRibbonHostCamera {
    uint32_t structSize;
    uint32_t present;         /* 0: there is no camera, position, forward and projection are not read */
    double axes[9];           /* the ribbon's X, Y and Z axis in the engine's world, with their scale */
    double origin[3];         /* it is subtracted from the camera's position in double, so both may be far from zero */
    double position[3];
    double forward[3];        /* the direction the camera looks along */
    double projection[4];     /* effect space, as in LiberaRibbonCamera */
} LiberaRibbonHostCamera;
/* INVALID_ARGUMENT: the ribbon faces the camera and its space has no volume. NON_FINITE: the camera or its projection. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_camera(LiberaRibbonAdapterHandle adapter,
    const LiberaRibbonHostCamera* camera, LiberaRibbonCamera* outCamera);

/* What the next update does with the strip; the Trail history and the topology go on in every case. off: no view draws the ribbon.
   camera: there is one. unseen: no view saw the last strip. Takes the place of set_build_mesh. */
#define LIBERA_RIBBON_STRIP_BUILD 0u     /* a new strip */
#define LIBERA_RIBBON_STRIP_KEEP_LAST 1u /* the engine leaves the last strip and its box, so that a view can find them again */
#define LIBERA_RIBBON_STRIP_NOTHING 2u   /* nothing is drawn */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_decide_strip(LiberaRibbonAdapterHandle adapter,
    uint8_t off, uint8_t camera, uint8_t unseen, uint32_t* outBuild);

/* slot: LIBERA_RIBBON_OWN_STRIP or that of build_view. */
typedef struct LiberaRibbonStripInfo {
    uint32_t structSize;
    uint32_t vertices, indices;
    uint32_t valueRows;       /* 0: the strip has no particle values (set_particle_values) */
    uint32_t valueRowTexels;  /* float4 of a row, the same for every slot */
} LiberaRibbonStripInfo;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_strip_info(LiberaRibbonAdapterHandle adapter,
    uint32_t slot, LiberaRibbonStripInfo* outInfo);

/* Where a strip goes. An offset is in bytes from the start of a vertex; LIBERA_RIBBON_NO_PART: the vertices do not have it. */
#define LIBERA_RIBBON_NO_PART 0xFFFFFFFFu
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRibbonStripTarget {
    uint32_t structSize;
    uint32_t vertexStride;    /* bytes */
    void* vertices;
    uint32_t position;        /* float3 */
    uint32_t normal, tangent; /* float3 of length 1, set_surface_normals 1; tangent = normal x (left to right) */
    uint32_t color;           /* float4, may be brighter than 1 */
    uint32_t uv;              /* float2 */
    uint32_t firstValueRow;   /* where the strip's value rows start in the engine's table */
    float* segments;          /* two floats a vertex, the row in the table and the place along the segment; may be NULL */
    float* valueRows;         /* info.valueRows * info.valueRowTexels float4: the standard values, the colour, Custom; may be NULL */
    uint32_t* indices;        /* may be NULL */
} LiberaRibbonStripTarget;
/* outBox: the smallest and the largest position (six floats). INVALID_BINARY: normals are wanted and the strip was built without them.
   NON_FINITE: a colour. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_write_strip(LiberaRibbonAdapterHandle adapter,
    uint32_t slot, const LiberaRibbonStripTarget* target, float outBox[6]);

/* Whether the ribbon's topology runs on the engine's compute executor in this host: 1 or 0. Then set_topology_compute before the first update. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_wants_topology_compute(
    LiberaRibbonAdapterHandle adapter, LiberaSpawnableHostHandle host, uint32_t* outWants);
/* Why a compute-only topology now runs on the CPU, once for each new reason; else LIBERA_TOPOLOGY_FALLBACK_NONE. For the engine's log. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_take_fallback(LiberaRibbonAdapterHandle adapter,
    uint32_t* outFallback);

/* The value of a wired input of a renderer, of any kind: width lanes from the source's lane `component`. outValues holds the defaults
   before; the lanes behind width stay. source: 16 bytes, or NULL: only checks the defaults. NON_FINITE: a float cannot hold a lane.
   INVALID_BINARY: the source is too narrow. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_input_read(LiberaSpawnableHostHandle host,
    const LiberaAdapterScope* scope, const uint8_t* source, uint32_t component, uint32_t width, double outValues[]);

/* #88 Topology backend (docs/design/topology-backend.md). A particle (or Field) topology follows the host's
   LiberaSpawnableHostOptions::topologyBackend. With ComputeOnly the adapter runs the topology through the engine's
   executor (set it once after create; NULL removes it). Without an executor, or when compute cannot give the same
   result, the CPU builds it and the status says why. Owner thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_topology_compute(
    LiberaRibbonAdapterHandle adapter, const LiberaTopologyComputeExecutor* executor);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaTopologyStatus {
    uint32_t structSize;
    uint32_t backend;       /* the host's LIBERA_TOPOLOGY_BACKEND_* as of the last update */
    uint32_t lastOnCompute; /* 1: the last update ran on the compute kernels */
    uint32_t fallback;      /* LIBERA_TOPOLOGY_FALLBACK_* of the last update (ComputeOnly only) */
    uint64_t computeUpdates, cpuUpdates;
} LiberaTopologyStatus;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_topology_status(
    LiberaRibbonAdapterHandle adapter, LiberaTopologyStatus* outStatus);
/* The host's topology backend (LiberaSpawnableHostOptions::topologyBackend). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_topology_backend(
    LiberaSpawnableHostHandle host, uint32_t* outBackend);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_RIBBON_H */
