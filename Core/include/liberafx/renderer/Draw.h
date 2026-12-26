#ifndef LIBERAFX_RENDERER_DRAW_H
#define LIBERAFX_RENDERER_DRAW_H

/* LIBERA FX C interface: What every renderer shares: draw descriptions, LOD and levels, visibility, Render Views, draw bounds, post process. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* #526 What effects ask of the engine's post process (docs/design/post-process.md §2, §3): their Output Properties
   "PostProcess.<module>.<parameter>". A module is one change of the screen, one material of the engine; its number never changes, and a
   later version can add some. */
enum {
    LIBERA_POST_PROCESS_DISTORTION = 1,           /* no values: what it reads is the render target slot "Distortion" */
    LIBERA_POST_PROCESS_RADIAL_BLUR = 2,          /* strength (0 to 1), centre u, v (0 to 1 over the view, v down) */
    LIBERA_POST_PROCESS_CHROMATIC_ABERRATION = 3, /* strength (part of the screen's width) */
    LIBERA_POST_PROCESS_NEGATIVE = 4,             /* strength (0 to 1) */
    LIBERA_POST_PROCESS_VIGNETTE = 5,             /* strength (0 to 1) */
    LIBERA_POST_PROCESS_FLASH = 6,                /* red, green, blue (linear, added) */
    LIBERA_POST_PROCESS_MODULES = 6
};
typedef struct LiberaPostProcessModule {
    uint32_t module;  /* LIBERA_POST_PROCESS_* */
    int32_t priority;
    uint32_t mode;    /* 0 Blend, 1 Override */
    float weight;     /* after the falloffs */
    float values[8];  /* in the order above, then zeros */
} LiberaPostProcessModule;
/* One entry for each module that this effect gives a value, as one drawing camera sees it, in host convention: cameraToWorld row-major with
   columns Right, Up, Forward and Position in host world and units; projection as for libera_render_graph_set_view but with the
   orthographic height and near in host units (the host's coordinate basis converts them).
   *count is always set; LIBERA_INSUFFICIENT_WORK when capacity is smaller (nothing written). LIBERA_POST_PROCESS_MODULES are enough. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_post_process_modules(
    LiberaSpawnableHostHandle host, const double cameraToWorld[16], const double projection[4],
    LiberaPostProcessModule* entries, uint32_t capacity, uint32_t* count);
/* Merges the entries of every effect in view. weights (null: all 1): the game's, for each module at its number - 1. Writes only the
   modules that change something, by number, with weight 1; *mergedCount 0: nothing to draw. Room as above. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_post_process_merge_modules(
    const LiberaPostProcessModule* entries, uint32_t count, const float* weights, uint32_t weightCount,
    LiberaPostProcessModule* merged, uint32_t capacity, uint32_t* mergedCount);

typedef struct LiberaRenderDescription* LiberaRenderDescriptionHandle;
enum { LIBERA_DRAW_TARGET_FRAMEBUFFER = 0, LIBERA_DRAW_TARGET_RENDER_TEXTURE = 1 };
enum { LIBERA_DRAW_SLOT_BLEND_SLOT = 0, LIBERA_DRAW_SLOT_BLEND_ADD = 1, LIBERA_DRAW_SLOT_BLEND_MAX = 2,
    LIBERA_DRAW_SLOT_BLEND_ALPHA = 3, LIBERA_DRAW_SLOT_BLEND_MULTIPLY = 4 };
enum { LIBERA_DRAW_BOUNDS_AUTO = 0, LIBERA_DRAW_BOUNDS_FIXED = 1, LIBERA_DRAW_BOUNDS_CAMERA = 2 };
/* Which optional parts a draw has (LiberaDrawInfo.flags). */
enum {
    LIBERA_DRAW_HAS_DRAW_MATRIX = 1u << 0,
    LIBERA_DRAW_HAS_SPRITE_ANIMATION = 1u << 1,
    LIBERA_DRAW_HAS_PROCEDURAL_TEXTURE = 1u << 2,
    LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL = 1u << 3,
    LIBERA_DRAW_HAS_PROCEDURAL_MODEL = 1u << 4,
    LIBERA_DRAW_FRAME_BLEND = 1u << 5,
    /* 1u << 6 is free */
    LIBERA_DRAW_HAS_RENDER_GRAPH = 1u << 7
};
/* Strings of a draw (libera_render_description_draw_string). */
enum {
    LIBERA_DRAW_STRING_MATERIAL = 0,    /* sprite material, ribbon asset, debug model asset */
    LIBERA_DRAW_STRING_TARGET_SLOT = 1, /* render-texture slot name */
    LIBERA_DRAW_STRING_TEXT = 2,        /* debug text */
    LIBERA_DRAW_STRING_MODEL_ASSET = 3, /* the model a Model renderer draws */
    /* #151 2b CPU sprites (liberafx/Renderer.h): why the sprite has no GPU program, and why its Auto
       bounds cannot come from the CPU positions (empty when they can). */
    LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK = 4,
    LIBERA_DRAW_STRING_BOUNDS_FALLBACK = 5,
    /* #300 sprite, model, decal: why each effect keeps its own material, so its draws do not merge (empty when shared). */
    LIBERA_DRAW_STRING_UNMERGED = 6,
    /* #302 a project's renderer: its full name, "studio.renderers.fx/Shockwave" (empty for every other kind). */
    LIBERA_DRAW_STRING_RENDERER = 7
};
/* Lists of a draw. The MODEL_* lists are the model's after the Material pin merge. */
enum {
    LIBERA_DRAW_LIST_MATERIALS = 0, LIBERA_DRAW_LIST_TEXTURES = 1, LIBERA_DRAW_LIST_INPUTS = 2,
    LIBERA_DRAW_LIST_MODEL_MATERIALS = 3, LIBERA_DRAW_LIST_MODEL_TEXTURES = 4, LIBERA_DRAW_LIST_MODEL_INPUTS = 5,
    LIBERA_DRAW_LIST_SPRITE_ANIMATION = 6, /* doubles */
    LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS = 7, /* int32 */
    LIBERA_DRAW_LIST_RIBBON_POINTS = 8, /* LiberaRibbonPoint */
    LIBERA_DRAW_LIST_RIBBON_PROGRAM = 9, /* uint8: a Custom topology rule's LFTP bytes */
    /* #151 2b a CPU sprite's GPU program (liberafx/Renderer.h): the Render-stage packet (uint8) and the
       CPU values it reads (LiberaCpuSpriteGpuInput). */
    LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET = 10,
    LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS = 11,
    /* #300 sprite, model: the material parameters of every instance (LiberaMaterialParameterBlock), contiguous in channels.
       draw_list_string part 0: a block's full name, empty when nothing names it. */
    LIBERA_DRAW_LIST_MATERIAL_PARAMETERS = 12,
    /* #302 a project's renderer: its card's own parameters (LiberaRendererValue). draw_list_string part 0: the id,
       part 1: the text of a string value. */
    LIBERA_DRAW_LIST_RENDERER_VALUES = 13
};

