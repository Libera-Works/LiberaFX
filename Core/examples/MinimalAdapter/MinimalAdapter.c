/* The smallest LIBERA FX adapter (#139, docs/site/custom-engine.md): plays an exported package with no engine,
   through the C ABI alone, and writes what an engine would act on as a text log.

   It is the first step of an engine integration (every call an engine makes, in order, with no engine code around
   it) and the base for parity checks: the log of a package is deterministic, so a change in Core shows up as a
   change in the log (tests compare it with an expected log).

   Usage: liberafx_minimal_adapter <package.lfxp> [frames=120] [fps=60]
          liberafx_minimal_adapter --asset-override <asset.lfxp> <transferred.lfxp> [frames=30]
          liberafx_minimal_adapter --two-cameras <package.lfxp> [frames=30]

   Once per scope (the root and each template): the draws Core described from its render configuration, its
   procedural resources (the meshes and textures an engine builds) and its GPU payload (programs, renderers, fluids).

   Per frame, as an engine does it:
     1. Frame inputs: the Game camera and the owner transform (libera_frame_inputs_*). Core decides cuts, the Owner
        Matrix and discontinuities.
     2. libera_frame_inputs_advance: publish, advance with the QueueRejected retry, then drain the events.
     3. Drain: lifecycle events open and close render scopes; Game I/O events go to the game.
     4. Draw: each live scope's draws (described once from its render configuration) read their particles. An engine
        would fill its buffers here; this adapter logs the counts.

   --asset-override (#141, tune while playing): the game's asset and the editor's edited version of it. Before it
   creates a host from an asset, an engine asks Core for an override (libera_asset_override_copy_for_package); the
   editor's transfer registers one. Host A is created before the transfer and keeps the asset's package; host B is
   created after it and plays the transferred package; after the revoke, host C plays the asset again.

   --two-cameras (#285, split screen): simulate once, evaluate per camera. A draw whose viewDependent is 0 runs its Render
   Graph once and both cameras share the result; another one runs it once per camera (libera_render_graph_set_view, then
   evaluate, and the same view for libera_particle_sort). Logs the first particle's colour for each camera. */
/* Only the entries this adapter uses; liberafx/LiberaFX.h includes them all. */
#include "liberafx/Base.h"
#include "liberafx/Package.h"
#include "liberafx/Playback.h"
#include "liberafx/GameIo.h"
#include "liberafx/Particles.h"
#include "liberafx/Renderer.h"
#include "liberafx/Gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SCOPES 256
#define MAX_DRAWS 64

typedef struct Draws {
    uint8_t container[16]; /* all zero for the root */
    uint32_t count;
    LiberaDrawInfo info[MAX_DRAWS];
    LiberaRenderGraphHandle graph[MAX_DRAWS]; /* NULL: the draw has none */
} Draws;

typedef struct Scope {
    uint32_t root;
    uint8_t container[16];
    LiberaGeneratorInstance instance;
    const Draws* draws;
} Scope;

typedef struct Adapter {
    const char* name; /* NULL: one adapter, log lines without a prefix */
    LiberaSpawnableHostHandle host;
    double time;
    Draws* described;
    uint32_t describedCount;
    Scope scopes[MAX_SCOPES];
    uint32_t scopeCount;
    int failed;
} Adapter;

static const char* kindName(uint32_t kind)
{
    static const char* names[] = {"sprite", "model", "metaball", "ribbon", "debug-text", "debug-model", "decal"};
    return kind < sizeof(names) / sizeof(names[0]) ? names[kind] : "unknown";
}

/* The first four bytes of an id are enough to tell the nodes of one package apart in a log. */
static void shortId(const uint8_t id[16], char out[9])
{
    snprintf(out, 9, "%02x%02x%02x%02x", id[0], id[1], id[2], id[3]);
}

