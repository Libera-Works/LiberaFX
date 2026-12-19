#ifndef LIBERAFX_INTEROP_DRAW_DESCRIPTION_H
#define LIBERAFX_INTEROP_DRAW_DESCRIPTION_H

/* #139 draw descriptions through the C ABI: the C view of liberafx/LbDrawDescription.h. Core reads a scope's render
   configuration (libera_spawnable_host_copy_template_payload / the package's render_config JSON) once, applies the
   rules every engine shares, and the host reads plain values back. Field meanings and rules are documented on the
   C++ structs.

   Structs that may grow start with structSize: set it to sizeof(...) before the call; Core writes only the fields
   that fit. Strings are copied as UTF-8 without a NUL: query with destination NULL / capacity 0 for the byte count
   (LIBERA_INSUFFICIENT_WORK when the buffer is too small, nothing written). A description is immutable and may be
   read from any thread; destroy it once. */

#include "liberafx/LbInterop.h"
#include "liberafx/LbRibbonDraw.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaRenderDescription* LiberaRenderDescriptionHandle;

enum {
    LIBERA_DRAW_SPRITE = 0, LIBERA_DRAW_MODEL = 1, LIBERA_DRAW_METABALL = 2, LIBERA_DRAW_RIBBON = 3,
    LIBERA_DRAW_DEBUG_TEXT = 4, LIBERA_DRAW_DEBUG_MODEL = 5, LIBERA_DRAW_DECAL = 6
};
enum { LIBERA_DRAW_TARGET_FRAMEBUFFER = 0, LIBERA_DRAW_TARGET_RENDER_TEXTURE = 1 };
enum { LIBERA_DRAW_SLOT_BLEND_SLOT = 0, LIBERA_DRAW_SLOT_BLEND_ADD = 1, LIBERA_DRAW_SLOT_BLEND_MAX = 2,
    LIBERA_DRAW_SLOT_BLEND_ALPHA = 3, LIBERA_DRAW_SLOT_BLEND_MULTIPLY = 4 };
enum { LIBERA_DRAW_BLEND_ALPHA = 0, LIBERA_DRAW_BLEND_ADDITIVE = 1 };
enum { LIBERA_DRAW_BOUNDS_AUTO = 0, LIBERA_DRAW_BOUNDS_FIXED = 1, LIBERA_DRAW_BOUNDS_CAMERA = 2 };
/* Which optional parts a draw has (LiberaDrawInfo.flags). */
enum {
    LIBERA_DRAW_HAS_DRAW_MATRIX = 1u << 0,
    LIBERA_DRAW_HAS_SPRITE_ANIMATION = 1u << 1,
    LIBERA_DRAW_HAS_PROCEDURAL_TEXTURE = 1u << 2,
    LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL = 1u << 3,
    LIBERA_DRAW_HAS_PROCEDURAL_MODEL = 1u << 4,
    LIBERA_DRAW_FRAME_BLEND = 1u << 5,
    LIBERA_DRAW_MODEL_BILLBOARD = 1u << 6,
    LIBERA_DRAW_HAS_RENDER_GRAPH = 1u << 7
};
/* Strings of a draw (libera_render_description_draw_string). */
enum {
    LIBERA_DRAW_STRING_MATERIAL = 0,    /* sprite material, ribbon asset, debug model asset */
    LIBERA_DRAW_STRING_TARGET_SLOT = 1, /* render-texture slot name */
    LIBERA_DRAW_STRING_TEXT = 2,        /* debug text */
    LIBERA_DRAW_STRING_MODEL_ASSET = 3, /* the model a Model renderer draws */
    /* #151 2b CPU sprites (liberafx/LbInteropCpuSpriteGpu.h): why the sprite has no GPU program, and why its Auto
       bounds cannot come from the CPU positions (empty when they can). */
    LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK = 4,
    LIBERA_DRAW_STRING_BOUNDS_FALLBACK = 5,
    /* #300 sprite, model, decal: why each effect keeps its own material, so its draws do not merge (empty when shared). */
    LIBERA_DRAW_STRING_UNMERGED = 6
};
/* Lists of a draw. The MODEL_* lists are the model's after the Material pin merge. */
enum {
    LIBERA_DRAW_LIST_MATERIALS = 0, LIBERA_DRAW_LIST_TEXTURES = 1, LIBERA_DRAW_LIST_INPUTS = 2,
    LIBERA_DRAW_LIST_MODEL_MATERIALS = 3, LIBERA_DRAW_LIST_MODEL_TEXTURES = 4, LIBERA_DRAW_LIST_MODEL_INPUTS = 5,
    LIBERA_DRAW_LIST_SPRITE_ANIMATION = 6, /* doubles */
    LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS = 7, /* int32 */
    LIBERA_DRAW_LIST_RIBBON_POINTS = 8, /* LiberaRibbonPoint */
    LIBERA_DRAW_LIST_RIBBON_PROGRAM = 9, /* uint8: a Custom topology rule's LFTP bytes */
    /* #151 2b a CPU sprite's GPU program (liberafx/LbInteropCpuSpriteGpu.h): the Render-stage packet (uint8) and the
       CPU values it reads (LiberaCpuSpriteGpuInput). */
    LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET = 10,
    LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS = 11,
    /* #300 sprite, model: the material parameters of every instance (LiberaMaterialParameterBlock), contiguous in channels.
       draw_list_string part 0: a block's full name, empty when nothing names it. */
    LIBERA_DRAW_LIST_MATERIAL_PARAMETERS = 12
};

