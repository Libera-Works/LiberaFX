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

/* #285 (docs/design/camera-views.md, "Per-view evaluation"): the last update's strip again for another camera: it faces
   that camera and its Render Graph reads it. Trail history and the topology do not move. Only a draw whose
   viewDependent is not 0 needs it, once per further camera that draws it. slot 0 .. LIBERA_RIBBON_MAX_FURTHER_VIEWS - 1,
   valid until that slot is built again, the adapter is updated or destroyed. INVALID_ARGUMENT when the last update
   built no strip.
   #254 set_build_mesh: 0 = the next updates keep Trail history and the topology running but build no strip (counts 0),
   for a ribbon no view draws; 1 (the default) builds again. */
#define LIBERA_RIBBON_MAX_FURTHER_VIEWS 15u
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_build_view(LiberaRibbonAdapterHandle adapter,
    uint32_t slot, const LiberaRibbonCamera* camera, const LiberaSpriteVertex** outVertices, const uint32_t** outIndices,
    LiberaRibbonCounts* outCounts);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_build_mesh(LiberaRibbonAdapterHandle adapter,
    uint8_t build);

/* #341 (docs/design/ribbon-materials.md): what the ribbon's Procedural Material reads of the particles it joins.
   set_particle_values 1: the next updates (and build_view) also give the particle values, and then every quad has four
   vertices of its own (A left, A right, B left, B right). Without effect on a ribbon whose material reads none, so a host
   that draws Procedural Materials in the strip's pixels always sets it. 0 is the default.
   particle_values: slot LIBERA_RIBBON_OWN_STRIP the last update's, else that of build_view. rowCount LiberaParticle-
   MaterialValues (standard[4] normalized age, age, life, random; color[4]; custom[16]) and, per row, extraCount further
   custom floats; vertexRows two floats per vertex: the row its segment starts at and the place along the segment, 0 to 1
   (the segment ends at the next row). rowCount 0 when there are none. */
#define LIBERA_RIBBON_OWN_STRIP 0xFFFFFFFFu
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaRibbonParticleValues {
    uint32_t structSize, rowCount, extraCount, vertexCount;
    const LiberaParticleMaterialValues* values;
    const float* extra;
    const float* vertexRows;
} LiberaRibbonParticleValues;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_set_particle_values(
    LiberaRibbonAdapterHandle adapter, uint8_t enabled);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_ribbon_adapter_particle_values(
    LiberaRibbonAdapterHandle adapter, uint32_t slot, LiberaRibbonParticleValues* outValues);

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
/* Opaque and masked materials write depth and belong to the opaque scene; opaque ignores opacity. */
enum { LIBERA_PROCEDURAL_BLEND_ALPHA = 0, LIBERA_PROCEDURAL_BLEND_ADDITIVE = 1, LIBERA_PROCEDURAL_BLEND_OPAQUE = 2,
    LIBERA_PROCEDURAL_BLEND_MASKED = 3 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaProceduralResource {
    uint32_t structSize;
    uint32_t kind;                 /* LIBERA_PROCEDURAL_KIND_* */
    uint8_t nodeId[16];
    uint32_t resolution, blend;    /* texture and material resolution; material blend: LIBERA_PROCEDURAL_BLEND_* */
    uint32_t doubleSided;
    float emission;
    uint32_t textureMask;          /* material texture slots in use */
    uint32_t inputCount;
    uint8_t textureProducers[4][16]; /* the Procedural Texture resource feeding each material slot */
    uint32_t constant;             /* 1: its output never changes (no connected input, no animation, constant
                                      textures): it has an identity and needs one update only */
    float cutoff;                  /* a masked material draws a pixel where its opacity is this or more */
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
/* Model resources: the evaluated mesh. A model that copies its geometry to the points of a Point Set is empty (0 vertices,
   LIBERA_OK) until the host's scope has them; then an update says dirty once and the mesh has its size. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_model(
    LiberaProceduralAdapterHandle adapter, LiberaProceduralModelView* outView);
/* Why a model is not drawn, as UTF-8 text without a terminator for the engine's log: its Point Set has no points yet, or
   too many. Each text is given once; *outByteCount is 0 when there is none. Usual copy rule: capacity 0 queries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_message(
    LiberaProceduralAdapterHandle adapter, char* destination, uint64_t capacity, uint64_t* outByteCount);
/* Texture and material resources: the pixel program and its operations with this update's values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_adapter_pixel(
    LiberaProceduralAdapterHandle adapter, const LiberaProceduralPixelProgram** outProgram,
    const LiberaProceduralPixelOperation** outOperations, uint32_t* outOperationCount);

#ifdef __cplusplus
}
#endif

#endif