static int readFile(const char* path, uint8_t** bytes, uint64_t* size)
{
    FILE* file = fopen(path, "rb");
    long length;
    if (!file) return 0;
    if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }
    *bytes = (uint8_t*)malloc((size_t)length);
    *size = (uint64_t)length;
    if (!*bytes || fread(*bytes, 1, (size_t)length, file) != (size_t)length) {
        fclose(file);
        return 0;
    }
    fclose(file);
    return 1;
}

/* Copies one of a scope's payloads (the root when container is NULL); *bytes NULL and *size 0 when it has none. */
static int copyPayload(Adapter* adapter, const uint8_t* container, uint32_t kind, uint8_t** bytes, uint64_t* size)
{
    LiberaResult result = container
        ? libera_spawnable_host_copy_template_payload(adapter->host, container, kind, NULL, 0, size)
        : libera_spawnable_host_copy_root_payload(adapter->host, kind, NULL, 0, size);
    *bytes = NULL;
    if (result != LIBERA_OK && result != LIBERA_INSUFFICIENT_WORK) {
        *size = 0;
        return result == LIBERA_INVALID_ARGUMENT; /* a legacy package without root metadata */
    }
    if (*size == 0) return 1;
    *bytes = (uint8_t*)malloc((size_t)*size);
    if (!*bytes) return 0;
    result = container
        ? libera_spawnable_host_copy_template_payload(adapter->host, container, kind, *bytes, *size, size)
        : libera_spawnable_host_copy_root_payload(adapter->host, kind, *bytes, *size, size);
    return result == LIBERA_OK;
}

/* The procedural resources Core read from the render configuration: what an engine builds a mesh or texture for. */
static void logProcedural(LiberaRenderDescriptionHandle description)
{
    static const char* names[] = {"model", "texture", "material"};
    uint32_t count = 0, i, slot;
    char id[9], producer[9];
    libera_render_description_procedural_count(description, &count);
    for (i = 0; i < count; ++i) {
        LiberaProceduralResource resource;
        uint64_t identity = 0;
        memset(&resource, 0, sizeof(resource));
        resource.structSize = sizeof(resource);
        if (libera_render_description_procedural(description, i, &resource) != LIBERA_OK) continue;
        libera_render_description_procedural_identity(description, i, NULL, 0, &identity);
        shortId(resource.nodeId, id);
        printf("  procedural %u %s node=%s resolution=%u inputs=%u constant=%u identity=%llu bytes=%llu", i,
            resource.kind < 3 ? names[resource.kind] : "unknown", id, resource.resolution, resource.inputCount,
            resource.constant, (unsigned long long)identity, (unsigned long long)resource.retainedBytes);
        for (slot = 0; slot < resource.textureCount; ++slot) {
            static const uint8_t none[16] = {0};
            if (memcmp(resource.textureProducers[slot], none, 16) == 0) continue;
            shortId(resource.textureProducers[slot], producer);
            printf(" texture%u=%s%s", slot, producer, resource.textureOutputs[slot] == LIBERA_GPU_OUTPUT_DYE ? "(dye)"
                : resource.textureOutputs[slot] == LIBERA_GPU_OUTPUT_FIELD ? "(field)" : "");
        }
        printf("\n");
    }
}

