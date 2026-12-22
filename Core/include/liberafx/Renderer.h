#ifndef LIBERAFX_RENDERER_H
#define LIBERAFX_RENDERER_H

/* LIBERA FX C interface: Drawing: the Render Graph, draw descriptions, sprites, ribbons (also along topology), metaballs, procedural models, views, LOD. */

#include "liberafx/Base.h"
#include "liberafx/Particles.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

struct LiberaProceduralModelVertex; /* Renderer.h */
typedef struct LiberaCpuParticleMaterialValues { float standard[4], color[4], custom[16]; } LiberaCpuParticleMaterialValues;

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
/* #168 the draw order of count evaluated particles (liberafx/engine/Particles/LbParticleSort.h): mode 0 none, 1 view depth, 2 distance,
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
   float bits, 2 zero) and then 512 cell ranks, 528 uint32 in all (liberafx/engine/Particles/LbParticleSort.h GpuParticleSortPlan). */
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

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaAtlasFrame {
    uint32_t frameIndex;
    float u, v, width, height;
} LiberaAtlasFrame;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaSpriteVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
} LiberaSpriteVertex;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_atlas(
    double frame, uint32_t columns, uint32_t rows, LiberaAtlasFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_rect(
    uint32_t frameIndex, float u, float v, float width, float height, LiberaAtlasFrame* outFrame);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_sample_sprite_sequence(
    double frameInput, double elapsedSeconds, double fps, const double* durationFrames,
    uint32_t frameCount, uint32_t startFrame, uint32_t endFrame, uint32_t loop,
    uint32_t playing, uint32_t* outFrameIndex);
/* Top-left-origin UVs; four vertices in TL, TR, BR, BL order. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_make_sprite_quad(
    const LiberaAtlasFrame* frame, float width, float height, LiberaSpriteVertex outVertices[4]);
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

typedef struct LiberaRenderDescription* LiberaRenderDescriptionHandle;

enum {
    LIBERA_DRAW_SPRITE = 0, LIBERA_DRAW_MODEL = 1, LIBERA_DRAW_METABALL = 2, LIBERA_DRAW_RIBBON = 3,
    LIBERA_DRAW_DEBUG_TEXT = 4, LIBERA_DRAW_DEBUG_MODEL = 5, LIBERA_DRAW_DECAL = 6
};
enum { LIBERA_DRAW_TARGET_FRAMEBUFFER = 0, LIBERA_DRAW_TARGET_RENDER_TEXTURE = 1 };
enum { LIBERA_DRAW_SLOT_BLEND_SLOT = 0, LIBERA_DRAW_SLOT_BLEND_ADD = 1, LIBERA_DRAW_SLOT_BLEND_MAX = 2,
    LIBERA_DRAW_SLOT_BLEND_ALPHA = 3, LIBERA_DRAW_SLOT_BLEND_MULTIPLY = 4 };
enum { LIBERA_DRAW_BOUNDS_AUTO = 0, LIBERA_DRAW_BOUNDS_FIXED = 1, LIBERA_DRAW_BOUNDS_CAMERA = 2 };
/* Which optional parts a draw has (LiberaDrawInfo.flags). */
enum {
    LIBERA_DRAW_HAS_DRAW_MATRIX = 1u << 0,
    LIBERA_DRAW_HAS_SPRITE_ANIMATION = 1u << 1,
    LIBERA_DRAW_HAS_PROCEDURAL_TEXTURE = 1u << 2,
    LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL = 1u << 3,
    LIBERA_DRAW_HAS_PROCEDURAL_MODEL = 1u << 4,
    LIBERA_DRAW_FRAME_BLEND = 1u << 5,
    LIBERA_DRAW_MODEL_BILLBOARD = 1u << 6,
    LIBERA_DRAW_HAS_RENDER_GRAPH = 1u << 7
};
/* Strings of a draw (libera_render_description_draw_string). */
enum {
    LIBERA_DRAW_STRING_MATERIAL = 0,    /* sprite material, ribbon asset, debug model asset */
    LIBERA_DRAW_STRING_TARGET_SLOT = 1, /* render-texture slot name */
    LIBERA_DRAW_STRING_TEXT = 2,        /* debug text */
    LIBERA_DRAW_STRING_MODEL_ASSET = 3, /* the model a Model renderer draws */
    /* #151 2b CPU sprites (liberafx/Renderer.h): why the sprite has no GPU program, and why its Auto
       bounds cannot come from the CPU positions (empty when they can). */
    LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK = 4,
    LIBERA_DRAW_STRING_BOUNDS_FALLBACK = 5,
    /* #300 sprite, model, decal: why each effect keeps its own material, so its draws do not merge (empty when shared). */
    LIBERA_DRAW_STRING_UNMERGED = 6
};
/* Lists of a draw. The MODEL_* lists are the model's after the Material pin merge. */
enum {
    LIBERA_DRAW_LIST_MATERIALS = 0, LIBERA_DRAW_LIST_TEXTURES = 1, LIBERA_DRAW_LIST_INPUTS = 2,
    LIBERA_DRAW_LIST_MODEL_MATERIALS = 3, LIBERA_DRAW_LIST_MODEL_TEXTURES = 4, LIBERA_DRAW_LIST_MODEL_INPUTS = 5,
    LIBERA_DRAW_LIST_SPRITE_ANIMATION = 6, /* doubles */
    LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS = 7, /* int32 */
    LIBERA_DRAW_LIST_RIBBON_POINTS = 8, /* LiberaRibbonPoint */
    LIBERA_DRAW_LIST_RIBBON_PROGRAM = 9, /* uint8: a Custom topology rule's LFTP bytes */
    /* #151 2b a CPU sprite's GPU program (liberafx/Renderer.h): the Render-stage packet (uint8) and the
       CPU values it reads (LiberaCpuSpriteGpuInput). */
    LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET = 10,
    LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS = 11,
    /* #300 sprite, model: the material parameters of every instance (LiberaMaterialParameterBlock), contiguous in channels.
       draw_list_string part 0: a block's full name, empty when nothing names it. */
    LIBERA_DRAW_LIST_MATERIAL_PARAMETERS = 12
};

/* #300 four channels of every instance from `channel` (docs/design/shared-materials.md): the Render Graph's output row at
   offset, or value when offset is -1 or the row is not finite. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaMaterialParameterBlock {
    uint32_t channel;
    int32_t offset;
    float value[4];
} LiberaMaterialParameterBlock;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaRenderDescriptionInfo {
    uint32_t structSize;
    uint32_t drawCount;
    uint32_t sortGroupCount;
    int32_t sortGroupGlobalOrder[16];
} LiberaRenderDescriptionInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawInfo {
    uint32_t structSize;
    uint32_t kind;  /* LIBERA_DRAW_* */
    uint8_t nodeId[16];
    uint32_t flags; /* LIBERA_DRAW_HAS_* */
    /* Target */
    uint32_t targetKind, slotBlend, sortGroup;
    int32_t globalOrder;
    uint32_t order;
    /* Bounds */
    uint32_t boundsMode, reserved0;
    double boundsPadding, boundsCenter[3], boundsExtent[3];
    /* Appearance */
    uint32_t spriteAnimationVersion, spriteAnimationPartCount;
    int32_t renderSlots[6]; /* Render Graph output offsets for the kind (see LbDrawDescription.h) */
    double drawScale;
    double textSize;
    float metaballIsoLevel, metaballVoxelSize;
    uint32_t metaballMaxGridResolution;
    uint32_t sortMode; /* #168 Sprite / Model: LiberaParticleSortMode (0 none, 1 view depth, 2 distance, 3 oldest first, 4 youngest first) */
    uint8_t drawMatrixRows[4][16];
    uint8_t proceduralTexture[16], proceduralMaterial[16], proceduralModel[16];
    double decalMaxAngle; /* #171 Decal: surfaces tilted further (degrees) from the box's Y Axis get no decal; 180 = all */
    /* #219 Sprite with the built-in default material: soft particle distance, camera fade start and length (metres;
       0 distance / length = that fade off). */
    double softDistance, cameraFadeStart, cameraFadeLength;
    /* #226 Sprite / Model: the sort method (0 exact, 1 cells, 2 buckets) and its resolution (cells per axis 2..8,
       buckets 16..512; 0 for exact). */
    uint32_t sortMethod, sortResolution;
    /* #285 why the draw depends on the camera that draws it (LIBERA_VIEW_DEPENDENT_* bits); 0 = evaluate once per step
       and share between cameras, else evaluate once per camera that draws it (docs/design/camera-views.md). */
    uint32_t viewDependent, reserved1;
} LiberaDrawInfo;

