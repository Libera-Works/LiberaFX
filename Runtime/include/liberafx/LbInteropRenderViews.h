#ifndef LIBERAFX_INTEROP_RENDER_VIEWS_H
#define LIBERAFX_INTEROP_RENDER_VIEWS_H

/* #139 drawing rules the engines share, through the C ABI: Render Views (liberafx/LbRenderViews.h, #128) and the
   World Field consumer matrix (liberafx/LbWorldFieldPack.h, #92). Pure functions: any thread. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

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

/* ---- World Fields on the GPU ----
   libera_spawnable_host_world_field_gpu_data gives a scope's World Fields in effect world. Each GPU consumer (a GPU
   particle system, a Fluid 2D or 3D) samples them in its own simulation space, which its Draw Matrix maps to effect
   world: before uploading the words for one consumer, write its Draw Matrix (row-major, column vectors, translation
   at 3, 7, 11; NULL = identity) and inverse into a copy's header. INVALID_ARGUMENT (words unchanged) for a block
   without a header or a singular or non-finite matrix. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_world_field_set_consumer_matrix(uint32_t* words,
    uint32_t wordCount, const double matrix[16]);

#ifdef __cplusplus
}
#endif

#endif
