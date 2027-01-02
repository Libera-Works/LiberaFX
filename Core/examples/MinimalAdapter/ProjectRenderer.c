/* A renderer of your own project (#302, docs/site/custom-engine.md): a game registers drawing code under the name that the
   card has, plays a package, and calls the code once a frame with all living particles as arrays. No engine: "drawing" prints.

   Usage: liberafx_project_renderer <package.lfxp> */
#include "liberafx/LiberaFX.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DRAWS 32

static void check(LiberaResult result, const char* call)
{
    if (result == LIBERA_OK) return;
    printf("%s returned %d\n", call, (int)result);
    exit(1);
}
#define CHECK(call) check(call, #call)

/* ---- Your drawing code ---- */

/* The typeId and the name are those in the card's JSON file ("typeId", "renderer"). */
static const uint8_t kRingsType[16] = {0x30, 0x20, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 1};
static const char* const kRingsName = "tests.renderers.fx/Rings";

/* What one draw of one playing effect keeps between frames: your vertex buffer, for example. */
typedef struct Rings { uint32_t frames; } Rings;

static int32_t LIBERA_INTEROP_CALL rings(LiberaRendererCall* call)
{
    Rings* self = (Rings*)call->instance;
    uint32_t index;
    switch (call->call) {
    case LIBERA_RENDERER_CALL_BEGIN:
        call->instance = calloc(1, sizeof(Rings));
        printf("begin\n");
        return call->instance ? LIBERA_OK : LIBERA_INSUFFICIENT_WORK;
    case LIBERA_RENDERER_CALL_END:
        printf("end after %u frames\n", self->frames);
        free(self);
        call->instance = NULL;
        return LIBERA_OK;
    default: break;
    }
    ++self->frames;
    if (call->info->count == 0) return LIBERA_OK; /* hide what you drew */
    if (self->frames > 1) return LIBERA_OK;       /* an engine draws every frame; this log needs one */
    printf("draw %u particles at (%.2f, %.2f, %.2f)\n", call->info->count, call->info->origin[0], call->info->origin[1], call->info->origin[2]);
    for (index = 0; index < call->info->columnCount; ++index) {
        /* One column for each output of the card's Render Graph, already in your axes and units. Upload it as it is. */
        LiberaRendererColumn column;
        memset(&column, 0, sizeof(column));
        column.structSize = sizeof(column);
        CHECK(libera_renderer_frame_column(call->frame, index, &column));
        printf("  %s: %u number(s) each\n", column.id, column.width);
    }
    return LIBERA_OK;
}

/* ---- Your engine's side: once at the start of the game ---- */

static void registerRenderers(void)
{
    LiberaRendererDescriptor one;
    memset(&one, 0, sizeof(one));
    one.structSize = sizeof(one);
    memcpy(one.typeId, kRingsType, 16);
    one.name = kRingsName;
    one.function = rings;
    CHECK(libera_renderers_register(&one, 1));
}

/* ---- Your engine's side: for each effect that plays ---- */

typedef struct ProjectDraw {
    LiberaRendererFunction function;
    LiberaRendererFrameHandle frame;
    LiberaRendererCall call;
} ProjectDraw;

static LiberaRenderDescriptionHandle describe(LiberaSpawnableHostHandle host)
{
    LiberaRenderDescriptionHandle description = 0;
    uint8_t* block;
    uint64_t size = 0;
    libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, NULL, 0, &size); /* asks for the size */
    block = (uint8_t*)malloc((size_t)size);
    if (!block) exit(1);
    CHECK(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, block, size, &size));
    CHECK(libera_render_describe(block, size, 0, 0, &description, NULL, 0));
    free(block);
    return description;
}

