#ifndef LIBERAFX_RENDERER_VERTEX_ANIMATION_H
#define LIBERAFX_RENDERER_VERTEX_ANIMATION_H

/* LIBERA FX C interface: models that move from a texture (#351, docs/design/vertex-animation.md). C++ code uses
   liberafx/engine/Procedural/LbVertexAnimation.h. Places are in effect axes and metres. */

#include "liberafx/Math.h"
#include "liberafx/renderer/Procedural.h"

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 8)

#define LIBERA_VERTEX_ANIMATION_VERTICES 0u
#define LIBERA_VERTEX_ANIMATION_PIECES 1u

/* A mesh and its movement, the values of every frame in one row after the other.
   vertices: 12 floats each (position 3, normal 3, colour 4, uv 2), the resting mesh.
   Vertices: positions and normals have frameCount * vertexCount * 3 floats; the piece arrays are NULL.
   Pieces: pieceOf has a number for each vertex, pivots 3 floats a piece, poses frameCount * pieceCount * 8 floats
   (place of the pivot 3, size 0 to 1, rotation x, y, z, w); positions and normals are NULL. */
typedef struct LiberaVertexAnimationSource {
    const float* vertices;
    const uint32_t* indices;
    const float* positions;
    const float* normals;
    const uint32_t* pieceOf;
    const float* pivots;
    const float* poses;
    uint32_t movement, vertexCount, indexCount, pieceCount, frameCount;
    float frameRate;
    uint32_t loop, reserved; /* reserved is zero */
    uint8_t sourceHash[32];
} LiberaVertexAnimationSource;

typedef struct LiberaVertexAnimationInfo {
    uint32_t movement, vertexCount, indexCount, pieceCount, frameCount;
    float frameRate;
    uint32_t loop, textureWidth, textureHeight, reserved;
    float boundsMin[3], boundsMax[3]; /* around every vertex in every frame */
    uint8_t sourceHash[32];
} LiberaVertexAnimationInfo;

/* One thread at a time. create makes it from a movement, read from a file (LFBK); what it is given is not kept. */
typedef struct LiberaVertexAnimation LiberaVertexAnimation;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_create(
    const LiberaVertexAnimationSource* source, LiberaVertexAnimation** outAnimation);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_read(
    const uint8_t* bytes, uint64_t size, LiberaVertexAnimation** outAnimation);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_info(
    const LiberaVertexAnimation* animation, LiberaVertexAnimationInfo* outInfo);
/* The file. The bytes belong to the animation and stay until its release. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_bytes(
    LiberaVertexAnimation* animation, const uint8_t** outBytes, uint64_t* outSize);
/* The mesh at a frame (0 to frameCount - 1, parts of a frame too), as the engines' shaders draw it. The arrays belong to the
   animation and stay until the next pose or its release. The pivot is zero. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_pose(
    LiberaVertexAnimation* animation, float frame, LiberaProceduralModelView* outView);
/* What an engine draws with: the resting mesh, and the movement as texels of four 16 bit fractions (0 to 65535), row after row.
   The mesh is in effect axes and metres, and its second UV says where a vertex is: the texel's column, and its row inside a
   frame. The texels, boxMin and boxSize are in the axes and units of `basis`. Pieces have two texels each (place and size,
   rotation), and after the last frame one more frame with their resting pivots. The shader module
   vertex-animation reads them. The arrays belong to the animation and stay until the next call or its release. */
typedef struct LiberaVertexAnimationTexture {
    const uint16_t* texels;
    uint32_t width, height, rowsPerFrame, reserved;
    float boxMin[3], boxSize[3]; /* around every vertex in every frame */
} LiberaVertexAnimationTexture;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vertex_animation_texture(
    LiberaVertexAnimation* animation, const LiberaCoordinateBasis* basis, LiberaVertexAnimationTexture* outTexture, LiberaProceduralModelView* outMesh);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_vertex_animation_release(LiberaVertexAnimation* animation);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_VERTEX_ANIMATION_H */
