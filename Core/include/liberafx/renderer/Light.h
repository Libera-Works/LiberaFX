#ifndef LIBERAFX_RENDERER_LIGHT_H
#define LIBERAFX_RENDERER_LIGHT_H

/* LIBERA FX C interface: the lights of a Light Renderer card (#150, docs/design/light-renderer.md), for an engine of your
   own. Core decides which particles are lights, holds each on its slot and fades the changes; you make one light of your
   engine per slot. The same lights for every camera. */

#include "liberafx/Base.h"
#include "liberafx/renderer/Draw.h"
#include "liberafx/renderer/Project.h"

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 8)

typedef struct LiberaLightCard* LiberaLightCardHandle;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLight {
    double position[3];  /* the host's world */
    float color[3];      /* linear, with brightness, alpha and fade: 1 lights a white matte surface at one metre to white */
    float radius;        /* host units; no light from here on */
    uint64_t particle;   /* its id; of GPU particles its place in the rows + 1 */
    uint32_t slot;       /* 0 .. maximum - 1; an engine light keeps it while it is on. Of fake lights only the place in the list */
    float tint[3];       /* the same colour for a light of your engine: linear, the strongest channel 1 ... */
    float strength;      /* ... and its strength at one host unit, where light falls with the square of the distance */
    uint32_t reserved;
} LiberaLight;

/* The rows of a GPU Light Renderer's Render Graph that you read back. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLightRows {
    uint32_t structSize;
    uint32_t count, stride;     /* particles, floats a row (renderStride). A dead particle's row is zero */
    uint32_t slots[4];          /* position, color, brightness, radius (renderSlots) */
    uint32_t reserved;
    const float* values;        /* count x stride */
    double toWorld[12];         /* the rows' space to the host's world: three rows, the place in the fourth column */
    double unitsPerMetre;       /* host units in a metre of the rows */
    double time;                /* the effect's, in seconds, when you asked for the rows */
} LiberaLightRows;

/* What to draw. NONE: hide the card's lights. FAKE: draw them over the picture (docs/design/light-renderer.md section 7).
   ENGINE: one light of your engine per slot; the card asks for them, or for fake ones that you cannot draw. */
#define LIBERA_LIGHTS_NONE 0u
#define LIBERA_LIGHTS_FAKE 1u
#define LIBERA_LIGHTS_ENGINE 2u

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLightCardInput {
    uint32_t structSize;
    uint32_t visible;               /* 1: some camera's LOD band draws the card, and nothing hides the effect */
    const char* noFake;             /* UTF-8: why your renderer cannot draw fake lights; NULL: it can */
    double unitsPerMetre;           /* host units in a metre */
    const LiberaRendererView* view; /* CPU particles whose Render Graph reads the camera; may be NULL */
    const LiberaLightRows* rows;    /* GPU particles: rows that came back since the last call, or NULL */
    uint64_t ticket;                /* the ticket with which you asked for them */
    uint64_t world;                 /* a number of yours for what shares lights (a scene, a level): a lit Fluid 3D in it takes its lights
                                       from the cards with the same number. 0: none */
    uint64_t play;                  /* a number of yours for the effect that plays (libera_box_lights_update); 0: not known */
} LiberaLightCardInput;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLightCardOutput {
    uint32_t structSize;
    uint32_t mode;             /* LIBERA_LIGHTS_* */
    const LiberaLight* lights; /* ascending by slot, valid until the next update or destroy. GPU particles: engine lights only; draw
                                  fake ones from the rows on the GPU */
    uint32_t count, reserved;
    uint64_t ticket;           /* GPU particles, of fake lights too: not 0: read this frame's rows back and give them with this ticket */
    const char* notice;        /* a line for your log, or NULL; each reason comes once per process */
} LiberaLightCardOutput;