/* The scope's GPU payload: the programs, renderers and fluids an engine dispatches and draws on the GPU. */
static int logGpu(const uint8_t* containers, uint64_t containerBytes, const uint8_t* programs, uint64_t programBytes,
    const uint8_t* render, uint64_t renderBytes, uint32_t level)
{
    static const char* renderers[] = {"sprite", "model", "metaball"};
    static const char* resources[] = {"texture2d", "scene-depth"};
    LiberaGpuPayloadHandle payload = 0;
    LiberaGpuPayloadInfo info;
    char message[256] = {0};
    char id[9];
    uint32_t p, r;
    if (containerBytes == 0 && programBytes == 0) return 1;
    if (libera_gpu_payload_read(containers, containerBytes, programs, programBytes, render, renderBytes, level, &payload,
            message, sizeof(message)) != LIBERA_OK) {
        printf("gpu payload failed: %s\n", message);
        return 0;
    }
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    libera_gpu_payload_info(payload, &info);
    printf("  gpu containers=%u programs=%u fluid2d=%u fluid3d=%u generated=%u\n", info.containerCount,
        info.programCount, info.fluid2DCount, info.fluid3DCount, info.generatedDrawBindingCount);
    for (p = 0; p < info.programCount; ++p) {
        LiberaGpuProgramInfo program;
        memset(&program, 0, sizeof(program));
        program.structSize = sizeof(program);
        if (libera_gpu_payload_program(payload, p, &program) != LIBERA_OK) continue;
        shortId(program.nodeId, id);
        printf("  gpu program %u node=%s capacity=%u renderers", p, id, program.capacity);
        for (r = 0; r < program.rendererCount; ++r) {
            LiberaGpuRendererInfo renderer;
            memset(&renderer, 0, sizeof(renderer));
            renderer.structSize = sizeof(renderer);
            libera_gpu_payload_renderer(payload, p, r, &renderer);
            printf(" %s", renderer.kind < 3 ? renderers[renderer.kind] : "unknown");
        }
        printf(" resources");
        for (r = 0; r < program.resourceCount; ++r) {
            LiberaGpuResourceInfo resource;
            memset(&resource, 0, sizeof(resource));
            resource.structSize = sizeof(resource);
            libera_gpu_payload_resource(payload, p, r, &resource);
            printf(" %s", resource.kind < 2 ? resources[resource.kind] : "unknown");
        }
        printf(" topology=%u\n", program.topologyDrawCount);
    }
    libera_gpu_payload_destroy(payload);
    return 1;
}

/* A draw's Render Graph evaluator: one per draw, kept as long as the draw. */
static LiberaRenderGraphHandle renderGraphOf(LiberaRenderDescriptionHandle description, uint32_t draw)
{
    LiberaRenderGraphHandle graph = NULL;
    uint64_t size = 0;
    uint8_t* bytes;
    libera_render_description_draw_render_graph(description, draw, NULL, 0, &size);
    if (size == 0 || !(bytes = (uint8_t*)malloc((size_t)size))) return NULL;
    if (libera_render_description_draw_render_graph(description, draw, bytes, size, &size) == LIBERA_OK)
        libera_render_graph_create(bytes, size, &graph);
    free(bytes);
    return graph;
}

/* Describes one scope (the root when container is NULL): its draws, procedural resources and GPU payload. */
static int describe(Adapter* adapter, const uint8_t* container, Draws* out)
{
    uint8_t *json = NULL, *containers = NULL, *programs = NULL;
    uint64_t size = 0, containerBytes = 0, programBytes = 0;
    LiberaRenderDescriptionHandle description = 0;
    LiberaRenderDescriptionInfo info;
    LiberaResult result = LIBERA_OK;
    char message[256] = {0};
    char id[9];
    uint32_t i, level = 0; /* of the renderer in use: what is off at it is left out (reportRenderer comes first) */
    int ok;
    memset(out, 0, sizeof(*out));
    libera_spawnable_host_feature_level(adapter->host, &level);
    if (container) memcpy(out->container, container, 16);
    ok = copyPayload(adapter, container, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, &json, &size) &&
        copyPayload(adapter, container, LIBERA_SPAWNABLE_GPU_CONTAINERS, &containers, &containerBytes) &&
        copyPayload(adapter, container, LIBERA_SPAWNABLE_GPU_PROGRAMS, &programs, &programBytes);
    if (ok && size > 0) result = libera_render_describe(json, size, 0, level, &description, message, sizeof(message));
    if (ok && result != LIBERA_OK) {
        printf("describe failed: %d %s\n", (int)result, message);
        ok = 0;
    }
    if (ok && description) {
        memset(&info, 0, sizeof(info));
        info.structSize = sizeof(info);
        libera_render_description_info(description, &info);
        out->count = info.drawCount < MAX_DRAWS ? info.drawCount : MAX_DRAWS;
        for (i = 0; i < out->count; ++i) {
            out->info[i].structSize = sizeof(LiberaDrawInfo);
            libera_render_description_draw(description, i, &out->info[i]);
            shortId(out->info[i].nodeId, id);
            printf("  draw %u %s node=%s target=%u group=%u order=%u bounds=%u\n", i,
                kindName(out->info[i].kind), id, out->info[i].targetKind, out->info[i].sortGroup, out->info[i].order,
                out->info[i].boundsMode);
            out->graph[i] = renderGraphOf(description, i);
        }
        logProcedural(description);
        libera_render_description_destroy(description);
    }
    if (ok) ok = logGpu(containers, containerBytes, programs, programBytes, json, size, level);
    free(json);
    free(containers);
    free(programs);
    return ok;
}