/* #300 four channels of every instance from `channel` (docs/design/shared-materials.md): the Render Graph's output row at
   offset, or value when offset is -1 or the row is not finite. Channels 24 and 28 with an offset are the world ports (#375,
   docs/design/material-axes.md): three numbers of the row, which the host turns from the effect's axes into its own, those
   of channel 24 (World Offset) also from metres into its units. No other block is converted. use says what the block is, so
   a host never compares channels: LIBERA_MATERIAL_PARAMETER_ANIMATION is one number, the place in a Vertex Animation (0 to
   1), for the third float; the others are 0. */
enum {
    LIBERA_MATERIAL_PARAMETER_VALUE = 0, LIBERA_MATERIAL_PARAMETER_WORLD_OFFSET = 1,
    LIBERA_MATERIAL_PARAMETER_WORLD_DIRECTION = 2, LIBERA_MATERIAL_PARAMETER_ANIMATION = 3
};
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaMaterialParameterBlock {
    uint32_t channel;
    int32_t offset;
    float value[4];
    uint32_t use; /* LIBERA_MATERIAL_PARAMETER_* */
} LiberaMaterialParameterBlock;

/* #574 the constants of the shared kernel gpu-instance-parameters (Core/Shared/Shaders/GpuInstanceParameters), which writes
   the blocks of every instance: 752 bytes, laid out as a constant buffer. A host uploads them and starts the kernel:
   WriteWorld when a block's use is a world port, else Write; (particles * parts + 63) / 64 groups. */