enum {
    LIBERA_VIEW_DEPENDENT_VIEW_ROWS = 1,
    LIBERA_VIEW_DEPENDENT_PROJECTION = 2,
    LIBERA_VIEW_DEPENDENT_SORT = 4,
    LIBERA_VIEW_DEPENDENT_RIBBON_FACING = 8
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawInput {
    uint32_t structSize;
    uint32_t width, sourceComponent;
    uint32_t hasSource, hasParameter, parameterVector;
    uint8_t source[16];
    double defaults[4];
    int32_t parameterSlot, parameterAssociation, parameterIndex, reserved;
} LiberaDrawInput;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaDrawResource {
    uint32_t structSize;
    int32_t slot, association, index; /* materials: slot only */
} LiberaDrawResource;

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

/* Reads a render configuration. includePreview keeps preview-only debug draws. On failure *outDescription is 0 and,
   when message is given, the reason (UTF-8, NUL-terminated, truncated to capacity) is written there. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_describe(
    const uint8_t* json, uint64_t byteCount, uint32_t includePreview, LiberaRenderDescriptionHandle* outDescription,
    char* message, uint64_t messageCapacity);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_render_description_destroy(LiberaRenderDescriptionHandle description);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_info(
    LiberaRenderDescriptionHandle description, LiberaRenderDescriptionInfo* info);
/* The scope's Render View name ("Game" unless the scope names another). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_render_view(
    LiberaRenderDescriptionHandle description, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_string(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t which, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);
/* The Render Graph as LFRG bytes (libera_render_graph_create takes them); 0 bytes when the draw has none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_render_graph(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);
/* The number of entries in a LIBERA_DRAW_LIST_* list. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_list_count(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t* outCount);
/* LIBERA_DRAW_LIST_*INPUTS entries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_input(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t index, LiberaDrawInput* input);
/* LIBERA_DRAW_LIST_*MATERIALS / *TEXTURES entries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_resource(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t index, LiberaDrawResource* resource);
/* The names and paths of list entries: an input's id (part 0) or its material parameter name (part 1); a material's
   path (part 0); a texture's name (part 0) or path (part 1). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_list_string(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t index, uint32_t part,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* Numeric lists: LIBERA_DRAW_LIST_SPRITE_ANIMATION (double), MATERIAL_CUSTOM_SLOTS (int32), RIBBON_POINTS
   (LiberaRibbonPoint), RIBBON_PROGRAM (uint8), CPU_SPRITE_GPU_PACKET (uint8), CPU_SPRITE_GPU_INPUTS
   (LiberaCpuSpriteGpuInput), MATERIAL_PARAMETERS (LiberaMaterialParameterBlock). capacity counts elements; *outCount is the list length. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_values(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, void* destination, uint64_t capacity,
    uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_ribbon(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawRibbon* ribbon);

/* #146/#185 quality and LOD of draws (docs/design/quality-lod.md, liberafx/engine/Renderer/LbDrawLevels.h). The scope's LOD bands at a
   tier (increasing metres; band i covers [bands[i-1], bands[i]), band 0 from 0) and the hysteresis fraction. Query with
   destination NULL / capacity 0 for the count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_bands(
    LiberaRenderDescriptionHandle description, uint32_t tier, double* destination, uint64_t capacity, uint64_t* outCount,
    double* outHysteresis);
/* #146: the project's default tier (0..4) baked into the drawLevels: the tier to choose bands with while the game
   provides none (2 = High when the project keeps the built-in default, and without drawLevels). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_default_tier(
    LiberaRenderDescriptionHandle description, uint32_t* outTier);
/* The number of quality / LOD entries of the description's drawLevels (0 = everything draws everywhere). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_count(
    LiberaRenderDescriptionHandle description, uint32_t* outCount);
/* A draw's levels entry (its target's "levels"; LIBERA_LOD_NO_LEVELS = draws everywhere). GPU renderer bindings carry
   the same "levels" in their target, read by the adapter. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_levels_entry(
    LiberaRenderDescriptionHandle description, uint32_t index, int32_t* outEntry);
/* Whether a draw with this levels entry draws at tier 0..4 and band (LIBERA_LOD_BEYOND_BANDS past the last band), and
   whether it is limited at that tier at all (0 = draws at every distance, so no per-view work is needed). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level(
    LiberaRenderDescriptionHandle description, int32_t entry, uint32_t tier, int32_t band, uint8_t* outEnabled,
    uint8_t* outLimited);
enum { LIBERA_LOD_NO_LEVELS = -1, LIBERA_LOD_BEYOND_BANDS = -1, LIBERA_LOD_NO_PREVIOUS_BAND = -2 };
/* The band of a distance with hysteresis: previous = the view's band last frame (LIBERA_LOD_NO_PREVIOUS_BAND for a new
   view). Engines keep previous per (instance, view). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lod_band_for(const double* bands, uint32_t count,
    double distance, int32_t previous, double hysteresis, int32_t* outBand);

/* #249 LOD transition window (docs/design/quality-lod.md §8.2). One (instance, view)'s band and window; a new view starts
   with band = fromBand = LIBERA_LOD_NO_PREVIOUS_BAND (the first step takes the band without hysteresis or window). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLodViewState {
    int32_t band;
    int32_t fromBand;
    double elapsed; /* seconds since the band changed; 1e30 while no window runs */
} LiberaLodViewState;
/* The scope's window in seconds (0 = instant; 0.5 without drawLevels). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_transition(
    LiberaRenderDescriptionHandle description, double* outSeconds);
/* Steps a view's state by deltaSeconds: the band with hysteresis, and a window from the band it left (a change back
   inside the window reverses it). *outBand (may be NULL) = the new band. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lod_view_step(const double* bands, uint32_t count,
    double distance, double hysteresis, double deltaSeconds, double window, LiberaLodViewState* state, int32_t* outBand);
/* What a draw with this entry does in that view: *outDrawn (on in the band, or going out inside the window) and
   outFade = fade (1 = fully shown), progress 0..1, direction (+1 in, -1 out, 0), 0 — the values
   the engine gives the draw's material (quality-lod.md §8.2.9). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_transition(
    LiberaRenderDescriptionHandle description, int32_t entry, uint32_t tier, const LiberaLodViewState* state,
    double window, uint8_t* outDrawn, double outFade[4]);
/* #249 per-view LOD Fade: groups the views that draw one draw by the LOD Fade they see (fades = count × (fade,
   progress, direction), in view order). outVariants[count] = each view's group; outValues = up to
   LIBERA_LOD_MAX_FADE_VARIANTS × 3 group values; *outCount = groups (0 for no views). Each group needs a submission
   of its own; they share the render data. */
