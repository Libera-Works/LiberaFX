// scope-life.lfxp and scope-life.txt (#369, Tests/ScopeLifeFixture.cs) through the C ABI: the game fires and hears its Signals in
// the steps that the text says, twice; and an effect that is stopped while its groups run says nothing more.
//   liberafx_scope_life_tests <folder with both files>
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
using Names = std::multiset<std::string>;
struct Script { std::map<int, std::vector<std::string>> fire; std::map<int, Names> hear; };

Script read(const std::string& path)
{
    auto file = std::ifstream(path);
    LIBERAFX_CHECK(file.good());
    auto script = Script{};
    auto word = std::string{}, name = std::string{};
    auto step = 0;
    while (file >> word >> step >> name)
    {
        LIBERAFX_CHECK(word == "fire" || word == "hear");
        if (word == "fire") script.fire[step].push_back(name);
        else script.hear[step].insert(name);
    }
    LIBERAFX_CHECK(!script.fire.empty() && !script.hear.empty());
    return script;
}

Names drain(LiberaSpawnableHostHandle host)
{
    for (auto has = std::uint32_t{1}; has;)
    {
        auto event = LiberaSpawnableHostEvent{};
        LIBERAFX_CHECK(libera_spawnable_host_next_event(host, &event, &has) == LIBERA_OK);
    }
    auto names = Names{};
    for (;;)
    {
        auto event = LiberaGameIoEvent{};
        auto has = std::uint32_t{};
        LIBERAFX_CHECK(libera_spawnable_host_next_game_io_event(host, &event, &has) == LIBERA_OK);
        if (!has) return names;
        std::uint8_t name[128]{};
        auto size = std::uint64_t{};
        LIBERAFX_CHECK(libera_spawnable_host_copy_game_io_port_name(host, event.portIndex, name, sizeof(name) - 1, &size) == LIBERA_OK);
        names.insert(reinterpret_cast<const char*>(name));
    }
}

void step(LiberaSpawnableHostHandle host, const Script& script, int index)
{
    if (const auto found = script.fire.find(index); found != script.fire.end())
        for (const auto& name : found->second) LIBERAFX_CHECK(libera_spawnable_host_fire_game_signal(host, name.c_str()) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, index / 60.0, index == 0 ? 0 : 1 / 60.0) == LIBERA_OK);
}
} // namespace

int main(int argc, char** argv)
{
    LIBERAFX_CHECK(argc == 2);
    const auto folder = std::string(argv[1]);
    auto file = std::ifstream(folder + "/scope-life.lfxp", std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    const auto script = read(folder + "/scope-life.txt");
    auto active = std::uint64_t{};
    for (auto play = 0; play < 3; ++play)
    {
        auto host = LiberaSpawnableHostHandle{};
        LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4u << 20, 128, 10000, &host) == LIBERA_OK);
        const auto stopped = play == 2;
        for (auto index = 0; index <= (stopped ? 5 : 90); ++index)
        {
            step(host, script, index);
            const auto expected = script.hear.find(index);
            const auto got = drain(host);
            if (got != (expected == script.hear.end() ? Names{} : expected->second))
            {
                for (const auto& name : got) std::fprintf(stderr, "step %d heard %s\n", index, name.c_str());
                LIBERAFX_CHECK(!"the game hears what scope-life.txt says");
            }
            auto finished = std::uint32_t{};
            LIBERAFX_CHECK(libera_spawnable_host_root_finished(host, &finished) == LIBERA_OK && finished == 0);
        }
        if (stopped)
        {
            LIBERAFX_CHECK(libera_spawnable_host_active_count(host, &active) == LIBERA_OK && active == 4); // Outer, Inner, Held, Played
            LIBERAFX_CHECK(libera_spawnable_host_stop(host) == LIBERA_OK);
            LIBERAFX_CHECK(drain(host).empty());
        }
        LIBERAFX_CHECK(libera_spawnable_host_active_count(host, &active) == LIBERA_OK && active == 0);
        LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    }
    std::puts("scope life: ok");
    return 0;
}