static const Draws* drawsOf(const Adapter* adapter, const uint8_t container[16])
{
    uint32_t i;
    for (i = 0; i < adapter->describedCount; ++i)
        if (memcmp(adapter->described[i].container, container, 16) == 0) return &adapter->described[i];
    return NULL;
}

static void closeScope(Adapter* adapter, const uint8_t container[16], LiberaGeneratorInstance instance)
{
    uint32_t i;
    for (i = 0; i < adapter->scopeCount; ++i) {
        Scope* scope = &adapter->scopes[i];
        if (!scope->root && scope->instance == instance && memcmp(scope->container, container, 16) == 0) {
            adapter->scopes[i] = adapter->scopes[--adapter->scopeCount];
            return;
        }
    }
}

/* Step 3: the engine side of a frame's events. */
static int32_t LIBERA_INTEROP_CALL drain(void* user)
{
    Adapter* adapter = (Adapter*)user;
    LiberaSpawnableHostEvent event;
    LiberaGameIoEvent io;
    uint32_t has = 1;
    char id[9];
    static const char* names[] = {"?", "spawn", "stop", "destroy", "signal", "force-terminated"};
    while (has) {
        if (libera_spawnable_host_next_event(adapter->host, &event, &has) != LIBERA_OK) {
            adapter->failed = 1;
            return 0;
        }
        if (!has) break;
        shortId(event.containerId, id);
        if (adapter->name) printf("%s ", adapter->name);
        printf("t=%.4f %s container=%s instance=%llu\n", adapter->time, event.kind <= 5 ? names[event.kind] : "?", id,
            (unsigned long long)event.instanceId);
        if (event.kind == LIBERA_SPAWNABLE_EVENT_SPAWN && adapter->scopeCount < MAX_SCOPES) {
            Scope* scope = &adapter->scopes[adapter->scopeCount++];
            scope->root = 0;
            memcpy(scope->container, event.containerId, 16);
            scope->instance = event.instanceId;
            scope->draws = drawsOf(adapter, event.containerId);
        } else if (event.kind == LIBERA_SPAWNABLE_EVENT_DESTROY || event.kind == LIBERA_SPAWNABLE_EVENT_FORCE_TERMINATED) {
            closeScope(adapter, event.containerId, event.instanceId);
        }
    }
    for (has = 1; has;) {
        if (libera_spawnable_host_next_game_io_event(adapter->host, &io, &has) != LIBERA_OK) {
            adapter->failed = 1;
            return 0;
        }
        if (has && adapter->name) printf("%s ", adapter->name);
        if (has) printf("t=%.4f game-io port=%u width=%u at=%.3f %.3f %.3f\n", adapter->time, io.portIndex, io.width,
            io.position[0], io.position[1], io.position[2]);
    }
    return 1;
}