#define LIBERA_LOD_MAX_FADE_VARIANTS 4u
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lod_fade_group(const double* fades, uint32_t count,
    uint32_t* outVariants, double* outValues, uint32_t* outCount);

enum LiberaProceduralShape {
    LIBERA_SHAPE_RIBBON, LIBERA_SHAPE_SLASH, LIBERA_SHAPE_SPIRAL, LIBERA_SHAPE_WAVE,
    LIBERA_SHAPE_RING, LIBERA_SHAPE_ARC, LIBERA_SHAPE_DISK, LIBERA_SHAPE_TORUS,
    LIBERA_SHAPE_CYLINDER, LIBERA_SHAPE_CONE, LIBERA_SHAPE_FLARE, LIBERA_SHAPE_SPHERE,
    LIBERA_SHAPE_HEMISPHERE, LIBERA_SHAPE_CAPSULE, LIBERA_SHAPE_PLANE, LIBERA_SHAPE_BOX,
    LIBERA_SHAPE_CROSS, LIBERA_SHAPE_SPIKE, LIBERA_SHAPE_LEAF, LIBERA_SHAPE_SWIRL,
    LIBERA_SHAPE_FLAME_RING, LIBERA_SHAPE_DOUBLE_HELIX, LIBERA_SHAPE_COIL, LIBERA_SHAPE_KNOT,
    LIBERA_SHAPE_COUNT
};

enum LiberaProceduralModifierKind {
    LIBERA_MOD_TWIST, LIBERA_MOD_BEND, LIBERA_MOD_TAPER, LIBERA_MOD_WAVE,
    LIBERA_MOD_SWIRL, LIBERA_MOD_NOISE, LIBERA_MOD_ROUND, LIBERA_MOD_INFLATE,
    LIBERA_MOD_TRANSFORM, LIBERA_MOD_MIRROR, LIBERA_MOD_ARRAY, LIBERA_MOD_SUBDIVIDE,
    LIBERA_MOD_SOLIDIFY, LIBERA_MOD_COUNT
};

enum LiberaProceduralPivot {
    LIBERA_PIVOT_CENTER, LIBERA_PIVOT_BASE, LIBERA_PIVOT_TIP, LIBERA_PIVOT_ORIGIN,
    LIBERA_PIVOT_CUSTOM, LIBERA_PIVOT_START, LIBERA_PIVOT_END, LIBERA_PIVOT_VERTEX
};

