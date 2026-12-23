#ifndef LIBERAFX_RENDERER_PROJECT_H
#define LIBERAFX_RENDERER_PROJECT_H

/* LIBERA FX C interface: a project's own renderer (#302, docs/design/project-renderers.md). A package names a renderer
   (LIBERA_DRAW_PROJECT); the project's code draws it. For an engine of your own: register the callback by name, find it when
   an instance starts, fill one frame per draw and scope instance from Core, and call the callback with it. The Unreal,
   Unity and Godot plugins have their own registration and do not read this one. */

#include "liberafx/Base.h"
#include "liberafx/renderer/Draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef struct LiberaRendererFrame* LiberaRendererFrameHandle;

/* The host's side of a frame, host axes and units, row-major with column vectors. Any pointer may be NULL, but camera and
   projection come together. Without a camera the Render Graph sees one at the instance's origin that looks along effect Z;
   without an owner a Fixed box has no place. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRendererView {
    uint32_t structSize, reserved;
    const double* camera;     /* 16: columns Right, Up, Forward, Position */
    const double* projection; /* 4: mode, vertical size (radians or host units), aspect, near (host units) */
    const double* owner;      /* 16: the effect's owner */
} LiberaRendererView;

enum { LIBERA_RENDERER_FRAME_HAS_CAMERA = 1u << 0, LIBERA_RENDERER_FRAME_HAS_BOUNDS = 1u << 1 };

/* One frame. Its pointers belong to the frame handle: they are valid until its next update or its end, and a callback
   uses them during its call only. Copy what must live longer. count 0: nothing may be seen, hide what you drew. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRendererFrameInfo {
    uint32_t structSize;
    uint32_t count;       /* particles, in drawing order when the draw has a Sort Mode, else in simulation order */
    uint32_t columnCount; /* one column per output of the renderer's Render Graph (libera_renderer_frame_column) */
    uint32_t flags;       /* LIBERA_RENDERER_FRAME_* */
    double origin[3];     /* the instance's origin in the host's world: Position columns and the box are relative to it */
    double drawMatrix[16];                /* host world */
    double camera[16], projection[4];     /* with HAS_CAMERA: only when the draw depends on the camera */
    double boundsMin[3], boundsMax[3];    /* with HAS_BOUNDS: host units, relative to origin */
    const uint64_t* ids;                  /* the particles' ids: the same particle keeps its id; NULL when count is 0 */
    const float* ages;                    /* seconds */
    const float* lives;                   /* seconds */
} LiberaRendererFrameInfo;

enum { LIBERA_RENDERER_SPACE_NONE = 0, LIBERA_RENDERER_SPACE_POSITION = 1, LIBERA_RENDERER_SPACE_DIRECTION = 2,
    LIBERA_RENDERER_SPACE_VECTOR = 3, LIBERA_RENDERER_SPACE_LENGTH = 4 };

/* count x width floats, tightly packed. Position is relative to origin, Vector and Length are in host units, Direction is
   turned into the host's axes, NONE is as the graph gives it. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRendererColumn {
    uint32_t structSize;
    uint32_t width;      /* 1..4 */
    uint32_t space;      /* LIBERA_RENDERER_SPACE_* */
    uint32_t reserved;
    const char* id;      /* "position", "ring", ... (NUL-terminated; lives as long as the frame handle) */
    const float* values; /* NULL when count is 0 */
} LiberaRendererColumn;

/* INVALID_ARGUMENT unless the draw is LIBERA_DRAW_PROJECT. The frame does not need the description afterwards. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_renderer_frame_create(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaRendererFrameHandle* outFrame);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_renderer_frame_destroy(LiberaRendererFrameHandle frame);
/* Reads the living particles of one scope instance (scope NULL: the root) on the host's thread, between advances. view may
   be NULL. info->structSize at least 8. On failure count is 0 (INSUFFICIENT_WORK: more than 1,000,000 particles or
   33,554,432 numbers). Do not call it for a draw that nobody may see: call the callback with count 0 instead. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_renderer_frame_update(LiberaRendererFrameHandle frame,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaRendererView* view,
    LiberaRendererFrameInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_renderer_frame_column(
    LiberaRendererFrameHandle frame, uint32_t index, LiberaRendererColumn* column);

enum {
    LIBERA_RENDERER_CALL_BEGIN = 0, /* a draw of a scope instance starts: set call->instance to your object */
    LIBERA_RENDERER_CALL_DRAW = 1,  /* once per frame */
    LIBERA_RENDERER_CALL_END = 2    /* the instance ended: free call->instance */
};
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRendererCall {
    uint32_t structSize;
    uint32_t call; /* LIBERA_RENDERER_CALL_* */
    LiberaRenderDescriptionHandle description; /* with draw: the card's parameters and its Engine Material */
    uint32_t draw, reserved;
    LiberaRendererFrameHandle frame;     /* DRAW only, else NULL */
    const LiberaRendererFrameInfo* info; /* DRAW only, else NULL */
    void* instance;
    void* context; /* the descriptor's */
} LiberaRendererCall;
/* Any other result than LIBERA_OK from BEGIN: the draw is left out. */
typedef int32_t(LIBERA_INTEROP_CALL* LiberaRendererFunction)(LiberaRendererCall* call);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRendererDescriptor {
    uint32_t structSize, reserved;
    uint8_t typeId[16];
    const char* name; /* <owner>.renderers.<area>/<name>, NUL-terminated UTF-8; copied */
    LiberaRendererFunction function;
    void* context;
} LiberaRendererDescriptor;

/* Any thread. Registrations stay for the life of the library, as custom nodes. All or none: BUSY when a name is taken. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_renderers_register(
    const LiberaRendererDescriptor* descriptors, uint32_t count);
/* The renderer of a draw (LIBERA_DRAW_STRING_RENDERER, LiberaDrawInfo.rendererType). NOT_READY: leave the draw out, warn
   once and count LIBERA_STATISTICS_RENDERER_MISSING; found->function is NULL, and found->typeId and name are those of the
   registration when the name is taken by another typeId, else zeros. found->structSize must be the record's size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_renderers_find(const char* name, uint64_t nameLength,
    const uint8_t typeId[16], LiberaRendererDescriptor* found);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_PROJECT_H */
