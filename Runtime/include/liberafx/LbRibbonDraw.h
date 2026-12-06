#ifndef LIBERAFX_RIBBON_DRAW_H
#define LIBERAFX_RIBBON_DRAW_H

#include "liberafx/LbInterop.h"

#if !defined(LIBRA_RIBBON_API) && defined(LIBRA_RIBBON_STATIC)
#define LIBRA_RIBBON_API
#elif !defined(LIBRA_RIBBON_API)
#define LIBRA_RIBBON_API LIBRA_INTEROP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* All positions, widths, up and camera are in one caller-selected coordinate
   system. Width is the full width. Colors are linear, unpremultiplied RGBA. */
#pragma pack(push, 8)
typedef struct LibraRibbonPoint {
    float x, y, z, width;
    float r, g, b, a;
} LibraRibbonPoint;

typedef struct LibraRibbonOptions {
    uint32_t facing; /* 0: fixed up, 1: camera position */
    uint32_t uvMode; /* 0: stretch, 1: repeat */
    float upX, upY, upZ;
    float cameraX, cameraY, cameraZ;
    float repeatLength;
} LibraRibbonOptions;

typedef struct LibraRibbonCounts {
    uint32_t vertices, indices;
} LibraRibbonCounts;

typedef struct LibraRibbonTimedPoint {
    double time;
    LibraRibbonPoint point;
} LibraRibbonTimedPoint;

/* Zero-initialize or reset before first use and whenever an instance is reused.
   The caller owns both state and the storage passed to every update/copy. */
typedef struct LibraRibbonHistory {
    uint32_t count;
    uint32_t reserved;
    double lastTime;
} LibraRibbonHistory;
#pragma pack(pop)

enum { LIBRA_RIBBON_MAX_POINTS = 4096 };

/* Duplicate consecutive positions are collapsed. Fewer than two distinct
   positions is a successful empty draw. Counts are returned on insufficient
   work; vertex/index storage is never changed on any failure. No aliasing. */
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_generate(
    const LibraRibbonPoint* points, uint32_t pointCount,
    const LibraRibbonOptions* options, LibraSpriteVertex* vertices,
    uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity,
    LibraRibbonCounts* counts);

LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_generate_ribbon(
    const LibraRibbonPoint* points, uint32_t pointCount,
    const LibraRibbonOptions* options, uint32_t ribbonMode,
    LibraSpriteVertex* vertices, uint32_t vertexCapacity,
    uint32_t* indices, uint32_t indexCapacity, LibraRibbonCounts* counts);

LIBRA_RIBBON_API void LIBRA_INTEROP_CALL libra_ribbon_history_reset(
    LibraRibbonHistory* history);

/* maxAge is finite and > 0 seconds. Times are finite seconds. Older than
   maxAge is removed, full storage drops oldest, equal time replaces newest,
   backward time resets then inserts. Storage is contiguous oldest first. */
LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_history_update(
    LibraRibbonHistory* history, LibraRibbonTimedPoint* storage,
    uint32_t capacity, double time, double maxAge, const LibraRibbonPoint* point);

LIBRA_RIBBON_API LibraResult LIBRA_INTEROP_CALL libra_ribbon_history_copy(
    const LibraRibbonHistory* history, const LibraRibbonTimedPoint* storage,
    uint32_t capacity, LibraRibbonPoint* points, uint32_t pointCapacity,
    uint32_t* count);

#ifdef __cplusplus
}
#endif
#endif