/* #300 four channels of every instance from `channel` (docs/design/shared-materials.md): the Render Graph's output row at
   offset, or value when offset is -1 or the row is not finite. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaMaterialParameterBlock {
    uint32_t channel;
    int32_t offset;
    float value[4];
} LiberaMaterialParameterBlock;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaRenderDescriptionInfo {
    uint32_t structSize;
    uint32_t drawCount;
    uint32_t sortGroupCount;
    int32_t sortGroupGlobalOrder[16];
} LiberaRenderDescriptionInfo;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawInfo {
    uint32_t structSize;
    uint32_t kind;  /* LIBERA_DRAW_* */
    uint8_t nodeId[16];
    uint32_t flags; /* LIBERA_DRAW_HAS_* */
    /* Target */
    uint32_t targetKind, slotBlend, sortGroup;
    int32_t globalOrder;
    uint32_t order;
    /* Bounds */
    uint32_t boundsMode, reserved0;
    double boundsPadding, boundsCenter[3], boundsExtent[3];
    /* Appearance */
    uint32_t blend;
    uint32_t spriteAnimationVersion, spriteAnimationPartCount;
    int32_t renderSlots[6]; /* Render Graph output offsets for the kind (see LbDrawDescription.h) */
    double drawScale;
    double textSize;
    float metaballIsoLevel, metaballVoxelSize;
    uint32_t metaballMaxGridResolution;
    uint32_t sortMode; /* #168 Sprite / Model: LiberaParticleSortMode (0 none, 1 view depth, 2 distance, 3 oldest first, 4 youngest first) */
    uint8_t drawMatrixRows[4][16];
    uint8_t proceduralTexture[16], proceduralMaterial[16], proceduralModel[16];
    double decalMaxAngle; /* #171 Decal: surfaces tilted further (degrees) from the box's Y Axis get no decal; 180 = all */
    /* #219 Sprite with the built-in default material: soft particle distance, camera fade start and length (metres;
       0 distance / length = that fade off). */
    double softDistance, cameraFadeStart, cameraFadeLength;
    /* #226 Sprite / Model: the sort method (0 exact, 1 cells, 2 buckets) and its resolution (cells per axis 2..8,
       buckets 16..512; 0 for exact). */
    uint32_t sortMethod, sortResolution;
    /* #285 why the draw depends on the camera that draws it (LIBERA_VIEW_DEPENDENT_* bits); 0 = evaluate once per step
       and share between cameras, else evaluate once per camera that draws it (docs/design/camera-views.md). */
    uint32_t viewDependent, reserved1;
} LiberaDrawInfo;