/* A light draw of CPU particles or a Direct Draw. INVALID_ARGUMENT unless it is LIBERA_DRAW_LIGHT. The card does not need the
   description afterwards. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_light_card_create(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaLightCardHandle* outCard);
/* A GPU Light Renderer (LIBERA_GPU_RENDERER_LIGHT): lightType and lightMaximum of its LiberaGpuRendererInfo. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_light_card_create_gpu(
    uint32_t lightType, uint32_t maximum, LiberaLightCardHandle* outCard);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_light_card_destroy(LiberaLightCardHandle card);
/* Once per frame, on the thread that made the card. CPU particles: between advances of their host (scope NULL: the root). GPU
   particles: host 0, scope NULL. On failure the output has no lights. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_light_card_update(LiberaLightCardHandle card,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaLightCardInput* input, LiberaLightCardOutput* outOutput);
/* How much arrives at distance (metres) of a light with radius: (1 - (d / r)^4)^2 / max(d, minimum)^2. Match it. */
LIBERA_INTEROP_API double LIBERA_INTEROP_CALL libera_light_falloff(double distance, double radius, double minimum);

/* All cards that one camera sees draw at most this many fake lights. */
#define LIBERA_MAX_CAMERA_LIGHTS 65536u
/* The rows of a card's fake lights for one camera, 8 floats each (Core/Shared/Shaders/FakeLight, Lights). toCamera: your world to
   camera space, x right, y up, z forward; three rows, the place in the fourth column. used: the lights that are in rows already.
   capacity: the lights that rows holds. Returns the lights in rows afterwards; those behind the camera are left out. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_fake_light_rows(const LiberaLight* lights, uint32_t count, const double toCamera[12],
    double unitsPerMetre, float rows[], uint32_t used, uint32_t capacity);
/* How many lights the camera's buffer holds: those from the CPU, and room for the particles of its GPU cards. notice: a line for your
   log or NULL; it comes once per process, when a camera reaches LIBERA_MAX_CAMERA_LIGHTS. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_fake_light_room(uint32_t cpuLights, uint64_t gpuParticles, const char** outNotice);

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaFakeLightView {
    uint32_t structSize;
    uint32_t width, height;    /* the picture */
    uint32_t step;             /* n: the passes add up the lights in a target of 1/n of the picture's width and height (1..4) */
    double scale[2], shift[2]; /* place in the picture, -1 to 1: scale * xy / distance + shift; orthographic: without the distance */
    double depth[2];           /* depth as it is stored: x + y / distance; orthographic: x + y * distance */
    uint32_t first[2];         /* the first pixel of the view in the depth */
    uint32_t orthographic;
    uint32_t flipped;          /* 1: the picture's rows count against that y */
    uint32_t engineNormals;    /* 1: the passes read your own normals */
    float pictureLight;        /* what the picture stores for 1.0 of light */
    float clipUp;              /* -1: clip y points up while uv y points down; else 1 */
    uint32_t reserved;
} LiberaFakeLightView;
/* The constants of the passes: Screen, Small, Unproject, DepthRead, Options. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fake_light_constants(const LiberaFakeLightView* view, float constants[20]);
/* The same for the next picture of a camera, and all that Core keeps of the camera: the n of its last picture. Not read in the view, but written: step,
   scale, shift, depth, orthographic. camera: a number of yours, not 0. frame counts up; a camera that has not come for 120 frames is forgotten.
   resolution: the wanted ratio 1/n, or 0 for automatic (about 540 lines); negative or not finite: n stays as it was.
   seen 0: the camera sees no light, and view, projection and constants may be NULL. projection: camera space (x right, y up, z forward) to clip space with the
   depth as it is stored (0 to 1), row-major, for column vectors. *outDraw 0: there is nothing to draw. Any thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_fake_light_next(uint64_t camera, uint64_t frame, double resolution, uint32_t seen,
    const double projection[16], LiberaFakeLightView* inOutView, float constants[20], uint32_t* outDraw);
/* 1/n of the camera's last picture; 0: it saw no light. */
LIBERA_INTEROP_API double LIBERA_INTEROP_CALL libera_fake_light_used(uint64_t camera);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_LIGHT_H */