/* Step 4: what each live scope draws. */
static void logDraws(const Adapter* adapter, uint32_t frame)
{
    uint32_t i, d;
    uint64_t active = 0;
    char id[9];
    libera_spawnable_host_active_count(adapter->host, &active);
    if (adapter->name) printf("%s ", adapter->name);
    printf("frame %u t=%.4f scopes=%u active=%llu", frame, adapter->time, adapter->scopeCount,
        (unsigned long long)active);
    for (i = 0; i < adapter->scopeCount; ++i) {
        const Scope* scope = &adapter->scopes[i];
        if (!scope->draws) continue;
        for (d = 0; d < scope->draws->count; ++d) {
            const LiberaDrawInfo* draw = &scope->draws->info[d];
            uint32_t count = 0;
            if (draw->kind > LIBERA_DRAW_METABALL && draw->kind != LIBERA_DRAW_DECAL) continue; /* particle draws only */
            if (scope->root)
                libera_spawnable_host_cpu_particle_count(adapter->host, draw->systemNodeId, &count);
            else
                libera_spawnable_host_scoped_cpu_particle_count(adapter->host, scope->container, scope->instance,
                    draw->systemNodeId, &count);
            shortId(draw->nodeId, id);
            printf(" %s=%u", id, count);
        }
    }
    printf("\n");
}

/* --two-cameras: one draw's particles for both cameras. Returns 0 on an error. */
static int evaluateForCameras(const Adapter* adapter, const Scope* scope, uint32_t d)
{
    /* Effect space, row-major, columns Right, Up, Forward, Position: 6 m back, 3 m to either side. An engine passes its
       cameras' transforms here, relative to the effect (libera_coordinate_convert). */
    static const double cameras[2][16] = {{1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, -6, 0, 0, 0, 1},
        {1, 0, 0, -3, 0, 1, 0, 0, 0, 0, 1, -6, 0, 0, 0, 1}};
    static const double projection[4] = {0, 1, 16.0 / 9.0, 0.1};
    static const double identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const uint8_t root[16] = {0};
    const LiberaDrawInfo* draw = &scope->draws->info[d];
    LiberaRenderGraphHandle graph = scope->draws->graph[d];
    LiberaRenderParticle particles[256];
    LiberaRenderGraphOutput output;
    uint32_t stride = 0, outputs = 0, slots = 0, count = 0, color = UINT32_MAX, i;
    /* Ribbon facing is the strip's (libera_ribbon_adapter_build_view). A decal is one object of the engine, so it follows
       one camera. */
    const uint32_t views = draw->kind != LIBERA_DRAW_DECAL &&
        (draw->viewDependent & ~(uint32_t)LIBERA_VIEW_DEPENDENT_RIBBON_FACING) != 0 ? 2 : 1;
    double *custom = NULL, *values = NULL;
    int ok = 0;
    if (!graph || (draw->kind > LIBERA_DRAW_METABALL && draw->kind != LIBERA_DRAW_DECAL)) return 1;
    if (libera_render_graph_info(graph, &stride, &outputs, &slots) != LIBERA_OK) return 0;
    for (i = 0; i < outputs; ++i)
        if (libera_render_graph_output(graph, i, &output) == LIBERA_OK && strcmp(output.id, "color") == 0) color = output.offset;
    custom = (double*)calloc((size_t)256 * (slots ? slots : 1), sizeof(double));
    values = (double*)calloc((size_t)256 * stride, sizeof(double));
    /* The particles are read once, whatever the number of cameras. */
    if (custom && values && libera_spawnable_host_scoped_cpu_particle_read_render(adapter->host,
            scope->root ? root : scope->container, scope->root ? 0 : scope->instance, draw->systemNodeId, 0, particles, 256, &count,
            slots ? custom : NULL, slots) == LIBERA_OK &&
        libera_render_graph_set_context(graph, identity, draw->drawScale) == LIBERA_OK) {
        ok = 1;
        printf("two-cameras draw %u %s viewDependent=%u evaluations=%u particles=%u", d, kindName(draw->kind),
            draw->viewDependent, views, count);
        for (i = 0; ok && count > 0 && i < views; ++i) {
            ok = libera_render_graph_set_view(graph, cameras[i], projection) == LIBERA_OK &&
                libera_render_graph_evaluate(graph, particles, count, slots ? custom : NULL, slots, values) == LIBERA_OK;
            if (ok && color != UINT32_MAX)
                printf(" camera%u=(%.2f,%.2f,%.2f)", i, values[color], values[color + 1], values[color + 2]);
        }
        printf("\n");
    }
    free(custom);
    free(values);
    return ok;
}

