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

typedef struct LiberaLights* LiberaLightsHandle;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLight {
    double position[3];  /* the host's world */
    float color[3];      /* linear, with brightness, alpha and fade: 1 lights a white matte surface at one metre to white */
    float radius;        /* host units; no light from here on */
    uint64_t particle;   /* its id */
    uint32_t slot;       /* 0 .. maximum - 1; a light keeps it while it is on */
    uint32_t reserved;
} LiberaLight;

/* INVALID_ARGUMENT unless the draw is LIBERA_DRAW_LIGHT. The lights do not need the description afterwards. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lights_create(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaLightsHandle* outLights);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_lights_destroy(LiberaLightsHandle lights);
/* Once per frame on the host's thread, between advances (scope NULL: the root; view may be NULL). *outLights: *count lights,
   ascending by slot, valid until the next update, clear or destroy. On failure *count is 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lights_update(LiberaLightsHandle lights,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaRendererView* view,
    const LiberaLight** outLights, uint32_t* count);
/* The same for an engine that draws fake lights itself: every particle that gives light, not chosen and not faded (of more
   than 4096 the strongest). A slot is then only the place in the list. A card may change between the two calls. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lights_update_all(LiberaLightsHandle lights,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaRendererView* view,
    const LiberaLight** outLights, uint32_t* count);
/* Nothing may be seen (hidden, or its LOD band is off). The next update starts with its lights fully on. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lights_clear(LiberaLightsHandle lights);
/* How much arrives at distance (metres) of a light with radius: (1 - (d / r)^4)^2 / max(d, minimum)^2. Match it. */
LIBERA_INTEROP_API double LIBERA_INTEROP_CALL libera_light_falloff(double distance, double radius, double minimum);
/* An engine that adds up its fake lights in a smaller target: n, for a target of 1/n of the picture's width and height
   (1..4). resolution: the wanted ratio, or 0 for automatic (about 540 lines). previous: the n this camera has now, or 0.
   Returns 0 when resolution is negative or not finite: keep what you have. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_fake_light_step(double resolution, uint32_t width, uint32_t height, uint32_t previous);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_LIGHT_H */
