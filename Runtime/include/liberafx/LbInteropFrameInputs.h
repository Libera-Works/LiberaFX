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
/* Writes the camera views, Owner Matrix and discontinuity ports into host. Publishing twice in one frame writes the
   same values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_publish(
    LiberaFrameInputsHandle inputs, LiberaSpawnableHostHandle host);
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

#ifdef __cplusplus
}
#endif
#endif