/* Says which renderer draws, by its id in your engine definition: before the first step, and again if it can change while
   the game runs. Core then knows what is off at its Feature Level. The warning is for a renderer that the effect does not
   know: log it once per effect. */
static int reportRenderer(Adapter* adapter)
{
    static const char renderer[] = "text"; /* your engine: ask which one is in use */
    char warning[1024];
    uint64_t bytes = 0;
    if (libera_spawnable_host_set_renderer(adapter->host, renderer) != LIBERA_OK) return 0;
    printf("renderer %s\n", renderer);
    if (libera_spawnable_host_copy_renderer_warning(adapter->host, (uint8_t*)warning, sizeof(warning), &bytes) == LIBERA_OK && bytes)
        printf("warning: %.*s\n", (int)bytes, warning);
    return 1;
}

/* Creates the host from package bytes and describes every scope once: the root, then each template. */
static int openAdapter(Adapter* adapter, const uint8_t* bytes, uint64_t size)
{
    uint64_t templates = 0, t;
    int status = 0;
    if (libera_spawnable_host_create(bytes, size, 8, 4u * 1024u * 1024u, 128, 10000, &adapter->host) != LIBERA_OK)
        return 0;
    if (!reportRenderer(adapter)) return 0;
    libera_spawnable_host_template_count(adapter->host, &templates);
    adapter->described = (Draws*)calloc((size_t)templates + 1, sizeof(Draws));
    printf("root\n");
    if (!adapter->described || !describe(adapter, NULL, &adapter->described[0])) status = 1;
    adapter->describedCount = 1;
    for (t = 0; status == 0 && t < templates; ++t) {
        uint8_t container[16];
        char id[9];
        libera_spawnable_host_template_id(adapter->host, t, container);
        shortId(container, id);
        printf("template %s\n", id);
        if (!describe(adapter, container, &adapter->described[adapter->describedCount++])) status = 1;
    }
    adapter->scopes[0].root = 1;
    adapter->scopes[0].draws = &adapter->described[0];
    adapter->scopeCount = 1;
    return status == 0;
}

static void closeAdapter(Adapter* adapter)
{
    uint32_t i, d;
    for (i = 0; i < adapter->describedCount; ++i)
        for (d = 0; d < adapter->described[i].count; ++d)
            if (adapter->described[i].graph[d]) libera_render_graph_destroy(adapter->described[i].graph[d]);
    if (adapter->host) libera_spawnable_host_release(adapter->host);
    free(adapter->described);
    adapter->describedCount = 0;
    adapter->host = 0;
    adapter->described = NULL;
}

/* One frame (steps 1 to 4); 0 when advancing failed. */
static int stepAdapter(Adapter* adapter, LiberaFrameInputsHandle inputs, uint32_t frame, double fps, uint32_t* finished)
{
    /* Host transforms: row-major, columns Right, Up, Forward, Position. The camera stands 10 units back. */
    static const double owner[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const double cameraTransform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -10, 0, 0, 0, 1};
    const double delta = frame == 0 ? 0 : 1 / fps;
    LiberaCameraSample camera;
    LiberaResult result;
    memset(&camera, 0, sizeof(camera));
    camera.structSize = sizeof(camera);
    camera.valid = 1;
    memcpy(camera.transform, cameraTransform, sizeof(cameraTransform));
    camera.projection[1] = 1.0;  /* about 57 degrees */
    camera.projection[2] = 16.0 / 9.0;
    camera.projection[3] = 0.1;
    adapter->time = frame / fps;
    /* Step 1: inputs. */
    libera_frame_inputs_begin_frame(inputs);
    libera_frame_inputs_set_camera(inputs, (const uint8_t*)"Game", 4, &camera);
    libera_frame_inputs_set_owner(inputs, owner, 0);
    /* Steps 2 and 3. */
    result = libera_frame_inputs_advance(inputs, adapter->host, adapter->time, delta, drain, adapter);
    if (result != LIBERA_OK || adapter->failed) {
        if (adapter->name) printf("%s ", adapter->name);
        printf("advance failed at frame %u: %d\n", frame, (int)result);
        return 0;
    }
    /* Step 4, logged every tenth frame to keep the log short. */
    if (frame % 10 == 0) logDraws(adapter, frame);
    libera_spawnable_host_root_finished(adapter->host, finished);
    return 1;
}