enum {
    LIBERA_VIEW_DEPENDENT_VIEW_ROWS = 1,
    LIBERA_VIEW_DEPENDENT_PROJECTION = 2,
    LIBERA_VIEW_DEPENDENT_SORT = 4,
    LIBERA_VIEW_DEPENDENT_RIBBON_FACING = 8
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawInput {
    uint32_t structSize;
    uint32_t width, sourceComponent;
    uint32_t hasSource, hasParameter, parameterVector;
    uint8_t source[16];
    double defaults[4];
    int32_t parameterSlot, parameterAssociation, parameterIndex, reserved;
} LiberaDrawInput;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaDrawResource {
    uint32_t structSize;
    int32_t slot, association, index; /* materials: slot only */
} LiberaDrawResource;

/* A ribbon's geometry settings (the definition the libera_ribbon_* calls take). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawRibbon {
    uint32_t structSize;
    uint32_t history, particles, crossRibbon, capacity, hasSourceDrawRows;
    int32_t field; /* Field index, kLbPointSetTopologySource + Point Set index, or -1 */
    uint32_t loop; /* #186: 1 closes every strip (LIBERA_RIBBON_STRIP_CLOSED) */
    double maxAge;
    uint8_t source[16];
    uint8_t sourceDrawRows[4][16];
    LiberaRibbonOptions options;
    LiberaRibbonTopologyDesc topology;
} LiberaDrawRibbon;