enum {
    LIBERA_PROCEDURAL_VERSION = 1,
    LIBERA_PROCEDURAL_MAX_MODIFIERS = 16,
    LIBERA_PROCEDURAL_MAX_VERTICES = 65536,
    LIBERA_PROCEDURAL_MAX_TRIANGLES = 131072,
    LIBERA_PROCEDURAL_MAX_ANIMATED_VERTICES = 16384,
    LIBERA_PROCEDURAL_MAX_ANIMATED_TRIANGLES = 32768,
    LIBERA_PROCEDURAL_MAX_COPIES = 64,
    LIBERA_PROCEDURAL_MAX_SUBDIVISION = 3,
    LIBERA_PROCEDURAL_MAX_WORK_BYTES = 32 * 1024 * 1024,
    LIBERA_PROCEDURAL_CAPPED = 1,
    LIBERA_PROCEDURAL_TANGENTS = 2,
    LIBERA_PROCEDURAL_ANIMATED = 4,
    LIBERA_PROCEDURAL_ANIMATED_BASE = 8,
    LIBERA_MOD_ENABLED = 1,
    LIBERA_MOD_CUSTOM_PIVOT = 2,
    LIBERA_MOD_RADIAL_ARRAY = 4,
    LIBERA_MOD_MIRROR_KEEP_ORIGINAL = 8,
    LIBERA_MOD_ANIMATED = 16,
    LIBERA_PROCEDURAL_CHANGED_VERTICES = 1,
    LIBERA_PROCEDURAL_CHANGED_INDICES = 2,
    LIBERA_PROCEDURAL_CHANGED_BOUNDS = 4,
    LIBERA_PROCEDURAL_CHANGED_PIVOT = 8
};
/* Canonical local coordinates are Y-up. Angles in recipes are degrees.
   Shape, segment counts, flags and a modifier's kind and count are fixed when
   a plan is created. ANIMATED_BASE and a modifier's ANIMATED mark the numbers
   that may change while playing (liberafx/engine/Procedural/LbGeometryPlan.h). */
typedef struct LiberaProceduralModelDescriptor {
    uint32_t version, shape, segmentsU, segmentsV;
    float size[3];
    float innerRadius, sweepDegrees, turns, tubeRadius;
    uint32_t pivotMode, flags;
    float pivot[3];
    uint32_t maxVertices, maxTriangles, pivotVertex, reserved;
} LiberaProceduralModelDescriptor;

/* values[0..11] are kind-specific, values[12..14] are the optional local
   modifier pivot, and values[15] is reserved (zero). axis: 0=X, 1=Y, 2=Z.
   count is the fixed copy/subdivision/octave count. seed is an exact UInt32.
   Twist/Bend: angle. Taper: end scale. Wave: amplitude/frequency/phase/speed.
   Swirl: angle/radius. Noise: amplitude/frequency/phase/speed/roughness.
   Round: blend/radius. Inflate: distance.
   Transform/Array: translation.xyz, rotation.xyz, scale.xyz.
   Solidify: thickness/offset. Disabled modifiers retain their authored order. */
typedef struct LiberaProceduralModelModifier {
    uint32_t kind, axis, flags, count;
    uint32_t seed, reserved0, reserved1, reserved2;
    float values[16];
} LiberaProceduralModelModifier;

typedef struct LiberaProceduralModelVertex {
    float position[3], normal[3], tangent[4], uv[2], uv2[2], color[4];
} LiberaProceduralModelVertex;

/* The arrays belong to the instance and are valid until its next evaluate or
   release: copy them before giving them to asynchronous engine work. Positions
   are in source coordinates; apply -pivot exactly once, in the draw transform. */
typedef struct LiberaProceduralModelView {
    const LiberaProceduralModelVertex* vertices;
    const uint32_t* indices;
    uint32_t vertexCount, indexCount;
    uint64_t definitionId, vertexRevision, indexRevision;
    float boundsMin[3], boundsMax[3], pivot[3];
} LiberaProceduralModelView;

/* #192: a model from its LFGP packet (docs/design/geometry-plan.md), for hosts without C++. C++ code uses
   liberafx/engine/Procedural/LbGeometryPlan.h. One thread at a time. */
typedef struct LiberaGeometryPlanInstance LiberaGeometryPlanInstance;
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_create(
    const uint8_t* packet, uint32_t size, LiberaGeometryPlanInstance** instance);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_evaluate(
    LiberaGeometryPlanInstance* instance, double time, uint32_t* changed);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_view(
    const LiberaGeometryPlanInstance* instance, LiberaProceduralModelView* view);
LIBERA_PROCEDURAL_API void LIBERA_INTEROP_CALL libera_geometry_plan_release(LiberaGeometryPlanInstance* instance);