/* A copy of the package carrying asset (what an export from a saved asset carries). */
static int stampAsset(const uint8_t* bytes, uint64_t size, const uint8_t asset[16], uint8_t** out, uint64_t* outSize)
{
    if (libera_package_with_asset_id(bytes, size, asset, NULL, 0, outSize) != LIBERA_INSUFFICIENT_WORK) return 0;
    *out = (uint8_t*)malloc((size_t)*outSize);
    return *out && libera_package_with_asset_id(bytes, size, asset, *out, *outSize, outSize) == LIBERA_OK;
}

/* The engine's side of #141: before it creates a host from its asset's bytes, it asks for an override. *bytes is the
   override copy (free it) or the asset's own bytes. */
static int hostBytes(const uint8_t* asset, uint64_t assetSize, const uint8_t** bytes, uint64_t* size, uint8_t** owned)
{
    uint64_t needed = 0;
    LiberaResult result = libera_asset_override_copy_for_package(asset, assetSize, NULL, 0, &needed);
    *owned = NULL;
    if (result == LIBERA_NODE_NOT_FOUND) {
        *bytes = asset;
        *size = assetSize;
        return 1;
    }
    if (result != LIBERA_INSUFFICIENT_WORK || !(*owned = (uint8_t*)malloc((size_t)needed))) return 0;
    if (libera_asset_override_copy_for_package(asset, assetSize, *owned, needed, size) != LIBERA_OK) return 0;
    *bytes = *owned;
    return 1;
}

static int openFromAsset(Adapter* adapter, const char* name, const uint8_t* asset, uint64_t assetSize)
{
    const uint8_t* bytes = NULL;
    uint8_t* owned = NULL;
    uint64_t size = 0;
    int ok = hostBytes(asset, assetSize, &bytes, &size, &owned);
    adapter->name = name;
    if (ok) {
        printf("host %s plays the %s package (%llu bytes)\n", name, owned ? "transferred" : "asset's own",
            (unsigned long long)size);
        ok = openAdapter(adapter, bytes, size);
    }
    free(owned);
    return ok;
}