/* Reads a render configuration. includePreview keeps preview-only debug draws. On failure *outDescription is 0 and,
   when message is given, the reason (UTF-8, NUL-terminated, truncated to capacity) is written there. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_describe(
    const uint8_t* json, uint64_t byteCount, uint32_t includePreview, LiberaRenderDescriptionHandle* outDescription,
    char* message, uint64_t messageCapacity);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_render_description_destroy(LiberaRenderDescriptionHandle description);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_info(
    LiberaRenderDescriptionHandle description, LiberaRenderDescriptionInfo* info);
/* The scope's Render View name ("Game" unless the scope names another). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_render_view(
    LiberaRenderDescriptionHandle description, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawInfo* info);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_string(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t which, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);
/* The Render Graph as LFRG bytes (libera_render_graph_create takes them); 0 bytes when the draw has none. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_render_graph(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);
/* The number of entries in a LIBERA_DRAW_LIST_* list. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_list_count(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t* outCount);
/* LIBERA_DRAW_LIST_*INPUTS entries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_input(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t index, LiberaDrawInput* input);
/* LIBERA_DRAW_LIST_*MATERIALS / *TEXTURES entries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_resource(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t index, LiberaDrawResource* resource);
/* The names and paths of list entries: an input's id (part 0) or its material parameter name (part 1); a material's
   path (part 0); a texture's name (part 0) or path (part 1). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_list_string(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, uint32_t index, uint32_t part,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* Numeric lists: LIBERA_DRAW_LIST_SPRITE_ANIMATION (double), MATERIAL_CUSTOM_SLOTS (int32), RIBBON_POINTS
   (LiberaRibbonPoint), RIBBON_PROGRAM (uint8), CPU_SPRITE_GPU_PACKET (uint8), CPU_SPRITE_GPU_INPUTS
   (LiberaCpuSpriteGpuInput), MATERIAL_PARAMETERS (LiberaMaterialParameterBlock). capacity counts elements; *outCount is the list length. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_values(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, void* destination, uint64_t capacity,
    uint64_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_ribbon(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawRibbon* ribbon);

/* #146/#185 quality and LOD of draws (docs/design/quality-lod.md, liberafx/LbDrawLevels.h). The scope's LOD bands at a
   tier (increasing metres; band i covers [bands[i-1], bands[i]), band 0 from 0) and the hysteresis fraction. Query with
   destination NULL / capacity 0 for the count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_bands(
    LiberaRenderDescriptionHandle description, uint32_t tier, double* destination, uint64_t capacity, uint64_t* outCount,
    double* outHysteresis);
/* #146: the project's default tier (0..4) baked into the drawLevels: the tier to choose bands with while the game
   provides none (2 = High when the project keeps the built-in default, and without drawLevels). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_default_tier(
    LiberaRenderDescriptionHandle description, uint32_t* outTier);
/* The number of quality / LOD entries of the description's drawLevels (0 = everything draws everywhere). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_count(
    LiberaRenderDescriptionHandle description, uint32_t* outCount);
/* A draw's levels entry (its target's "levels"; LIBERA_LOD_NO_LEVELS = draws everywhere). GPU renderer bindings carry
   the same "levels" in their target, read by the adapter. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_levels_entry(
    LiberaRenderDescriptionHandle description, uint32_t index, int32_t* outEntry);
/* Whether a draw with this levels entry draws at tier 0..4 and band (LIBERA_LOD_BEYOND_BANDS past the last band), and
   whether it is limited at that tier at all (0 = draws at every distance, so no per-view work is needed). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level(
    LiberaRenderDescriptionHandle description, int32_t entry, uint32_t tier, int32_t band, uint8_t* outEnabled,
    uint8_t* outLimited);
enum { LIBERA_LOD_NO_LEVELS = -1, LIBERA_LOD_BEYOND_BANDS = -1, LIBERA_LOD_NO_PREVIOUS_BAND = -2 };
/* The band of a distance with hysteresis: previous = the view's band last frame (LIBERA_LOD_NO_PREVIOUS_BAND for a new
   view). Engines keep previous per (instance, view). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lod_band_for(const double* bands, uint32_t count,
    double distance, int32_t previous, double hysteresis, int32_t* outBand);

/* #249 LOD transition window (docs/design/quality-lod.md §8.2). One (instance, view)'s band and window; a new view starts
   with band = fromBand = LIBERA_LOD_NO_PREVIOUS_BAND (the first step takes the band without hysteresis or window). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLodViewState {
    int32_t band;
    int32_t fromBand;
    double elapsed; /* seconds since the band changed; 1e30 while no window runs */
} LiberaLodViewState;
/* The scope's window in seconds (0 = instant; 0.5 without drawLevels). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_transition(
    LiberaRenderDescriptionHandle description, double* outSeconds);
/* Steps a view's state by deltaSeconds: the band with hysteresis, and a window from the band it left (a change back
   inside the window reverses it). *outBand (may be NULL) = the new band. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lod_view_step(const double* bands, uint32_t count,
    double distance, double hysteresis, double deltaSeconds, double window, LiberaLodViewState* state, int32_t* outBand);
/* What a draw with this entry does in that view: *outDrawn (on in the band, or going out inside the window) and
   outFade = fade (1 = fully shown), progress 0..1, direction (+1 in, -1 out, 0), 0 — the values
   the engine gives the draw's material (quality-lod.md §8.2.9). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_transition(
    LiberaRenderDescriptionHandle description, int32_t entry, uint32_t tier, const LiberaLodViewState* state,
    double window, uint8_t* outDrawn, double outFade[4]);
/* #249 per-view LOD Fade: groups the views that draw one draw by the LOD Fade they see (fades = count × (fade,
   progress, direction), in view order). outVariants[count] = each view's group; outValues = up to
   LIBERA_LOD_MAX_FADE_VARIANTS × 3 group values; *outCount = groups (0 for no views). Each group needs a submission
   of its own; they share the render data. */
#define LIBERA_LOD_MAX_FADE_VARIANTS 4u
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_lod_fade_group(const double* fades, uint32_t count,
    uint32_t* outVariants, double* outValues, uint32_t* outCount);

#ifdef __cplusplus
}
#endif
#endif
