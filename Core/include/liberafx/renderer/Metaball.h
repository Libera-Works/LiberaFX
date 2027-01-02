#ifndef LIBERAFX_RENDERER_METABALL_H
#define LIBERAFX_RENDERER_METABALL_H

/* LIBERA FX C interface: Metaballs: the mesh built from particles. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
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
   *outVertexCount is the vertex count; LIBERA_INSUFFICIENT_WORK when vertices is null or vertexCapacity (vertices)
   is smaller (nothing written). maxGridResolution is clamped to 8..96.
   shapes (#489, docs/design/metaball-shapes.md): null (all are balls), or count x 14 floats, the values of the Render Graph from
   renderSlots[4] on: shape (0 Sphere, 1 Box, 2 Capsule, 3 Ring), size 3, melt, xAxis 3, yAxis 3, zAxis 3. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_build(
    const float* spheres, const float* shapes, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
    float vertices[], uint32_t vertexCapacity, uint32_t* outVertexCount);
/* What a CPU metaball surface was last built from (#492): balls at rest keep the mesh they have. One handle for each
   surface. must_build compares the balls and shapes (as in libera_metaball_build), the settings and place (placeCount doubles: what
   else the host works into the vertices, such as its basis; may be null with 0) with the last ones by their bits, and
   *mustBuild is 0 when all are the same and built was called for them. Call built once the host has the mesh. */
typedef struct LiberaMetaballMemory* LiberaMetaballMemoryHandle;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_create(LiberaMetaballMemoryHandle* outMemory);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_metaball_memory_destroy(LiberaMetaballMemoryHandle memory);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_must_build(LiberaMetaballMemoryHandle memory,
    const float* spheres, const float* shapes, uint32_t count, float isoLevel, float voxelSize, int32_t maxGridResolution,
    const double* place, uint32_t placeCount, uint32_t* outMustBuild);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_built(LiberaMetaballMemoryHandle memory);
/* #499. The surface of the last must_build, with vertices that its triangles share: build makes it and gives its size, read
   copies it (12 floats a vertex as in libera_metaball_build, three indices a triangle in the same order) and frees it in the
   memory. set_threads: a large surface uses these threads of the game (null: the calling thread only), with the same bits.
   same: *outIsSame is 1 when other is built from the very same balls, settings and place, so that this surface can be drawn
   with the mesh of the other one. */
struct LiberaThreads; /* Playback.h */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_set_threads(LiberaMetaballMemoryHandle memory,
    const struct LiberaThreads* threads);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_build(LiberaMetaballMemoryHandle memory,
    uint32_t* outVertexCount, uint32_t* outIndexCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_read(LiberaMetaballMemoryHandle memory,
    float vertices[], uint32_t vertexCapacity, uint32_t indices[], uint32_t indexCapacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_memory_same(LiberaMetaballMemoryHandle memory,
    LiberaMetaballMemoryHandle other, uint32_t* outIsSame);
/* The Marching Cubes triangle table the GPU Metaball kernels read (TriTable buffer): 4096 int32
   (256 cases x 16 edge indices, -1 terminated). capacity is in int32s. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_metaball_tri_table(int32_t table[], uint32_t capacity);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_METABALL_H */