/* Finds the code of every draw that is a project's. Returns how many were found. */
static uint32_t beginDraws(LiberaSpawnableHostHandle host, LiberaRenderDescriptionHandle description, ProjectDraw* draws)
{
    uint32_t index, count = 0;
    LiberaDrawInfo info;
    for (index = 0; count < MAX_DRAWS; ++index) {
        char name[256];
        uint64_t length = 0;
        LiberaRendererDescriptor found;
        ProjectDraw* draw = &draws[count];
        memset(&info, 0, sizeof(info));
        info.structSize = sizeof(info);
        if (libera_render_description_draw(description, index, &info) != LIBERA_OK) break; /* no more draws */
        if (info.kind != LIBERA_DRAW_PROJECT) continue; /* Sprite, Ribbon, Model, ...: see MinimalAdapter.c */
        CHECK(libera_render_description_draw_string(description, index, LIBERA_DRAW_STRING_RENDERER, (uint8_t*)name, sizeof(name), &length));
        memset(&found, 0, sizeof(found));
        found.structSize = sizeof(found);
        if (libera_renderers_find(name, length, info.rendererType, &found) != LIBERA_OK) {
            /* The effect plays on without this draw. Say it once, and count it for the statistics. */
            printf("no renderer is registered as %.*s\n", (int)length, name);
            CHECK(libera_spawnable_host_add_engine_count(host, LIBERA_STATISTICS_RENDERER_MISSING, 1));
            continue;
        }
        memset(draw, 0, sizeof(*draw));
        draw->function = found.function;
        draw->call.structSize = sizeof(draw->call);
        draw->call.description = description;
        draw->call.draw = index;
        draw->call.context = found.context;
        draw->call.call = LIBERA_RENDERER_CALL_BEGIN;
        if (found.function(&draw->call) != LIBERA_OK) continue; /* the code does not want this draw */
        CHECK(libera_renderer_frame_create(description, index, &draw->frame));
        ++count;
    }
    return count;
}

static void drawFrame(LiberaSpawnableHostHandle host, ProjectDraw* draw)
{
    /* The view (camera, projection, owner) is NULL here. Give yours when a draw sorts by depth or faces the camera. */
    LiberaRendererFrameInfo info;
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    CHECK(libera_renderer_frame_update(draw->frame, host, NULL, NULL, &info));
    draw->call.call = LIBERA_RENDERER_CALL_DRAW;
    draw->call.frame = draw->frame;
    draw->call.info = &info;
    draw->function(&draw->call);
    draw->call.frame = NULL; /* info and its arrays are valid during the call only */
    draw->call.info = NULL;
}

static void endDraw(ProjectDraw* draw)
{
    draw->call.call = LIBERA_RENDERER_CALL_END;
    draw->function(&draw->call);
    libera_renderer_frame_destroy(draw->frame);
}

int main(int argc, char** argv)
{
    static ProjectDraw draws[MAX_DRAWS];
    LiberaSpawnableHostHandle host = 0;
    LiberaRenderDescriptionHandle description;
    const double owner[12] = {1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 0}; /* the effect stands at x = 10 */
    uint8_t* bytes;
    uint32_t count, index, frame;
    long size;
    FILE* file = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (!file) {
        fprintf(stderr, "Usage: liberafx_project_renderer <package.lfxp>\n");
        return 2;
    }
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = (uint8_t*)malloc((size_t)size);
    if (!bytes || fread(bytes, 1, (size_t)size, file) != (size_t)size) return 2;
    fclose(file);

    registerRenderers();
    CHECK(libera_spawnable_host_create(bytes, (uint64_t)size, 8, 4u * 1024u * 1024u, 128, 10000, &host));
    CHECK(libera_spawnable_host_set_owner_matrix(host, owner));
    CHECK(libera_spawnable_host_advance(host, 0, 0));
    description = describe(host);
    count = beginDraws(host, description, draws);
    for (frame = 1; frame <= 10; ++frame) {
        CHECK(libera_spawnable_host_advance(host, frame / 60.0, 1 / 60.0));
        for (index = 0; index < count; ++index) drawFrame(host, &draws[index]);
    }
    for (index = 0; index < count; ++index) endDraw(&draws[index]);
    libera_render_description_destroy(description);
    CHECK(libera_spawnable_host_release(host));
    free(bytes);
    return 0;
}
