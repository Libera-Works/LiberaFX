#ifndef LIBERAFX_INTEROP_FRAME_INPUTS_H
#define LIBERAFX_INTEROP_FRAME_INPUTS_H

/* #139 per-frame rules through the C ABI: the C view of liberafx/host/LbFrameInputs.h (camera views, Owner Matrix,
   owner discontinuities, the GPU emission window). One frame-inputs object per playing effect, used on the thread
   that owns its host. Transforms are host transforms: 16 doubles, row-major, column vectors (Right, Up, Forward,
   Position), host axes and units. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaFrameInputs* LiberaFrameInputsHandle;

/* QueueRejected: drain events and advance again at the same time, at most this many times. */
enum { LIBERA_QUEUE_REJECTED_RETRIES = 16 };
enum { LIBERA_DISCONTINUITY_REATTACH = -1, LIBERA_DISCONTINUITY_TELEPORT = -2, LIBERA_DISCONTINUITY_CAMERA_CUT = -3 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFrameInputSettings {
    uint32_t structSize;
    uint32_t detectReattach;          /* default 1 */
    uint32_t cameraCutDiscontinuity;  /* default 1 */
    uint32_t reserved;
    double cameraCutDistance;         /* metres, default 10; 0 off */
    double teleportDistance;          /* metres, default 0 (off) */
} LiberaFrameInputSettings;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCameraSample {
    uint32_t structSize;
    uint32_t valid;
    uint32_t engineCut;   /* the engine reported a cut (a cut flag, a camera switch) */
    uint32_t reserved;
    double transform[16];
    double projection[4]; /* mode 0 perspective / 1 orthographic, vertical FOV (radians) or height, aspect, near */
} LiberaCameraSample;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_create(LiberaFrameInputsHandle* out);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_frame_inputs_destroy(LiberaFrameInputsHandle inputs);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_settings(
    LiberaFrameInputsHandle inputs, const LiberaFrameInputSettings* settings);
/* A new playback: the next frame only primes the detection. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_reset(LiberaFrameInputsHandle inputs);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_begin_frame(LiberaFrameInputsHandle inputs);
/* view: UTF-8 name ("Game" for the default view), viewLength bytes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_camera(
    LiberaFrameInputsHandle inputs, const uint8_t* view, uint64_t viewLength, const LiberaCameraSample* sample);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_owner(
    LiberaFrameInputsHandle inputs, const double transform[16], uint64_t parentIdentity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_report_discontinuity(
    LiberaFrameInputsHandle inputs, int32_t kind);
/* The same with the owner's transforms before and after the jump given. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_report_jump(
    LiberaFrameInputsHandle inputs, const double previous[16], const double next[16], int32_t kind);
/* Writes the camera views, Owner Matrix and discontinuity ports into host. Publishing twice in one frame writes the
   same values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_publish(
    LiberaFrameInputsHandle inputs, LiberaSpawnableHostHandle host);
/* One frame (liberafx::host::advanceFrame): publish, advance with the QueueRejected retry, then drain. drain runs
   outside the library's lock, so it may call any function here (pop events, spawn, release); it returns nonzero to
   go on and 0 to stop. drain may be null when the caller drains on its own (no retry then). */
typedef int32_t(LIBERA_INTEROP_CALL* LiberaDrainEvents)(void* user);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_advance(LiberaFrameInputsHandle inputs,
    LiberaSpawnableHostHandle host, double time, double frameDelta, LiberaDrainEvents drain, void* user);
/* The camera views host's package reads, as UTF-8 names separated by '\n' ("Game" first when read); empty when
   none. Copy rules as elsewhere: destination NULL / capacity 0 queries the size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_camera_views(
    LiberaSpawnableHostHandle host, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* What this frame decided: *cut for view, and whether a discontinuity (and which kind) was published. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_state(LiberaFrameInputsHandle inputs,
    const uint8_t* view, uint64_t viewLength, uint32_t* cut, uint32_t* discontinuity, int32_t* discontinuityKind);

/* The GPU emission window of one scope (scope kind / container / instance as elsewhere in the C ABI) for the step
   (stepStart, now]: *open = 0 once the step starts at or after the scope's emission end; *seconds of births. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_emission_window(
    LiberaSpawnableHostHandle host, uint32_t scopeKind, const uint8_t containerId[16], uint64_t instanceId,
    double stepStart, double scopeStart, double now, uint32_t* open, double* seconds);

/* Draw placement (liberafx/host/LbDrawPlacement.h). Draws of one Sort Group stack by rank, 1 mm toward the viewer
   per rank (in host units: rank * 0.001 * unitsPerMetre). The bounds box of a draw in its instance's local space,
   with host's coordinate basis: mode / padding / center / extent as the draw description gives them (0 Auto: measured
   grown by padding; 1 Fixed: the box in owner's frame; 2 Camera: the box at camera with world axes). Boxes are
   {minX, minY, minZ, maxX, maxY, maxZ}. LIBERA_INVALID_ARGUMENT when instance is singular or the box not finite. */
enum { LIBERA_SORT_STACK_MICROMETRES = 1000 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_bounds_resolve(LiberaSpawnableHostHandle host,
    uint32_t mode, double padding, const double center[3], const double extent[3], const double owner[16],
    const double camera[3], const double instance[16], const double measured[6], double out[6]);

#ifdef __cplusplus
}
#endif
#endif
