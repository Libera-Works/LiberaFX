#ifndef LIBERAFX_INTEROP_DRAW_VISIBILITY_H
#define LIBERAFX_INTEROP_DRAW_VISIBILITY_H

/* #135 visibility skip (docs/design/sort-order.md §4, liberafx/LbDrawVisibility.h). One tracker per effect owner
   (component / node); one key per renderer card. Engine glue calls libera_draw_visibility_update once per frame and
   draw with whether the engine rendered the draw last frame, and builds the draw's render data only when *build is 1.
   Not thread-safe per tracker: use a tracker from one thread. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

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

#ifdef __cplusplus
}
#endif

#endif
