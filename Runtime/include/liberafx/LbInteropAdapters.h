#ifndef LIBERAFX_INTEROP_ADAPTERS_H
#define LIBERAFX_INTEROP_ADAPTERS_H

/* #139 render adapters through the C ABI: Core builds the geometry an engine uploads, from a render description
   (liberafx/LbInteropDrawDescription.h) and a playing host. The C views of liberafx/host/LbRibbonAdapter.h
   (ribbon_adapter::Geometry) and liberafx/host/LbProceduralAdapter.h (procedural_adapter::Resource).

   One adapter per drawn scope (the root, or one child instance) and per draw or resource. Owner thread of the host.
   Arrays returned by pointer stay valid until the adapter's next update or release. */

#include "liberafx/LbInteropDrawDescription.h"
#include "liberafx/LbProceduralModel.h"
#include "liberafx/LbProceduralPixel.h"
#include "liberafx/LbTopologyCompute.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The scope an adapter reads: kind 0 the root (container and instance ignored), 1 a child instance. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaAdapterScope {
    uint32_t kind, reserved;
    uint8_t container[16];
    uint64_t instance;
} LiberaAdapterScope;

/* ---- Ribbon (a LIBERA_DRAW_RIBBON draw) ---- */

typedef struct LiberaRibbonAdapter* LiberaRibbonAdapterHandle;

/* The drawing camera in the ribbon's own space: position, back (unit direction toward the viewer, -Forward) and the
   effect-space RenderProjection (libera_render_projection_from_host; {0,0,0,0} is not valid). */
typedef struct LiberaRibbonCamera {
    uint32_t structSize, reserved;
    float position[3];
    float back[3];
    double projection[4];
} LiberaRibbonCamera;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_create(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaRibbonAdapterHandle* outAdapter);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_ribbon_adapter_destroy(LiberaRibbonAdapterHandle adapter);
/* Seek, reuse or a restarted system: forgets trail history and topology state. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_reset(LiberaRibbonAdapterHandle adapter);
/* Reads the ribbon's inputs (and its particle system or Field for particle / Field topologies) from the host's scope
   at the host's current state and rebuilds the strip. Quality follows the host's quality tier. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_update(LiberaRibbonAdapterHandle adapter,
    LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time, const LiberaRibbonCamera* camera);
/* The strip built by the last update: counts.vertices vertices and counts.indices triangle indices. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_geometry(LiberaRibbonAdapterHandle adapter,
    const LiberaSpriteVertex** outVertices, const uint32_t** outIndices, LiberaRibbonCounts* outCounts);

/* #258 (#249 per-view LOD Fade, quality-lod.md §8.2.8). set_lod_fade: the LOD Fade (fade, progress, direction, 0) the
   ribbon's Render Graph reads from the next update on (fully shown until set); pass the value of the view that shows the
   ribbon most. reads_lod_fade: whether the Render Graph reads it at all (only then do other views need a variant).
   build_variant: the last update's strip again, its Render Graph reading another LOD Fade, for another group of views;
   slot 0 .. LIBERA_LOD_MAX_FADE_VARIANTS - 2, valid until that slot is built again, the adapter is updated or destroyed.
   INVALID_ARGUMENT when the last update built no strip or the ribbon has no Render Graph (draw the shared strip).
   #254 set_build_mesh: 0 = the next updates keep Trail history and the topology running but build no strip (counts 0),
   for a ribbon no view draws; 1 (the default) builds again. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_lod_fade(LiberaRibbonAdapterHandle adapter,
    const double fade[4]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_reads_lod_fade(LiberaRibbonAdapterHandle adapter,
    uint8_t* outReads);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_variant(LiberaRibbonAdapterHandle adapter,
    uint32_t slot, const double fade[4], const LiberaSpriteVertex** outVertices, const uint32_t** outIndices,
    LiberaRibbonCounts* outCounts);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_build_mesh(LiberaRibbonAdapterHandle adapter,
    uint8_t build);

/* #88 Topology backend (docs/design/topology-backend.md). A particle (or Field) topology follows the host's
   LiberaSpawnableHostOptions::topologyBackend. With ComputeOnly the adapter runs the topology through the engine's
   executor (set it once after create; NULL removes it). Without an executor, or when compute cannot give the same
   result, the CPU builds it and the status says why. Owner thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_topology_compute(
    LiberaRibbonAdapterHandle adapter, const LiberaTopologyComputeExecutor* executor);
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaTopologyStatus {
    uint32_t structSize;
    uint32_t backend;       /* the host's LIBERA_TOPOLOGY_BACKEND_* as of the last update */
    uint32_t lastOnCompute; /* 1: the last update ran on the compute kernels */
    uint32_t fallback;      /* LIBERA_TOPOLOGY_FALLBACK_* of the last update (ComputeOnly only) */
    uint64_t computeUpdates, cpuUpdates;
} LiberaTopologyStatus;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_topology_status(
    LiberaRibbonAdapterHandle adapter, LiberaTopologyStatus* outStatus);
