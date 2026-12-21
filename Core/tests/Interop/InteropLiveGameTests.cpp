// #139: Live Game through the C ABI (liberafx/LbInteropLiveGame.h), with callbacks as the engine.
#include "liberafx/LbInteropLiveGame.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

struct Engine {
    LiberaLiveGameHandle game = nullptr;
    int alive = 0, commits = 0, released = 0;
    uint64_t next = 100;
    bool fail = false;
    uint32_t reentrantCount = 0;
};

int32_t LIBERA_INTEROP_CALL create(void* user, const uint8_t*, uint64_t count, uint32_t, uint64_t* out, char* error,
    uint64_t capacity)
{
    auto& engine = *static_cast<Engine*>(user);
    // Callbacks run outside any library lock: calling back in must work.
    libera_live_game_instance_count(engine.game, &engine.reentrantCount);
    if (engine.fail || !count) {
        std::snprintf(error, static_cast<size_t>(capacity), "%s", "no such asset");
        return LIBERA_INTERNAL_ERROR;
    }
    ++engine.alive;
    *out = engine.next++;
    return LIBERA_OK;
}
void LIBERA_INTEROP_CALL commit(void* user, uint64_t) { ++static_cast<Engine*>(user)->commits; }
int32_t LIBERA_INTEROP_CALL finishPlayback(void*, uint64_t, double) { return LIBERA_OK; }
uint32_t LIBERA_INTEROP_CALL finished(void*, uint64_t) { return 0; }
uint32_t LIBERA_INTEROP_CALL renderCount(void*, uint64_t) { return 3; }
void LIBERA_INTEROP_CALL release(void* user, uint64_t)
{
    auto& engine = *static_cast<Engine*>(user);
    --engine.alive;
    ++engine.released;
}

} // namespace

int main()
{
    auto engine = Engine{};
    auto table = LiberaLiveGameEngine{};
    table.structSize = sizeof(table);
    table.user = &engine;
    table.create = create;
    table.commit = commit;
    table.finish = finishPlayback;
    table.finished = finished;
    table.renderCount = renderCount;
    table.release = release;
    auto bad = table;
    bad.release = nullptr;
    auto game = LiberaLiveGameHandle{};
    require(libera_live_game_create(nullptr, &bad, &game) == LIBERA_INVALID_ARGUMENT && !game);
    require(libera_live_game_create(nullptr, &table, &game) == LIBERA_OK && game);
    engine.game = game;

    const uint8_t bytes[] = {1, 2, 3};
    auto request = uint64_t{};
    require(libera_live_game_submit_create(game, bytes, 3, reinterpret_cast<const uint8_t*>("Fire"), 4, &request) ==
        LIBERA_OK);
    require(libera_live_game_process(game, 16) == LIBERA_OK);
    auto completion = LiberaLiveGameCompletion{};
    completion.structSize = sizeof(completion);
    uint8_t error[64]{};
    auto errorBytes = uint64_t{};
    require(libera_live_game_take_completion(game, request, &completion, error, sizeof(error), &errorBytes) ==
        LIBERA_OK && completion.result == LIBERA_OK && errorBytes == 0);
    require(engine.alive == 1 && engine.commits == 1);
    auto count = uint32_t{};
    require(libera_live_game_instance_count(game, &count) == LIBERA_OK && count == 1);
    auto instance = LiberaLiveGameInstance{};
    instance.structSize = sizeof(instance);
    char label[16]{};
    auto labelBytes = uint64_t{};
    require(libera_live_game_instance(game, 0, &instance, reinterpret_cast<uint8_t*>(label), sizeof(label), &labelBytes) ==
        LIBERA_OK && labelBytes == 4 && std::strncmp(label, "Fire", 4) == 0 && instance.renderCount == 3 &&
        instance.playback == 100);
    auto playback = uint64_t{};
    require(libera_live_game_find(game, completion.instance, &playback) == LIBERA_OK && playback == 100);

    // An engine failure keeps its reason.
    engine.fail = true;
    require(libera_live_game_submit_create(game, bytes, 3, nullptr, 0, &request) == LIBERA_OK);
    libera_live_game_process(game, 16);
    require(libera_live_game_take_completion(game, request, &completion, error, sizeof(error), &errorBytes) ==
        LIBERA_OK && completion.result == LIBERA_NOT_READY &&
        std::strncmp(reinterpret_cast<char*>(error), "InternalError: no such asset", 28) == 0);

    // Destroy releases the playback; destroy of the session releases the rest.
    require(libera_live_game_submit_destroy(game, instance.id, &request) == LIBERA_OK);
    libera_live_game_process(game, 16);
    require(engine.alive == 0 && engine.released == 1);
    engine.fail = false;
    require(libera_live_game_submit_create(game, bytes, 3, nullptr, 0, &request) == LIBERA_OK);
    libera_live_game_process(game, 16);
    require(engine.alive == 1);
    require(libera_live_game_endpoint_pump(game) == LIBERA_NOT_READY);
    libera_live_game_destroy(game);
    require(engine.alive == 0);
    std::puts("interop live game: callbacks, completions and instances");
    return 0;
}