enum LiberaProceduralPixelKind {
    LIBERA_PIXEL_UV, LIBERA_PIXEL_CONSTANT, LIBERA_PIXEL_TIME, LIBERA_PIXEL_TRANSFORM_UV,
    LIBERA_PIXEL_LINEAR, LIBERA_PIXEL_RADIAL, LIBERA_PIXEL_RING, LIBERA_PIXEL_STRIPES,
    LIBERA_PIXEL_CHECKER, LIBERA_PIXEL_VALUE_NOISE, LIBERA_PIXEL_GRADIENT_NOISE,
    LIBERA_PIXEL_CELLULAR, LIBERA_PIXEL_CELL_EDGES, LIBERA_PIXEL_FRACTAL,
    LIBERA_PIXEL_RIDGED, LIBERA_PIXEL_CURL, LIBERA_PIXEL_WARP_UV, LIBERA_PIXEL_ADD,
    LIBERA_PIXEL_MULTIPLY, LIBERA_PIXEL_SUBTRACT, LIBERA_PIXEL_MIN, LIBERA_PIXEL_MAX,
    LIBERA_PIXEL_LERP, LIBERA_PIXEL_POWER, LIBERA_PIXEL_SATURATE, LIBERA_PIXEL_INVERT,
    LIBERA_PIXEL_SMOOTHSTEP, LIBERA_PIXEL_COLOR_RAMP, LIBERA_PIXEL_CHANNEL,
    LIBERA_PIXEL_ALPHA_MASK, LIBERA_PIXEL_TEXTURE_SAMPLE, LIBERA_PIXEL_OUTPUT,
    LIBERA_PIXEL_NORMAL_MAP,
    LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE, LIBERA_PIXEL_PARTICLE_AGE,
    LIBERA_PIXEL_PARTICLE_LIFE, LIBERA_PIXEL_PARTICLE_SEED, LIBERA_PIXEL_PARTICLE_COLOR,
    LIBERA_PIXEL_PARTICLE_PARAM, LIBERA_PIXEL_FLIPBOOK_UV,
    LIBERA_PIXEL_COMPOSE_VECTOR2, LIBERA_PIXEL_COMPOSE_VECTOR3, LIBERA_PIXEL_COMPOSE_VECTOR4,
    /* The sprite renderer's flipbook (docs/design/sprite-materials.md), material only. SPRITE_FLIPBOOK samples
       texture slot values[0] at the current cell of input A's UV, crossfaded with the next cell by the blend;
       SPRITE_FLIPBOOK_UV gives one cell's UV (values[0]: 0 current, 1 next); SPRITE_TIME gives values[0]:
       0 phase, 1 frame position, 2 frame count, 3 blend. Without sprite data (the CPU reference, models) a
       cell is the whole texture and the values are zero. */
    LIBERA_PIXEL_SPRITE_FLIPBOOK, LIBERA_PIXEL_SPRITE_FLIPBOOK_UV, LIBERA_PIXEL_SPRITE_TIME,
    /* 46: a Procedural Material's RGBA output mapping (post-process.md section 1.4), generated by the compiler as
       the program's last operation: per channel c, values[c] is the source register (-1: constant), values[4 + c]
       its component (0..3) and values[8 + c] the constant. inputA and inputB are 0. */
    LIBERA_PIXEL_OUTPUT_CHANNELS,
    /* 47: builtin:distortion-ring's shock-wave ring offset (Shader SDK module Distortion) at inputA's UV:
       xy = the offset in the quad's UV directions times values[2] (strength), for a ring at values[0] (radius,
       0..2 of the quad's half size) with half width values[1] (> 0); zw = 0. */
    LIBERA_PIXEL_DISTORTION_RING,
    /* 48-49: the scene around a material pixel (docs/design/soft-particles.md), material only, scalar results.
       DEPTH_FADE (soft particle) is saturate(d / values[0]), d = how far the scene's depth lies behind the pixel
       along the view axis in metres, values[0] the fade distance (0 < values[0] <= 100). CAMERA_FADE is
       saturate((c - values[0]) / values[1]), c = the pixel's distance from the camera in metres, values[0] where
       the fade starts (0..10000), values[1] its length (0 < values[1] <= 10000). Where the scene depth or the camera
       is unknown (the CPU reference, texture bakes, render-target passes, an engine without a depth texture) the
       distance counts as far and the result is 1. */
    LIBERA_PIXEL_DEPTH_FADE, LIBERA_PIXEL_CAMERA_FADE,
    // The draw's LOD transition in the view it is drawn in (quality-lod.md 8.2.9): fade, progress, direction, 0.
    LIBERA_PIXEL_LOD_FADE,
    LIBERA_PIXEL_KIND_COUNT
};

enum {
    LIBERA_PIXEL_VERSION = 1,
    LIBERA_PIXEL_MAX_OPERATIONS = 32,
    LIBERA_PIXEL_MAX_OCTAVES = 8,
    LIBERA_PIXEL_MAX_TEXTURES = 4,
    LIBERA_PIXEL_MAX_RESOLUTION = 1024,
    LIBERA_PIXEL_DOMAIN_TEXTURE = 0,
    LIBERA_PIXEL_DOMAIN_MATERIAL = 1
};
/* A/B are zero (the incoming UV register) or one-based earlier op registers.
   Bounded opcodes select trusted shader behavior, never delivered shader text.
   values are three Float4 vectors, shared by HLSL, GLSL and the CPU oracle.
   ComposeVector3/4 use values[0/1] for Z/W's earlier source registers; each
   selected source contributes its X component. Unused output components are zero. */
typedef struct LiberaProceduralPixelOperation {
    uint32_t kind, inputA, inputB, seed;
    float values[12];
} LiberaProceduralPixelOperation;

typedef struct LiberaProceduralPixelProgram {
    uint32_t version, operationCount, outputRegister, domain;
} LiberaProceduralPixelProgram;

/* Shared render ABI: standard = normalized age, age, life, normalized seed.
   Named attributes occupy four Float4 blocks; absent particle data is zero. */
typedef struct LiberaParticleMaterialValues {
    float standard[4];
    float color[4];
    float custom[16];
} LiberaParticleMaterialValues;

/* CPU sampling is a numerical reference/explicit preview path, not normal
   animated texture playback. Animated Texture2D evaluation belongs on GPU.
   Material-only sample ops use a caller-supplied image sampler. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaProceduralPixelSampleTexture)(
    void* context, uint32_t slot, float u, float v, float rgba[4]);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    uint32_t* usesTime);

/* #341: the particle values a pixel program reads besides the colour, counted as a GPU ribbon's value rows
   (Core/Shared/Shaders/GpuShared/RibbonMaterialValues.lsl): 0 none, 1 standard, 2 Custom as well. */
LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_particle_rows(
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, float rgba[4]);

LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, const LiberaParticleMaterialValues* particle, float rgba[4]);
LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle_custom(
    const LiberaProceduralPixelProgram* program,
    const LiberaProceduralPixelOperation* operations, uint32_t operationCount,
    float u, float v, double time, LiberaProceduralPixelSampleTexture sampleTexture,
    void* context, const LiberaParticleMaterialValues* particle, const float* extraCustom, uint32_t extraCount, float rgba[4]);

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

/* The scope an adapter reads: kind 0 the root (container and instance ignored), 1 a child instance. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaAdapterScope {
    uint32_t kind, reserved;
    uint8_t container[16];
    uint64_t instance;
} LiberaAdapterScope;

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
   for a ribbon no view draws; 1 (the default) builds again. */
