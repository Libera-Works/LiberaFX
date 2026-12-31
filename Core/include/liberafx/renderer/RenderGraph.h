#ifndef LIBERAFX_RENDERER_RENDER_GRAPH_H
#define LIBERAFX_RENDERER_RENDER_GRAPH_H

/* LIBERA FX C interface: The Render Graph: per-particle draw values, and the draw order of particles. */

#include "liberafx/Base.h"
#include "liberafx/renderer/Draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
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
    double random;         /* the particle's own random value, 0 to 1: Render Particle Seed, and Random in a material */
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
    LiberaRenderGraphHandle graph, uint32_t* outStride, uint32_t* outOutputCount, uint32_t* outCustomSlotCount);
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
/* #368, #562: what Time and the ages read: the clocks of the drawn scope (libera_spawnable_host_scope_clock). 0 until set. Only a
   graph that reads one needs the call: reads_time gives 1 for it, else 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_reads_time(
    LiberaRenderGraphHandle graph, uint32_t* outReadsTime);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_clock(
    LiberaRenderGraphHandle graph, const LiberaScopeClock* clock);
/* custom holds customStride doubles per particle (customStride >= customSlotCount;
   NULL when 0); out holds count * stride doubles. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_graph_evaluate(
    LiberaRenderGraphHandle graph, const LiberaRenderParticle* particles, uint64_t count,
    const double* custom, uint64_t customStride, double out[]);
/* #168 the draw order of count evaluated particles (liberafx/engine/Particles/LbParticleSort.h): mode 0 none, 1 view depth, 2 distance,
   3 oldest first, 4 youngest first; #226 method 0 exact, 1 cells (resolution = cells per axis 2..8), 2 buckets
   (resolution 16..512), the approximate methods for view depth and distance only. outputs are the
   libera_render_graph_evaluate results (effect space, stride doubles each, the position at positionOffset);
   cameraToWorld is the view given to libera_render_graph_set_view. keys is count floats of caller scratch, work
   libera_particle_sort_work_words uint32 (NULL when 0); order receives the particle indices in draw order. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_particle_sort(uint32_t mode, uint32_t method,
    uint32_t resolution, const double cameraToWorld[16], const double* outputs, uint64_t stride,
    uint64_t positionOffset, const LiberaRenderParticle* particles, uint64_t count, float keys[], uint32_t work[],
    uint32_t order[]);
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
    const uint8_t systemId[16], uint32_t first, LiberaRenderParticle particles[],
    uint32_t capacity, uint32_t* outWritten, double custom[], uint32_t customStride);
/* The Render Graph as LFRG bytes (libera_render_graph_create takes them); 0 bytes when the draw has none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_render_graph(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint8_t destination[], uint64_t capacity,
    uint64_t* outByteCount);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_RENDER_GRAPH_H */