/* The host's topology backend (LiberaSpawnableHostOptions::topologyBackend). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_topology_backend(
    LiberaSpawnableHostHandle host, uint32_t* outBackend);

/* ---- Procedural resources (Procedural Model, Texture and Material nodes) ---- */

typedef struct LiberaProceduralAdapter* LiberaProceduralAdapterHandle;

enum { LIBERA_PROCEDURAL_KIND_MODEL = 0, LIBERA_PROCEDURAL_KIND_TEXTURE = 1, LIBERA_PROCEDURAL_KIND_MATERIAL = 2 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProceduralResource {
    uint32_t structSize;
    uint32_t kind;                 /* LIBERA_PROCEDURAL_KIND_* */
    uint8_t nodeId[16];
    uint32_t resolution, blend;    /* texture and material resolution; material blend */
    uint32_t doubleSided;
    float emission;
    uint32_t textureMask;          /* material texture slots in use */
    uint32_t inputCount;
    uint8_t textureProducers[4][16]; /* the Procedural Texture resource feeding each material slot */
    uint32_t constant;             /* 1: its output never changes (no connected input, no animation, constant
                                      textures): it has an identity and needs one update only */
    uint32_t reserved;
    uint64_t retainedBytes;        /* what the evaluated model or the output texture keeps; a configuration's
                                      resources keep at most 64 MiB together */
} LiberaProceduralResource;

/* The procedural resources of a render configuration, in order (Core reads and checks them in libera_render_describe:
   docs/design/custom-engine-core.md). Draws name them by node id (LiberaDrawInfo proceduralModel / proceduralTexture /
   proceduralMaterial); compare nodeId to find one. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_count(
    LiberaRenderDescriptionHandle description, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralResource* outResource);
/* A constant resource's identity: equal bytes mean equal output, so engines may share one GPU result between effects.
   A material's identity includes its textures'. Empty (count 0) when the resource reads a connected input. Usual copy
   rule: destination NULL / capacity 0 queries the byte count. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_procedural_identity(
    LiberaRenderDescriptionHandle description, uint32_t index, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount);

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_create(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaProceduralAdapterHandle* outAdapter);
LIBERA_INTEROP_API void LIBERA_INTEROP_CALL libera_procedural_adapter_destroy(LiberaProceduralAdapterHandle adapter);
/* Reads the resource's inputs from the host's scope; *outDirty is 1 when the output changed (always on the first
   update): re-upload the model or re-render the texture then. host 0 / scope NULL: inputs keep their defaults. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_update(
    LiberaProceduralAdapterHandle adapter, LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, double time,
    uint32_t* outDirty);
/* Model resources: the evaluated mesh. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_model(
    LiberaProceduralAdapterHandle adapter, LiberaProceduralModelView* outView);
/* Texture and material resources: the pixel program and its operations with this update's values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(
    LiberaProceduralAdapterHandle adapter, const LiberaProceduralPixelProgram** outProgram,
    const LiberaProceduralPixelOperation** outOperations, uint32_t* outOperationCount);

#ifdef __cplusplus
}
#endif

#endif
