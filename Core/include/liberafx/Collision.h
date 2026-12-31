#ifndef LIBERAFX_COLLISION_H
#define LIBERAFX_COLLISION_H

/* LIBERA FX C interface: Collision: the scene depth effects collide with. */

#include "liberafx/Base.h"
#include "liberafx/Math.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* #175 CPU scene-depth collision: the camera's linear depth for Collide Scene Depth, on the world's owner thread
   between advances (one frame late is fine). cameraTransform: row-major, column vectors (Right, Up, Forward,
   Position) in the basis' host coordinates; p00 / p11: the projection's [0][0] and [1][1], both > 0; for a camera without
   perspective both negated (-2 / width and -2 / height of its view in host units, #627). depth: width x height
   floats, row 0 at the top, distance along Forward in host units, 0 = nothing drawn. width or height 0 clears it;
   each side at most 1024. The world copies it. libera_spawnable_host_uses_scene_depth: *outUses = 1 when a CPU
   particle system of the host (or its spawned instances) collides with the scene depth, so engines read the depth
   back only then. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSceneDepthImage {
    double cameraTransform[16];
    double p00, p11;
    uint32_t width, height;
    const float* depth;
} LiberaSceneDepthImage;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_scene_depth(
    LiberaEffectWorldHandle world, const LiberaSceneDepthImage* image, const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_uses_scene_depth(
    LiberaSpawnableHostHandle host, uint32_t* outUses);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_COLLISION_H */