#define LIBERA_RIBBON_MAX_FURTHER_VIEWS 15u
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_view(LiberaRibbonAdapterHandle adapter,
    uint32_t slot, const LiberaRibbonCamera* camera, const LiberaSpriteVertex** outVertices, const uint32_t** outIndices,
    LiberaRibbonCounts* outCounts);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_build_mesh(LiberaRibbonAdapterHandle adapter,
    uint8_t build);

/* #341 (docs/design/ribbon-materials.md): what the ribbon's Procedural Material reads of the particles it joins.
   set_particle_values 1: the next updates (and build_view) also give the particle values, and then every quad has four
   vertices of its own (A left, A right, B left, B right). Without effect on a ribbon whose material reads none, so a host
   that draws Procedural Materials in the strip's pixels always sets it. 0 is the default.
   particle_values: slot LIBERA_RIBBON_OWN_STRIP the last update's, else that of build_view. rowCount LiberaParticle-
   MaterialValues (standard[4] normalized age, age, life, random; color[4]; custom[16]) and, per row, extraCount further
   custom floats; vertexRows two floats per vertex: the row its segment starts at and the place along the segment, 0 to 1
   (the segment ends at the next row). rowCount 0 when there are none. */
#define LIBERA_RIBBON_OWN_STRIP 0xFFFFFFFFu
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRibbonParticleValues {
    uint32_t structSize, rowCount, extraCount, vertexCount;
    const LiberaParticleMaterialValues* values;
    const float* extra;
    const float* vertexRows;
} LiberaRibbonParticleValues;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_particle_values(
    LiberaRibbonAdapterHandle adapter, uint8_t enabled);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_particle_values(
    LiberaRibbonAdapterHandle adapter, uint32_t slot, LiberaRibbonParticleValues* outValues);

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

/* ---- Procedural resources (Procedural Model, Texture and Material nodes) ---- */

typedef struct LiberaProceduralAdapter* LiberaProceduralAdapterHandle;

enum { LIBERA_PROCEDURAL_KIND_MODEL = 0, LIBERA_PROCEDURAL_KIND_TEXTURE = 1, LIBERA_PROCEDURAL_KIND_MATERIAL = 2 };
/* Opaque and masked materials write depth and belong to the opaque scene; opaque ignores opacity. */
enum { LIBERA_PROCEDURAL_BLEND_ALPHA = 0, LIBERA_PROCEDURAL_BLEND_ADDITIVE = 1, LIBERA_PROCEDURAL_BLEND_OPAQUE = 2,
    LIBERA_PROCEDURAL_BLEND_MASKED = 3 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProceduralResource {
    uint32_t structSize;
    uint32_t kind;                 /* LIBERA_PROCEDURAL_KIND_* */
    uint8_t nodeId[16];
    uint32_t resolution, blend;    /* texture and material resolution; material blend: LIBERA_PROCEDURAL_BLEND_* */
    uint32_t doubleSided;
    float emission;
    uint32_t textureMask;          /* material texture slots in use */
    uint32_t inputCount;
    uint8_t textureProducers[4][16]; /* the Procedural Texture resource feeding each material slot */
    uint32_t constant;             /* 1: its output never changes (no connected input, no animation, constant
                                      textures): it has an identity and needs one update only */
    float cutoff;                  /* a masked material draws a pixel where its opacity is this or more */
    uint64_t retainedBytes;        /* what the evaluated model or the output texture keeps; a configuration's
                                      resources keep at most 64 MiB together */
} LiberaProceduralResource;

/* The procedural resources of a render configuration, in order (Core reads and checks them in libera_render_describe:
   docs/design/custom-engine-core.md). Draws name them by node id (LiberaDrawInfo proceduralModel / proceduralTexture /
   proceduralMaterial); compare nodeId to find one. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_count(
    LiberaRenderDescriptionHandle description, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralResource* outResource);
/* A constant resource's identity: equal bytes mean equal output, so engines may share one GPU result between effects.
   A material's identity includes its textures'. Empty (count 0) when the resource reads a connected input. Usual copy
   rule: destination NULL / capacity 0 queries the byte count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_identity(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_create(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralAdapterHandle* outAdapter);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_procedural_adapter_destroy(LiberaProceduralAdapterHandle adapter);
/* Reads the resource's inputs from the host's scope; *outDirty is 1 when the output changed (always on the first
   update): re-upload the model or re-render the texture then. host 0 / scope NULL: inputs keep their defaults. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_update(
    LiberaProceduralAdapterHandle adapter, LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time,
    uint32_t* outDirty);
/* Model resources: the evaluated mesh. A model that reads a Point Set is empty (0 vertices,
   LIBERA_OK) until the host's scope has its points; then an update says dirty once and the mesh has its size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_model(
    LiberaProceduralAdapterHandle adapter, LiberaProceduralModelView* outView);
/* Why a model is not drawn, as UTF-8 text without a terminator for the engine's log: its Point Set has no points yet, or
   too many, or it is no spline. Each text is given once; *outByteCount is 0 when there is none. Usual copy rule: capacity 0 queries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_message(
    LiberaProceduralAdapterHandle adapter, char* destination, uint64_t capacity, uint64_t* outByteCount);
/* Texture and material resources: the pixel program and its operations with this update's values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(
    LiberaProceduralAdapterHandle adapter, const LiberaProceduralPixelProgram** outProgram,
    const LiberaProceduralPixelOperation** outOperations, uint32_t* outOperationCount);

/* Words of one packed GPU particle (Core asserts that it is the record of gpu/LbGpuLayout.generated.h). */
#define LIBERA_CPU_SPRITE_GPU_PARTICLE_WORDS 20u

enum { LIBERA_CPU_SPRITE_GPU_INPUT_SEED = 0, LIBERA_CPU_SPRITE_GPU_INPUT_ID = 1, LIBERA_CPU_SPRITE_GPU_INPUT_NORMALIZED_AGE = 2,
    LIBERA_CPU_SPRITE_GPU_INPUT_ORIENTATION = 3, LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM = 4 };
/* How the Render Graph's Position output follows the particle (none: the scene-wide box unless Fixed). */
enum { LIBERA_CPU_SPRITE_GPU_POSITION_NONE = 0, LIBERA_CPU_SPRITE_GPU_POSITION_PARTICLE = 1,
    LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE = 2 };
/* What the Size output is: unknown, the particle size times the Draw scale, or sizeConstant. */
enum { LIBERA_CPU_SPRITE_GPU_SIZE_NONE = 0, LIBERA_CPU_SPRITE_GPU_SIZE_PARTICLE = 1, LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT = 2 };

/* One CustomData word range the program reads (LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS). */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaCpuSpriteGpuInput {
    uint32_t source; /* LIBERA_CPU_SPRITE_GPU_INPUT_* */
    uint32_t index;  /* Particle Custom slot (custom only) */
    uint32_t offset; /* first word within the particle's customStride words */
    uint32_t width;  /* 4 for orientation, else 1 */
} LiberaCpuSpriteGpuInput;

/* A draw's GPU program; hasProgram 0 when the sprite stays on the CPU path (LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawCpuSpriteGpu {
    uint32_t structSize;
    uint32_t hasProgram;
    uint32_t stride, instructions, registers; /* the Render-stage packet's output stride, instructions and registers */
    int32_t slots[6];                         /* sprite output offsets: position, right, up, size, color */
    uint32_t customStride, inputCount;
    uint32_t positionSource, sizeSource;      /* LIBERA_CPU_SPRITE_GPU_POSITION_*, LIBERA_CPU_SPRITE_GPU_SIZE_* */
    double sizeConstant[2];
} LiberaDrawCpuSpriteGpu;