#define LIBERA_MATERIAL_PARAMETER_MAX_BLOCKS 36u
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaMaterialParameterConstants {
    uint32_t capacity, outputStride, blocks, base;
    uint32_t info[4];
    uint32_t offsets[LIBERA_MATERIAL_PARAMETER_MAX_BLOCKS];
    float values[LIBERA_MATERIAL_PARAMETER_MAX_BLOCKS][4];
} LiberaMaterialParameterConstants;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaMaterialParameterPass {
    uint32_t structSize;
    uint32_t particles;    /* rows of the Render Graph's output that the draw may show */
    uint32_t outputStride; /* floats of one row */
    uint32_t parts;        /* instances of a particle */
    uint32_t partMajor;    /* 1: the instances lie part by part (CPU sprites), 0: particle by particle */
    uint32_t ordered;      /* 1: a table names the drawn slots */
    int32_t colorOffset;   /* 0 or more: one more block before the others, the four numbers there (a model's colour); else -1 */
    /* For the world ports: how the host's x, y and z (rows) come from the effect's axes, times the host's units in a metre. */
    float effectToHost[9];
} LiberaMaterialParameterPass;
/* blocks: the draw's list LIBERA_DRAW_LIST_MATERIAL_PARAMETERS or the GPU renderer's, unchanged. Reads nothing else. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_material_parameter_constants(
    const LiberaMaterialParameterPass* pass, const LiberaMaterialParameterBlock* blocks, uint32_t blockCount,
    LiberaMaterialParameterConstants* constants);

/* #302 one parameter of a project's renderer, constant for the draw. */
enum { LIBERA_RENDERER_VALUE_FLOAT = 0, LIBERA_RENDERER_VALUE_INT = 1, LIBERA_RENDERER_VALUE_BOOL = 2, LIBERA_RENDERER_VALUE_STRING = 3 };
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRendererValue {
    uint32_t type;  /* LIBERA_RENDERER_VALUE_* */
    uint32_t width; /* 1..4 numbers; 0 for a string */
    double value[4]; /* bool: 0 or 1 */
} LiberaRendererValue;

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
    uint8_t rendererType[16]; /* #302 LIBERA_DRAW_PROJECT: the typeId its code registers with; else zeros */
    uint32_t lightType, maxLights; /* #150 LIBERA_DRAW_LIGHT: 0 fake, 1 engine; how many particles may be engine lights */
    /* The CPU Particle or Direct Draw whose particles the draw shows: the nodeId of the particle count and read calls. Several
       draws may share it, while nodeId is each draw's own. Zeros for a ribbon and a scene node. */
    uint8_t systemNodeId[16];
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

/* Reads a render configuration. includePreview keeps preview-only debug draws. On failure *outDescription is 0 and,
   when message is given, the reason (UTF-8, NUL-terminated, truncated to capacity) is written there.
   featureLevel: libera_spawnable_host_feature_level of the effect that plays (#391). What is switched off at that level is not in the
   description, so nothing has to be prepared for it; ask again when the level has changed. 0 describes everything. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_describe(
    const uint8_t* json, uint64_t byteCount, uint32_t includePreview, uint32_t featureLevel, LiberaRenderDescriptionHandle* outDescription,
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
   (LiberaCpuSpriteGpuInput), MATERIAL_PARAMETERS (LiberaMaterialParameterBlock), RENDERER_VALUES (LiberaRendererValue). capacity counts elements; *outCount is the list length. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_values(
    LiberaRenderDescriptionHandle description, uint32_t draw, uint32_t list, void* destination, uint64_t capacity,
    uint64_t* outCount);

/* #146/#185 quality and LOD of draws (docs/design/quality-lod.md, liberafx/engine/Renderer/LbDrawLevels.h). The scope's LOD bands at a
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
/* #391: the Feature Levels that the entry is off at: bit l - 1 for level l; 0 for an entry out of range. For an engine whose
   renderer can change while an effect plays: it describes the draws with featureLevel 0 and leaves them out itself. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_off_at(
    LiberaRenderDescriptionHandle description, int32_t entry, uint32_t* outFeatureLevels);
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

/* The scope an adapter reads: kind 0 the root (container and instance ignored), 1 a child instance. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaAdapterScope {
    uint32_t kind, reserved;
    uint8_t container[16];
    uint64_t instance;
} LiberaAdapterScope;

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

/* Draw placement (liberafx/engine/Renderer/LbDrawPlacement.h). Draws of one Sort Group stack by rank, 1 mm toward the viewer
   per rank (in host units: rank * 0.001 * unitsPerMetre). The bounds box of a draw in its instance's local space,
   with the host's axes and units per metre in axes (row-major, column vectors, no place): mode / padding / center / extent as
   the draw description gives them (0 Auto: measured grown by padding; 1 Fixed: the box in owner's frame; 2 Camera: the box with
   world axes around each of cameraCount places, x y z each). Boxes are {minX, minY, minZ, maxX, maxY, maxZ}. No state, any thread.
   LIBERA_INVALID_ARGUMENT when instance is singular, no camera has a place, or the box is not finite. */
enum { LIBERA_SORT_STACK_MICROMETRES = 1000 };
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_draw_bounds_resolve(
    uint32_t mode, double padding, const double center[3], const double extent[3], const double axes[16], const double owner[16],
    const double* cameras, uint32_t cameraCount, const double instance[16], const double measured[6], double out[6]);

/* What an editor's preview measured of a GPU draw (docs/design/bounds.md, "What the preview measures"): the union of everything
   that it drew, in the space of its Bounds, and the same around the camera's place at each time. Zeros before the first add. */
typedef struct LiberaDrawnBoxSeen
{
    uint32_t any;      /* 0: nothing was drawn yet */
    uint32_t reserved;
    double min[3], max[3], nearMin[3], nearMax[3];
} LiberaDrawnBoxSeen;
/* Adds the box in the six words of the kernels gpu-draw-box and gpu-strip-box, seen from camera (in the box's space).
   Words of a draw that drew nothing add nothing. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_drawn_box_add(LiberaDrawnBoxSeen* seen, const uint32_t words[6],
    const double camera[3]);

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

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_RENDERER_DRAW_H */
