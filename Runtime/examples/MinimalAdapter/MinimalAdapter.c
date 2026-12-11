/* The smallest LIBERA FX adapter (#139, docs/site/custom-engine.md): plays an exported package with no engine,
   through the C ABI alone, and writes what an engine would act on as a text log.

   It is the first step of an engine integration (every call an engine makes, in order, with no engine code around
   it) and the base for parity checks: the log of a package is deterministic, so a change in Core shows up as a
   change in the log (tests compare it with an expected log).

   Usage: liberafx_minimal_adapter <package.lfxp> [frames=120] [fps=60]

   Per frame, as an engine does it:
     1. Frame inputs: the Game camera and the owner transform (libera_frame_inputs_*). Core decides cuts, the Owner
        Matrix and discontinuities.
     2. libera_frame_inputs_advance: publish, advance with the QueueRejected retry, then drain the events.
     3. Drain: lifecycle events open and close render scopes; Game I/O events go to the game.
     4. Draw: each live scope's draws (described once from its render configuration) read their particles. An engine
        would fill its buffers here; this adapter logs the counts. */
#include "liberafx/LbInterop.h"
#include "liberafx/LbInteropDrawDescription.h"
#include "liberafx/LbInteropFrameInputs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SCOPES 256
#define MAX_DRAWS 64

typedef struct Draws {
    uint8_t container[16]; /* all zero for the root */
    uint32_t count;
    LiberaDrawInfo info[MAX_DRAWS];
} Draws;

typedef struct Scope {
    uint32_t root;
    uint8_t container[16];
    LiberaGeneratorInstance instance;
    const Draws* draws;
} Scope;

