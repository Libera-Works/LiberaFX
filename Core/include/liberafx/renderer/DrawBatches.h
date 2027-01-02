#ifndef LIBERAFX_RENDERER_DRAW_BATCHES_H
#define LIBERAFX_RENDERER_DRAW_BATCHES_H

/* LIBERA FX C interface: which draws of many effects are drawn as one, and in which order (docs/design/draw-batching.md; the rules:
   liberafx/engine/Renderer/LbDrawBatches.h). The engine describes its draws in one array a frame, and builds and draws the batches it
   gets back. The numbers in it are the engine's own; nothing here looks at what they stand for. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 8)

typedef struct LiberaDrawBatchesState* LiberaDrawBatchesHandle;

enum {
    LIBERA_DRAW_BATCH_MEMBER_DREW = 1, /* it drew itself in this frame already: it counts, and joins in the next */
    LIBERA_DRAW_BATCH_MEMBER_BOXED = 2 /* boxMin and boxMax are known */
};

/* One draw that shows something in this frame. Leave the others out.
   chain, material, view and shape: equal numbers MEAN equal things, and draws with equal ones are drawn as one. Give the number of an
   interned thing, or a hash of 64 bits over everything that counts, if you accept that two things in some 10^19 are mixed up.
   Values that are no numbers do no harm to the other draws. An origin: the draw is alone. An anchor or a camera: it is drawn last.
   A box: it has none. unitsPerMetre that is not above 0: 1. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawBatchMember {
    uint64_t draw;       /* the draw; the same number in every frame */
    uint64_t serial;     /* rises when anything about the draw changed; no two draws have the same */
    uint64_t chain;      /* everything a batch has once and that is not below: Render Graph, mesh, shader, scene, layer */
    uint64_t material;   /* the values of its material; read only where libera_draw_batches_need_material asks for it */
    uint64_t view;       /* the Render View and the camera that see it; 0: all */
    uint64_t shape;      /* what the engine's objects of a batch are made of, whatever the material's values; 0: nothing more */
    uint64_t owner;      /* the effect that holds those objects; 0: nobody */
    int32_t order, group, priority;
    uint32_t variant;    /* any other bits that have to be equal */
    uint32_t flags;      /* LIBERA_DRAW_BATCH_MEMBER_* */
    uint32_t reserved0;  /* 0 */
    float basis[9];      /* effect space to world, row after row */
    float projection[4];
    uint32_t reserved1;  /* 0 */
    double unitsPerMetre;
    double origin[3];    /* of the effect, in the world and the units of the engine, as all below */
    double anchor[3];    /* the point it is sorted by */
    double camera[3];
    double boxMin[3], boxMax[3]; /* around the particles' positions */
} LiberaDrawBatchMember;

/* Not final: gone, or the rule, before the first release. A draw without another one to share with is no batch from the next frame on. */
enum { LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF = 1 };
enum { LIBERA_DRAW_BATCHES_MAXIMUM_MEMBERS = 1 << 20 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawBatchInput {
    uint32_t structSize;
    uint32_t memberSize; /* sizeof(LiberaDrawBatchMember): the step from one member to the next */
    const LiberaDrawBatchMember* members;
    uint32_t memberCount;
    uint32_t flags;      /* LIBERA_DRAW_BATCHES_* */
    uint64_t reserved;   /* 0 */
} LiberaDrawBatchInput;

enum {
    LIBERA_DRAW_BATCH_CHANGED = 1, /* build it; else it has the same draws with the same serials as when it was last built */
    LIBERA_DRAW_BATCH_BOXED = 2    /* every draw of it has a box */
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawBatch {
    uint64_t id;         /* the engine's objects belong to this number; never used twice */
    uint32_t first, count; /* in order and offsets */
    uint32_t flags;      /* LIBERA_DRAW_BATCH_* */
    uint32_t reserved;
    double anchor[3];    /* the mean of its draws' */
    double boxMin[3], boxMax[3];
} LiberaDrawBatch;

/* The arrays belong to the handle and are good until its next call. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawBatchOutput {
    uint32_t structSize; /* set it before the call */
    uint32_t batchSize;  /* out: the step from one batch to the next */
    const LiberaDrawBatch* batches;
    const uint32_t* order;   /* places in members, batch after batch, in the order in which they are drawn */
    const double* offsets;   /* beside order, three each: from the first draw's origin to this one's, in effect space */
    const uint8_t* lone;     /* by place in members: 1 when it had no other to share with */
    const uint64_t* released; /* batches whose objects are to be destroyed */
    const uint64_t* hidden;  /* batches to hide: they wait for the next use */
    uint32_t batchCount, orderCount, releasedCount, hiddenCount;
} LiberaDrawBatchOutput;

/* One for each world of the engine. One thread at a time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_create(LiberaDrawBatchesHandle* outBatches);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_draw_batches_destroy(LiberaDrawBatchesHandle batches);
/* needed: memberCount bytes, 1 for each draw that agrees with another in everything but the material. Only their material has to be
   filled in, so an engine that reads material values slowly calls this first. outCount may be NULL. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_need_material(LiberaDrawBatchesHandle batches,
    const LiberaDrawBatchInput* input, uint8_t needed[], uint32_t* outCount);
/* A draw begins, and a draw without a partner draws itself (LONE_DRAWS_ITSELF): outJoins is 1 when it leaves its first picture to a batch
   already, so that nothing of its own has to be made. The last group had a draw of this chain, or another one has begun since. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_joins_at_once(LiberaDrawBatchesHandle batches, uint64_t chain,
    uint8_t* outJoins);
/* The batches of this frame. A batch without draws is hidden and waits about 120 calls for its next use, while its owner draws; a
   call without members gives up every batch. INVALID_ARGUMENT, and nothing has happened: more than MAXIMUM_MEMBERS, or an unknown flag. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_group(LiberaDrawBatchesHandle batches,
    const LiberaDrawBatchInput* input, LiberaDrawBatchOutput* outOutput);
/* The engine could not build this batch and has destroyed what it had: its draws get a new one in the next call. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_failed(LiberaDrawBatchesHandle batches, uint64_t id);
/* Forgets every batch; the engine destroys its objects. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_clear(LiberaDrawBatchesHandle batches);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_DRAW_BATCHES_H */
