// #289: the game tags C ABI (LbInteropGameTags.h) over a pool, an effect world and a Stop with a Signal name.
// Argument: a package with a Game I/O input Signal "trigger" (CpuPool-gameio.lfxp).
#include "liberafx/LbInterop.h"
#include "liberafx/LbInteropGameTags.h"
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::interop_game_tag_tests
{
void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}
void check(LiberaResult result, const char *message)
{
    if (result != LIBERA_OK) throw std::runtime_error(std::string(message) + " (" + std::to_string(result) + ")");
}
void run(const char *path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    require(!bytes.empty(), "Fixture missing.");
    auto pool = LiberaSpawnableHostPoolHandle{};
    check(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &pool), "pool");
    const char *enemyTags[] = {"Battle.Enemy"};
    const char *buffTags[] = {"Player.Buff"};
    auto options = LiberaInstanceOptions{sizeof(LiberaInstanceOptions), {enemyTags, 1}};
    auto enemy = LiberaSpawnableHostHandle{}, buff = LiberaSpawnableHostHandle{};
    check(libera_spawnable_host_pool_acquire_with_options(pool, &options, &enemy), "acquire enemy");
    options.gameTags = {buffTags, 1};
    check(libera_spawnable_host_pool_acquire_with_options(pool, &options, &buff), "acquire buff");
    auto shortOptions = options;
    shortOptions.size = 4;
    auto refused = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_pool_acquire_with_options(pool, &shortOptions, &refused) == LIBERA_INVALID_ARGUMENT,
            "Options without their size are refused.");
    auto count = uint32_t{};
    check(libera_spawnable_host_game_tag_count(enemy, &count), "count");
    require(count == 1, "Creation tags are kept.");
    char text[32] = {};
    auto length = uint32_t{};
    check(libera_spawnable_host_game_tag(enemy, 0, text, sizeof(text), &length), "tag");
    require(std::string(text) == "Battle.Enemy" && length == 12, "Tag read back.");

    auto world = LiberaEffectWorldHandle{};
    check(libera_effect_world_create(16, 0, &world), "world");
    LiberaEffectFrame frames[2] = {{enemy, 0, 0, 0, 0}, {buff, 0, 0, 0, 0}};
    for (auto step = 0; step < 4; ++step)
    {
        for (auto &frame : frames) { frame.time = step / 60.0; frame.delta = step ? 1.0 / 60 : 0; }
        check(libera_effect_world_advance(world, frames, 2), "advance");
    }
    const char *battle[] = {"Battle"};
    auto query = LiberaTagQuery{{battle, 1}, 0, {nullptr, 0}};
    LiberaSpawnableHostHandle found[4] = {};
    check(libera_effect_world_find_by_game_tags(world, &query, found, 4, &count), "find");
    require(count == 1 && found[0] == enemy, "Find by a parent tag returns the handle.");

    // One instance at a time (an engine that keeps its own list of instances).
    auto matches = uint32_t{};
    check(libera_spawnable_host_matches_game_tags(enemy, &query, &matches), "matches");
    require(matches == 1, "The enemy matches Battle.");
    check(libera_spawnable_host_matches_game_tags(buff, &query, &matches), "matches");
    require(matches == 0, "The buff does not match Battle.");
    auto single = uint32_t{};
    check(libera_spawnable_host_apply_game_tag_operation(enemy, LIBERA_GAME_TAG_HIDE, nullptr, &single), "hide one");
    auto state = uint32_t{};
    check(libera_spawnable_host_game_state(enemy, &state), "state");
    require((state & 5u) == 5u && !(state & 2u), "Hide alone hides and keeps running.");
    require(libera_spawnable_host_apply_game_tag_operation(enemy, 9, nullptr, &single) == LIBERA_INVALID_ARGUMENT,
            "An unknown operation is refused.");

    auto result = LiberaGameTagResult{};
    auto everything = LiberaTagQuery{};
    check(libera_effect_world_apply_game_tags(world, &everything, LIBERA_GAME_TAG_HIDE_AND_FREEZE, nullptr, &result), "hide");
    auto flags = uint32_t{};
    check(libera_spawnable_host_game_state(buff, &flags), "state");
    require(result.matched == 2 && (flags & 7u) == 7u, "Hidden, frozen and display hidden.");
    check(libera_effect_world_apply_game_tags(world, &everything, LIBERA_GAME_TAG_SHOW, nullptr, &result), "show");
    check(libera_effect_world_apply_game_tags(world, &everything, LIBERA_GAME_TAG_STOP, "trigger", &result), "stop");
    require(result.matched == 2 && result.signalled == 2 && result.killed == 0, "Both listen to trigger.");
    auto outcome = uint32_t{};
    check(libera_spawnable_host_stop_with_signal(buff, "trigger", &outcome), "stop again");
    require(outcome == LIBERA_STOP_ALREADY_SIGNALLED, "Sent once.");
    check(libera_spawnable_host_stop_with_signal(buff, nullptr, &outcome), "kill");
    check(libera_spawnable_host_game_state(buff, &flags), "state");
    require(outcome == LIBERA_STOP_KILLED && (flags & 8u), "Killed, reported stopped.");

    check(libera_spawnable_host_release(enemy), "release enemy");
    check(libera_spawnable_host_release(buff), "release buff");
    check(libera_effect_world_release(world), "release world");
    check(libera_spawnable_host_pool_release(pool), "release pool");
}
} // namespace liberafx::interop_game_tag_tests

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::cout << "Skipped: needs <CpuPool-gameio.lfxp>.\n";
        return 77;
    }
    try
    {
        liberafx::interop_game_tag_tests::run(argv[1]);
        std::cout << "Game tags C ABI: options, find, hide / freeze / show, Stop with a Signal name agree.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