typedef struct Adapter {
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
    static const char* names[] = {"sprite", "model", "metaball", "ribbon", "debug-text", "debug-model"};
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

/* Describes one scope's render configuration (the root when container is NULL) and logs its draws. */
static int describe(Adapter* adapter, const uint8_t* container, Draws* out)
{
    uint64_t size = 0;
    LiberaResult result = container
        ? libera_spawnable_host_copy_template_payload(adapter->host, container, LIBERA_SPAWNABLE_RENDER_CONFIGURATION,
              NULL, 0, &size)
        : libera_spawnable_host_copy_root_payload(adapter->host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, NULL, 0, &size);
    uint8_t* json;
    LiberaRenderDescriptionHandle description = 0;
    LiberaRenderDescriptionInfo info;
    char message[256] = {0};
    char id[9];
    uint32_t i;
    memset(out, 0, sizeof(*out));
    if (container) memcpy(out->container, container, 16);
    if (result != LIBERA_OK && result != LIBERA_INSUFFICIENT_WORK) return 0;
    if (size == 0) return 1; /* no render configuration: nothing to draw */
    json = (uint8_t*)malloc((size_t)size);
    if (!json) return 0;
    result = container
        ? libera_spawnable_host_copy_template_payload(adapter->host, container, LIBERA_SPAWNABLE_RENDER_CONFIGURATION,
              json, size, &size)
        : libera_spawnable_host_copy_root_payload(adapter->host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, json, size,
              &size);
    if (result == LIBERA_OK)
        result = libera_render_describe(json, size, 0, &description, message, sizeof(message));
    free(json);
    if (result != LIBERA_OK) {
        printf("describe failed: %d %s\n", (int)result, message);
        return 0;
    }
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    libera_render_description_info(description, &info);
    out->count = info.drawCount < MAX_DRAWS ? info.drawCount : MAX_DRAWS;
    for (i = 0; i < out->count; ++i) {
        out->info[i].structSize = sizeof(LiberaDrawInfo);
        libera_render_description_draw(description, i, &out->info[i]);
        shortId(out->info[i].nodeId, id);
        printf("  draw %u %s node=%s target=%u group=%u order=%u blend=%u bounds=%u\n", i,
            kindName(out->info[i].kind), id, out->info[i].targetKind, out->info[i].sortGroup, out->info[i].order,
            out->info[i].blend, out->info[i].boundsMode);
    }
    libera_render_description_destroy(description);
    return 1;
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
        if (has) printf("t=%.4f game-io port=%u width=%u\n", adapter->time, io.portIndex, io.width);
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
    printf("frame %u t=%.4f scopes=%u active=%llu", frame, adapter->time, adapter->scopeCount,
        (unsigned long long)active);
    for (i = 0; i < adapter->scopeCount; ++i) {
        const Scope* scope = &adapter->scopes[i];
        if (!scope->draws) continue;
        for (d = 0; d < scope->draws->count; ++d) {
            const LiberaDrawInfo* draw = &scope->draws->info[d];
            uint32_t count = 0;
            if (draw->kind > LIBERA_DRAW_METABALL) continue; /* particle draws only */
            if (scope->root)
                libera_spawnable_host_cpu_particle_count(adapter->host, draw->nodeId, &count);
            else
                libera_spawnable_host_scoped_cpu_particle_count(adapter->host, scope->container, scope->instance,
                    draw->nodeId, &count);
            shortId(draw->nodeId, id);
            printf(" %s=%u", id, count);
        }
    }
    printf("\n");
}

int main(int argc, char** argv)
{
    Adapter adapter;
    uint8_t* bytes = NULL;
    uint64_t size = 0, templates = 0, t;
    uint32_t frames = argc > 2 ? (uint32_t)atoi(argv[2]) : 120, frame, finished = 0;
    double fps = argc > 3 ? atof(argv[3]) : 60;
    LiberaFrameInputsHandle inputs = 0;
    LiberaCameraSample camera;
    /* Host transforms: row-major, columns Right, Up, Forward, Position. The camera stands 10 units back. */
    static const double owner[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const double cameraTransform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -10, 0, 0, 0, 1};
    int status = 0;

    if (argc < 2 || fps <= 0) {
        fprintf(stderr, "usage: liberafx_minimal_adapter <package.lfxp> [frames] [fps]\n");
        return 2;
    }
    memset(&adapter, 0, sizeof(adapter));
    if (!readFile(argv[1], &bytes, &size)) {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 2;
    }
    if (libera_spawnable_host_create(bytes, size, 8, 4u * 1024u * 1024u, 128, 10000, &adapter.host) != LIBERA_OK) {
        fprintf(stderr, "not a playable package: %s\n", argv[1]);
        free(bytes);
        return 1;
    }
    free(bytes);

    /* Describe every scope once: the root, then each template. */
    libera_spawnable_host_template_count(adapter.host, &templates);
    adapter.described = (Draws*)calloc((size_t)templates + 1, sizeof(Draws));
    printf("root\n");
    if (!adapter.described || !describe(&adapter, NULL, &adapter.described[0])) status = 1;
    adapter.describedCount = 1;
    for (t = 0; status == 0 && t < templates; ++t) {
        uint8_t container[16];
        char id[9];
        libera_spawnable_host_template_id(adapter.host, t, container);
        shortId(container, id);
        printf("template %s\n", id);
        if (!describe(&adapter, container, &adapter.described[adapter.describedCount++])) status = 1;
    }
    adapter.scopes[0].root = 1;
    adapter.scopes[0].draws = &adapter.described[0];
    adapter.scopeCount = 1;

    memset(&camera, 0, sizeof(camera));
    camera.structSize = sizeof(camera);
    camera.valid = 1;
    memcpy(camera.transform, cameraTransform, sizeof(cameraTransform));
    camera.projection[1] = 1.0;  /* about 57 degrees */
    camera.projection[2] = 16.0 / 9.0;
    camera.projection[3] = 0.1;
    libera_frame_inputs_create(&inputs);

    for (frame = 0; status == 0 && frame < frames && !finished; ++frame) {
        const double delta = frame == 0 ? 0 : 1 / fps;
        LiberaResult result;
        adapter.time = frame / fps;
        /* Step 1: inputs. */
        libera_frame_inputs_begin_frame(inputs);
        libera_frame_inputs_set_camera(inputs, (const uint8_t*)"Game", 4, &camera);
        libera_frame_inputs_set_owner(inputs, owner, 0);
        /* Steps 2 and 3. */
        result = libera_frame_inputs_advance(inputs, adapter.host, adapter.time, delta, drain, &adapter);
        if (result != LIBERA_OK || adapter.failed) {
            printf("advance failed at frame %u: %d\n", frame, (int)result);
            status = 1;
            break;
        }
        /* Step 4, logged every tenth frame to keep the log short. */
        if (frame % 10 == 0) logDraws(&adapter, frame);
        libera_spawnable_host_root_finished(adapter.host, &finished);
    }
    if (finished) printf("finished t=%.4f\n", adapter.time);
    libera_frame_inputs_destroy(inputs);
    libera_spawnable_host_release(adapter.host);
    free(adapter.described);
    return status;
}
