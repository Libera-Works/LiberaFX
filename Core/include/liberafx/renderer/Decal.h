#ifndef LIBERAFX_RENDERER_DECAL_H
#define LIBERAFX_RENDERER_DECAL_H

/* LIBERA FX C interface: the boxes of a Decal Renderer, for CPU and GPU particles (docs/design/shared-plugin-code.md, 2.9), for an engine
   of your own. You evaluate the Render Graph of the draw, Core makes the boxes from its rows, and you place one decal of your engine in each. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 8)

/* The rows of one renderer. Exactly one of the two pointers is set: rows64 from libera_render_graph_evaluate, rows32 read back from the GPU. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDecalRows {
    uint32_t structSize;
    uint32_t count;
    uint32_t stride;         /* numbers in a row */
    int32_t slots[6];        /* of position, xAxis, yAxis, zAxis, size, color, as LiberaDrawDescription.renderSlots */
    uint32_t plain;          /* 1: no material is connected, and the colour is that of a surface, 0 to 1 */
    const double* rows64;
    const float* rows32;
} LiberaDecalRows;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDecalBox {
    double box[12];          /* effect space, row-major 3 x 4 for column vectors: the axes times the size (metres), then the centre.
                                The picture's right is +X, its top +Z, and it is projected along -Y */
    float color[4];
    uint32_t row;            /* where it came from */
    uint32_t reserved;
} LiberaDecalBox;

/* outBoxes: room for rows->count. *outCount: how many there are, without gaps. A row whose box has no volume (below 1e-12 cubic metres), as that
   of a dead slot, or that has a number that is not finite, gives no box. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_decal_boxes(const LiberaDecalRows* rows, LiberaDecalBox outBoxes[], uint32_t* outCount);

/* Which of two decals on one surface covers the other: the one with the higher number. globalOrder and order: of the draw (LiberaDrawDescription).
   Give it to your engine as the sort order of the decal. */
LIBERA_INTEROP_API int32_t LIBERA_INTEROP_CALL libera_decal_sort_order(int32_t globalOrder, uint32_t order);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_DECAL_H */