/* A box (positions through instance rows); valid 0 when no position was finite. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuSpriteGpuBox {
    double min[3];
    double max[3];
    uint32_t valid, reserved;
} LiberaCpuSpriteGpuBox;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_cpu_sprite_gpu(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawCpuSpriteGpu* info);

/* Packs count particles: particleWords gets LIBERA_CPU_SPRITE_GPU_PARTICLE_WORDS words each, customWords customStride
   floats each (may be null when customStride is 0), filled from inputs. custom holds the Particle Custom values,
   customSlots doubles each. randoms (may be null) replaces each particle's instance random (a Procedural Material
   sprite's material value standard[3]). LIBERA_INVALID_ARGUMENT when an input reads a slot past customSlots. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_pack(const LiberaCpuSpriteGpuInput* inputs,
    uint32_t inputCount, uint32_t customStride, const LiberaRenderParticle* particles, uint64_t count, const double* custom,
    uint32_t customSlots, uint32_t* particleWords, float* customWords, const float* randoms);

/* The box of the particles' positions through rows (3 x 4, row-major, column vectors). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_position_box(const LiberaRenderParticle* particles,
    uint64_t count, const double rows[12], LiberaCpuSpriteGpuBox* outBox);

/* How far the drawn instances (16 floats each: rows 0-2, colour) reach past positions, each placing the mesh box
   meshCentre +- meshExtent; negative when none is drawn. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_reach(const float* instances, uint64_t count,
    const double meshCentre[3], const double meshExtent[3], const LiberaCpuSpriteGpuBox* positions, double* outReach);

/* The CPU estimate of a one-quad sprite's reach for a draw's sizeSource / sizeConstant (negative when unknown). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_size_reach(uint32_t sizeSource,
    const double sizeConstant[2], const LiberaRenderParticle* particles, uint64_t count, double sizeScale, double lengthScale,
    double* outReach);

typedef uint64_t LiberaDrawVisibilityHandle;

/* State per draw, as debuggers show it. */
enum {
    LIBERA_DRAW_VISIBILITY_DRAWN = 0,
    LIBERA_DRAW_VISIBILITY_UNSEEN = 1,  /* built although not seen (grace frames) */
    LIBERA_DRAW_VISIBILITY_SKIPPED = 2, /* "skipped (not visible)" */
    LIBERA_DRAW_VISIBILITY_OFF = 3      /* "off (quality/LOD)": no view draws it at this tier and band (#236) */
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawVisibilityCounters {
    uint64_t built;
    uint64_t skipped;
    uint32_t unseenFrames;
    uint32_t state;
} LiberaDrawVisibilityCounters;

LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_create(LiberaDrawVisibilityHandle* outTracker);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_release(LiberaDrawVisibilityHandle tracker);
/* seenLastFrame: 1 when any view rendered the draw last frame. *build = 1 when this frame's render data is needed. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_update(
    LiberaDrawVisibilityHandle tracker, uint64_t draw, uint8_t seenLastFrame, uint8_t* build);
/* #236 (docs/design/quality-lod.md §8.1.5): instead of update, when no view draws the draw this frame at its quality
   tier and LOD band. Nothing is built; counted as skipped with state OFF (whatever the debug switch says). */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_mark_off(
    LiberaDrawVisibilityHandle tracker, uint64_t draw);
/* Debug switch: 0 = always build (nothing is skipped), 1 = skip unseen draws (default). */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_set_enabled(
    LiberaDrawVisibilityHandle tracker, uint8_t enabled);
/* Counters of one draw (zeros when unknown). */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_counters(
    LiberaDrawVisibilityHandle tracker, uint64_t draw, LiberaDrawVisibilityCounters* counters);
/* Sums over every draw of the tracker; state = number of draws skipped in their last update. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_totals(
    LiberaDrawVisibilityHandle tracker, LiberaDrawVisibilityCounters* counters);
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_draw_visibility_forget(
    LiberaDrawVisibilityHandle tracker, uint64_t draw);

/* Draw placement (liberafx/engine/Renderer/LbDrawPlacement.h). Draws of one Sort Group stack by rank, 1 mm toward the viewer
   per rank (in host units: rank * 0.001 * unitsPerMetre). The bounds box of a draw in its instance's local space,
   with host's coordinate basis: mode / padding / center / extent as the draw description gives them (0 Auto: measured
   grown by padding; 1 Fixed: the box in owner's frame; 2 Camera: the box at camera with world axes). Boxes are
   {minX, minY, minZ, maxX, maxY, maxZ}. LIBERA_INVALID_ARGUMENT when instance is singular or the box not finite. */
enum { LIBERA_SORT_STACK_MICROMETRES = 1000 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_bounds_resolve(LiberaSpawnableHostHandle host,
    uint32_t mode, double padding, const double center[3], const double extent[3], const double owner[16],
    const double camera[3], const double instance[16], const double measured[6], double out[6]);

typedef struct LiberaParticleSpriteAnimation* LiberaParticleSpriteAnimationHandle;

/* One part at one particle age. uv / nextUv: the current and next cell (u, v, width, height, top-left origin); x, y,
   rotation, scaleX, scaleY: the part's transform; blend (0 unless frame blending), framePosition (index + fraction),
   frameCount and phase (0..1 through the timeline after looping): the material flipbook channels 4-15. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaParticleSpriteSample {
    uint32_t structSize;
    uint32_t cell;
    double uv[4];
    double x, y, rotation, scaleX, scaleY;
    double nextUv[4];
    double blend, framePosition, frameCount, phase;
} LiberaParticleSpriteSample;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaParticleSpriteAnimationInfo {
    uint32_t structSize;
    uint32_t partCount;
    uint32_t gpuCompatible; /* every frame and key time still increases at float precision */
    uint32_t reserved;
} LiberaParticleSpriteAnimationInfo;

/* INVALID_BINARY when the timeline breaks its rules (headers, frame order, cell rects, trailing data), NON_FINITE
   for a non-finite value. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_create(const double* values,
    uint64_t valueCount, uint32_t partCount, LiberaParticleSpriteAnimationHandle* outAnimation);
/* A sprite draw's timeline (LIBERA_DRAW_HAS_SPRITE_ANIMATION); INVALID_ARGUMENT when the draw has none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_from_draw(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaParticleSpriteAnimationHandle* outAnimation);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_particle_sprite_animation_destroy(
    LiberaParticleSpriteAnimationHandle animation);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_info(
    LiberaParticleSpriteAnimationHandle animation, LiberaParticleSpriteAnimationInfo* outInfo);
/* *outMatches 1 when every part was authored for a texture of this size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_texture_matches(
    LiberaParticleSpriteAnimationHandle animation, uint32_t width, uint32_t height, uint32_t* outMatches);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_sample(
    LiberaParticleSpriteAnimationHandle animation, uint32_t part, double age, uint32_t frameBlend,
    LiberaParticleSpriteSample* outSample);
/* The same for count particles: ages[i] -> samples[i] (samples[i].structSize is not read). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sprite_animation_sample_many(
    LiberaParticleSpriteAnimationHandle animation, uint32_t part, const double* ages, uint32_t count,
    uint32_t frameBlend, LiberaParticleSpriteSample* samples);

/* ---- Render Views ----
   A camera without a view list draws Game only; a camera with a list draws exactly the views it names. A scope draws
   into its Render View (libera_render_description_render_view; empty = Game). Names: 1 to 32 ASCII letters, digits
   or '_', case-sensitive. Strings are UTF-8 with an explicit length (not NUL-terminated). */

enum { LIBERA_RENDER_VIEW_MAXIMUM_NAME = 32 };
/* How camera-facing parts face a stereo pair: one evaluation at the pair's centre (default), or one per eye. */
enum { LIBERA_STEREO_FACING_CENTRE = 0, LIBERA_STEREO_FACING_EYE = 1 };

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_view_valid_name(const char* name, uint64_t length,
    uint32_t* outValid);
/* Whether a camera whose view list is cameraViews (names separated by ',', ';' or white space; invalid tokens are
   ignored) draws a scope whose Render View is scopeView (empty = Game). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_view_camera_draws(const char* scopeView,
    uint64_t scopeViewLength, const char* cameraViews, uint64_t cameraViewsLength, uint32_t* outDraws);
/* The shared centre of a stereo pair's two Render View matrices (row-major, column vectors; columns Right, Up,
   Forward, Position): average position, normalized summed forward, orthonormal up / right. INVALID_ARGUMENT for
   opposite forwards, NON_FINITE for non-finite input. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_view_stereo_centre(const double left[16],
    const double right[16], double out[16]);
/* Whether two views evaluate alike (every matrix and projection lane within tolerance): evaluate a view-dependent
   Render Graph once for both. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_view_same(const double a[16],
    const double aProjection[4], const double b[16], const double bProjection[4], double tolerance,
    uint32_t* outSame);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaCpuParticleMaterialValues) == 96 &&
    offsetof(LiberaCpuParticleMaterialValues, custom) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaAtlasFrame) == 20 &&
    LIBERA_INTEROP_ALIGNOF(LiberaAtlasFrame) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaAtlasFrame, frameIndex) == 0 &&
    offsetof(LiberaAtlasFrame, u) == 4 &&
    offsetof(LiberaAtlasFrame, v) == 8 &&
    offsetof(LiberaAtlasFrame, width) == 12 &&
    offsetof(LiberaAtlasFrame, height) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaSpriteVertex) == 36 &&
    LIBERA_INTEROP_ALIGNOF(LiberaSpriteVertex) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaSpriteVertex, x) == 0 &&
    offsetof(LiberaSpriteVertex, y) == 4 &&
    offsetof(LiberaSpriteVertex, z) == 8 &&
    offsetof(LiberaSpriteVertex, u) == 12 &&
    offsetof(LiberaSpriteVertex, v) == 16 &&
    offsetof(LiberaSpriteVertex, r) == 20 &&
    offsetof(LiberaSpriteVertex, g) == 24 &&
    offsetof(LiberaSpriteVertex, b) == 28 &&
    offsetof(LiberaSpriteVertex, a) == 32);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelDescriptor) == 80);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelModifier) == 96);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralModelVertex) == 72);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralPixelOperation) == 64);
LIBERA_INTEROP_ASSERT(sizeof(LiberaProceduralPixelProgram) == 16);
LIBERA_INTEROP_ASSERT(sizeof(LiberaParticleMaterialValues) == 96);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_H */
