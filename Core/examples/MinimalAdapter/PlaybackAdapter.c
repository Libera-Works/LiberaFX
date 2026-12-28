/* A small game around LIBERA FX (#574, docs/site/custom-engine.md): several components that start, stop, pause, restart and
   finish an exported package, with no engine, through the C ABI alone (liberafx/Player.h).

   MinimalAdapter.c shows what one effect needs and what it draws. This file shows the frame of a game: Core keeps the state of
   every play, advances all of them together and tells the game what happened, always in the same order. The log is compared in
   the tests, as that of MinimalAdapter.c.

   Usage: liberafx_playback_adapter <package.lfxp> */
#include "liberafx/LiberaFX.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COMPONENTS 2
#define FRAMES 60
#define DELTA (1.0 / 60)
#define MAX_SCOPES 64

/* What a component of an engine holds. Core has the state of the play. */
typedef struct Component {
    const char* name;
    LiberaPlayerHandle player;
    LiberaFrameInputsHandle inputs;
    uint32_t play; /* whose scopes these are */
    uint8_t scopes[MAX_SCOPES];
} Component;

typedef struct Game {
    const uint8_t* bytes;
    uint64_t size;
    LiberaEffectWorldHandle world;
    LiberaStateSignalsHandle signals;
    LiberaStageHandle stage;
    Component components[COMPONENTS];
    uint32_t frame;
} Game;

static void check(LiberaResult result, const char* call)
{
    if (result == LIBERA_OK) return;
    printf("%s returned %d\n", call, (int)result);
    exit(1);
}
#define CHECK(call) check(call, #call)

static LiberaPlayerState stateOf(const Component* component)
{
    LiberaPlayerState state;
    memset(&state, 0, sizeof(state));
    state.structSize = sizeof(state);
    CHECK(libera_player_state(component->player, &state));
    return state;
}

/* Start of a component. Restart: libera_player_stop, then this. */
static void start(Game* game, Component* component)
{
    LiberaSpawnableHostHandle host = 0;
    LiberaResult result;
    uint32_t needsHost = 0;
    CHECK(libera_player_play(component->player, &needsHost));
    if (!needsHost) return; /* it plays already */
    result = libera_spawnable_host_create(game->bytes, game->size, 8, 4u * 1024u * 1024u, 128, 10000, &host);
    if (result != LIBERA_OK) {
        libera_player_fail(component->player, result, "the package does not load");
        return;
    }
    /* Here: the seed, the quality, Input Properties, assets of the engine. Then the effect takes its first step. */
    libera_player_begin(component->player, host);
}

/* What the game does in some frames. */
static void script(Game* game)
{
    Component* a = &game->components[0];
    Component* b = &game->components[1];
    switch (game->frame) {
    case 0: start(game, a); break;
    case 5: start(game, b); break;
    case 10: CHECK(libera_player_set_paused(a->player, 1)); break;
    case 20: CHECK(libera_player_set_paused(a->player, 0)); break;
    case 25: CHECK(libera_player_stop(b->player, NULL)); start(game, b); break;
    case 40: CHECK(libera_player_finish(a->player, 0.1)); break;
    case 50: CHECK(libera_player_stop(b->player, NULL)); break;
    default: break;
    }
}

/* What a game's handler gets. It may call everything again: start, stop, release the player. */
static void tell(const Game* game, const LiberaPlayerEvent* event)
{
    static const char* states[] = {"gone", "hidden", "shown", "paused", "resumed"};
    static const char* reasons[] = {"ended", "stopped", "failed"};
    static const char* lives[] = {"?", "spawn", "stop", "destroy", "signal", "force-terminated"};
    const char* name = event->player ? game->components[event->user].name : "-";
    printf("frame %u %s play %u ", game->frame, name, event->play);
    switch (event->kind) {
    case LIBERA_PLAYER_EVENT_STATE: printf("%s reason=%u\n", states[event->state], event->reason); break;
    case LIBERA_PLAYER_EVENT_INSTANCE: printf("%s instance=%llu\n", lives[event->lifecycle.kind], (unsigned long long)event->lifecycle.instanceId); break;
    case LIBERA_PLAYER_EVENT_SIGNAL: printf("signal port=%u width=%u\n", event->gameIo.portIndex, event->gameIo.width); break;
    case LIBERA_PLAYER_EVENT_PROPERTY: printf("property port=%u width=%u\n", event->gameIo.portIndex, event->gameIo.width); break;
    case LIBERA_PLAYER_EVENT_GLOBAL_SIGNAL: printf("global signal\n"); break;
    case LIBERA_PLAYER_EVENT_ERROR: printf("error %d\n", (int)event->result); break;
    case LIBERA_PLAYER_EVENT_FINISHED: printf("finished: %s%s\n", reasons[event->reason], event->playsAgain ? ", plays again" : ""); break;
    default: break;
    }
}