static int assetOverride(const char* assetPath, const char* transferredPath, uint32_t frames)
{
    /* The identity of the saved editor asset both packages were exported from (fixtures carry none, so stamp it). */
    static const uint8_t identity[16] = {0x14, 0x1a, 0x00, 0x01, 0x00, 0x00, 0x40, 0x00,
        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x41};
    static const char label[] = "transfer";
    uint8_t *raw = NULL, *asset = NULL, *transferred = NULL;
    uint64_t rawSize = 0, assetSize = 0, transferredSize = 0, revision = 0, errorBytes = 0;
    uint8_t registered[16];
    char error[512] = {0};
    Adapter a, b, c;
    LiberaFrameInputsHandle inputsA = 0, inputsB = 0;
    LiberaPackageInfo info;
    uint32_t frame, count = 0, finishedA = 0, finishedB = 0;
    int status = 1;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    memset(&c, 0, sizeof(c));
    if (!readFile(assetPath, &raw, &rawSize) || !stampAsset(raw, rawSize, identity, &asset, &assetSize)) goto done;
    free(raw);
    raw = NULL;
    if (!readFile(transferredPath, &raw, &rawSize) ||
        !stampAsset(raw, rawSize, identity, &transferred, &transferredSize))
        goto done;
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    if (libera_package_read_info(transferred, transferredSize, &info) != LIBERA_OK) goto done;

    if (!openFromAsset(&a, "A", asset, assetSize)) goto done;
    /* The editor's transfer (the Live Game endpoint registers it from the spool; engine: the game's engine id). */
    if (libera_asset_override_register(transferred, transferredSize, (const uint8_t*)info.targetEngine,
            info.targetEngineLength, (const uint8_t*)label, sizeof(label) - 1, NULL, NULL, registered,
            (uint8_t*)error, sizeof(error) - 1, &errorBytes) != LIBERA_OK) {
        printf("transfer refused: %s\n", error);
        goto done;
    }
    libera_asset_override_count(&count, &revision);
    printf("transfer accepted overrides=%u revision=%llu\n", count, (unsigned long long)revision);
    if (!openFromAsset(&b, "B", asset, assetSize)) goto done;

    libera_frame_inputs_create(&inputsA);
    libera_frame_inputs_create(&inputsB);
    for (frame = 0; frame < frames && !(finishedA && finishedB); ++frame) {
        if (!finishedA && !stepAdapter(&a, inputsA, frame, 60, &finishedA)) goto done;
        if (!finishedB && !stepAdapter(&b, inputsB, frame, 60, &finishedB)) goto done;
    }

    /* Revoking ends the override for hosts created afterwards; A and B keep playing what they were created from. */
    if (libera_asset_override_revoke(identity) != LIBERA_OK) goto done;
    libera_asset_override_count(&count, &revision);
    printf("revoked overrides=%u\n", count);
    if (!openFromAsset(&c, "C", asset, assetSize)) goto done;
    status = 0;
done:
    if (status) printf("asset override demo failed\n");
    if (inputsA) libera_frame_inputs_destroy(inputsA);
    if (inputsB) libera_frame_inputs_destroy(inputsB);
    closeAdapter(&a);
    closeAdapter(&b);
    closeAdapter(&c);
    free(raw);
    free(asset);
    free(transferred);
    return status;
}

int main(int argc, char** argv)
{
    Adapter adapter;
    uint8_t* bytes = NULL;
    uint64_t size = 0;
    uint32_t frames, frame, finished = 0, i, d;
    double fps;
    int twoCameras = 0;
    LiberaFrameInputsHandle inputs = 0;
    int status = 0;

    if (argc >= 4 && strcmp(argv[1], "--asset-override") == 0)
        return assetOverride(argv[2], argv[3], argc > 4 ? (uint32_t)atoi(argv[4]) : 30);
    if (argc >= 3 && strcmp(argv[1], "--two-cameras") == 0) {
        twoCameras = 1;
        --argc;
        ++argv;
    }
    frames = argc > 2 ? (uint32_t)atoi(argv[2]) : twoCameras ? 30 : 120;
    fps = argc > 3 ? atof(argv[3]) : 60;
    if (argc < 2 || fps <= 0) {
        fprintf(stderr, "usage: liberafx_minimal_adapter <package.lfxp> [frames] [fps]\n"
                        "       liberafx_minimal_adapter --asset-override <asset.lfxp> <transferred.lfxp> [frames]\n"
                        "       liberafx_minimal_adapter --two-cameras <package.lfxp> [frames]\n");
        return 2;
    }
    memset(&adapter, 0, sizeof(adapter));
    if (!readFile(argv[1], &bytes, &size)) {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 2;
    }
    if (!openAdapter(&adapter, bytes, size)) {
        if (!adapter.host) fprintf(stderr, "not a playable package: %s\n", argv[1]);
        status = 1;
    }
    free(bytes);

    libera_frame_inputs_create(&inputs);
    for (frame = 0; status == 0 && frame < frames && !finished; ++frame)
        if (!stepAdapter(&adapter, inputs, frame, fps, &finished)) status = 1;
    if (finished) printf("finished t=%.4f\n", adapter.time);
    for (i = 0; status == 0 && twoCameras && i < adapter.scopeCount; ++i)
        for (d = 0; adapter.scopes[i].draws && d < adapter.scopes[i].draws->count; ++d)
            if (!evaluateForCameras(&adapter, &adapter.scopes[i], d)) {
                fprintf(stderr, "draw %u could not be evaluated\n", d);
                status = 1;
            }
    libera_frame_inputs_destroy(inputs);
    closeAdapter(&adapter);
    return status;
}