/* The scopes that this frame draws: an array by slot for each component, without any search. */
static void takeScopes(Game* game)
{
    const LiberaStageScope* changes = NULL;
    uint32_t count = 0, i;
    CHECK(libera_stage_scopes(game->stage, 0, &changes, &count));
    for (i = 0; i < COMPONENTS; ++i) {
        Component* component = &game->components[i];
        const LiberaPlayerState state = stateOf(component);
        if (state.play == component->play && state.state != LIBERA_PLAY_IDLE) continue;
        memset(component->scopes, 0, sizeof(component->scopes)); /* a play that is over is over with all its scopes */
        component->play = state.play;
    }
    for (i = 0; i < count; ++i)
        if (changes[i].slot < MAX_SCOPES) game->components[changes[i].user].scopes[changes[i].slot] = (uint8_t)changes[i].began;
}

static void draw(const Game* game)
{
    static const char* states[] = {"idle", "loading", "playing", "ending", "finished", "failed"};
    uint32_t i, slot;
    printf("frame %u", game->frame);
    for (i = 0; i < COMPONENTS; ++i) {
        const Component* component = &game->components[i];
        const LiberaPlayerState state = stateOf(component);
        uint32_t scopes = 0;
        for (slot = 0; slot < MAX_SCOPES; ++slot) scopes += component->scopes[slot];
        printf(" | %s %s%s t=%.4f scopes=%u", component->name, states[state.state], state.paused ? "+paused" : "", state.effectTime, scopes);
    }
    printf("\n");
}

static void frame(Game* game)
{
    const LiberaStageItem* items = NULL;
    LiberaPlayerEvent event;
    uint32_t count = 0, has = 0, i;

    /* 1. Who advances, each with its own seconds. One that does not play or is paused is left out by Core. */
    for (i = 0; i < COMPONENTS; ++i) {
        LiberaStageAdd add;
        memset(&add, 0, sizeof(add));
        add.player = game->components[i].player;
        add.delta = DELTA;
        add.timeScale = 1;
        (void)libera_stage_add(game->stage, game->world, &add);
    }
    /* 2. The frame begins; now each of them gets what it reads this frame. */
    CHECK(libera_stage_begin_frame(game->stage, game->world, DELTA, &items, &count));
    for (i = 0; i < count; ++i) {
        static const double identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        LiberaFrameInputsHandle inputs = game->components[items[i].user].inputs;
        CHECK(libera_frame_inputs_set_owner(inputs, identity, 0));
        CHECK(libera_frame_inputs_publish(inputs, items[i].host));
    }
    /* 3. All advance together. An engine may do this on another thread. */
    CHECK(libera_stage_advance(game->stage));
    /* 4. What to draw, before a handler moves or stops something. */
    takeScopes(game);
    /* 5. The game hears what happened. */
    for (;;) {
        memset(&event, 0, sizeof(event));
        event.structSize = sizeof(event);
        CHECK(libera_stage_next_event(game->stage, &event, &has));
        if (!has) break;
        tell(game, &event);
    }
    /* 6. The end; what was stopped goes. */
    CHECK(libera_stage_end_frame(game->stage));
    if (game->frame % 5 == 0) draw(game);
}

int main(int argc, char** argv)
{
    static const char* names[COMPONENTS] = {"a", "b"};
    LiberaStageOptions options;
    Game game;
    FILE* file = argc == 2 ? fopen(argv[1], "rb") : NULL;
    uint8_t* bytes = NULL;
    long size = 0;
    uint32_t i;
    if (file && fseek(file, 0, SEEK_END) == 0 && (size = ftell(file)) > 0 && fseek(file, 0, SEEK_SET) == 0) bytes = (uint8_t*)malloc((size_t)size);
    if (!bytes || fread(bytes, 1, (size_t)size, file) != (size_t)size) {
        fprintf(stderr, "usage: liberafx_playback_adapter <package.lfxp>\n");
        return 2;
    }
    fclose(file);

    memset(&game, 0, sizeof(game));
    game.bytes = bytes;
    game.size = (uint64_t)size;
    /* One world and one stage for the game. */
    CHECK(libera_effect_world_create(64, 0, &game.world));
    CHECK(libera_state_signals_create(&game.signals));
    CHECK(libera_state_signals_set_heard(game.signals, 1));
    memset(&options, 0, sizeof(options));
    options.structSize = sizeof(options);
    options.signals = game.signals;
    CHECK(libera_stage_create(&options, &game.stage));
    for (i = 0; i < COMPONENTS; ++i) {
        game.components[i].name = names[i];
        CHECK(libera_frame_inputs_create(&game.components[i].inputs));
        CHECK(libera_player_create(game.stage, i, &game.components[i].player));
        CHECK(libera_player_set_heard(game.components[i].player, ~0u)); /* a component with listeners */
    }
    for (game.frame = 0; game.frame < FRAMES; ++game.frame) {
        script(&game);
        frame(&game);
    }
    for (i = 0; i < COMPONENTS; ++i) {
        CHECK(libera_player_release(game.components[i].player));
        libera_frame_inputs_destroy(game.components[i].inputs);
    }
    CHECK(libera_stage_release(game.stage));
    CHECK(libera_effect_world_release(game.world));
    CHECK(libera_state_signals_release(game.signals));
    free(bytes);
    return 0;
}
