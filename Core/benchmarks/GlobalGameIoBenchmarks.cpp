// #290 (docs/design/global-game-io.md §4): what one global value costs, against an Input Property of the effect's own.
// Packages: SmallGlobal.lfxp and SmallOwn.lfxp (Tests/GlobalGameIoTests.cs, WriteNativeFixtures); both show the value
// "Wind" (Vector3) in an Output Property. One thread, so the numbers are the work itself.
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
using namespace liberafx;
using Clock = std::chrono::steady_clock;
constexpr auto kLbRounds = 25;

void check(Result status, const char *what)
{
    if (status != Result::Ok) throw std::runtime_error(std::string(what) + ": " + std::to_string(static_cast<int>(status)));
}

struct Scene final
{
    std::unique_ptr<SpawnableHostPool> pool;
    std::unique_ptr<EffectWorld> world;
    std::vector<SpawnableHostLease> leases;
    std::vector<EffectFrame> frames;
    double time = 0;
    std::uint64_t heard = 0;

    Scene(const std::string &path, std::size_t count, const std::shared_ptr<GlobalGameIo> &globals)
    {
        auto stream = std::ifstream(path, std::ios::binary);
        if (!stream) throw std::runtime_error("Missing " + path);
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
        auto package = SpawnablePackage{};
        check(loadSpawnablePackage(bytes.data(), bytes.size(), package), "load");
        auto options = SpawnableHostPoolOptions{};
        options.capacity = options.maximumCapacity = count;
        check(SpawnableHostPool::create(package, options, pool), "pool");
        auto worldOptions = EffectWorldOptions{};
        worldOptions.maximumEffects = count;
        check(EffectWorld::create(worldOptions, world), "world");
        check(world->setGlobalGameIo(globals), "globals");
        leases.resize(count);
        frames.resize(count);
        for (auto index = std::size_t{}; index < count; ++index) check(pool->acquire(leases[index], frames[index].host), "acquire");
        advance();
        drain();
    }
    void advance()
    {
        const auto delta = time > 0 ? 1.0 / 60 : 0.0;
        for (auto &frame : frames)
        {
            frame.time = time;
            frame.delta = delta;
        }
        check(world->advance(frames.data(), frames.size(), delta), "advance");
        time += 1.0 / 60;
    }
    // The Output Property events, which say that the value arrived; not timed.
    void drain()
    {
        auto event = NamedIoEvent{};
        for (auto &frame : frames)
        {
            check(frame.result, "frame");
            while (frame.host->popGameIoEvent(event)) ++heard;
        }
    }
};

// Microseconds of one frame: the median of the rounds. before: what the game does, timed as well.
template <typename Before>
double measure(Scene &scene, int frames, Before before)
{
    auto rounds = std::vector<double>{};
    for (auto round = 0; round < kLbRounds; ++round)
    {
        auto sum = Clock::duration{};
        for (auto frame = 0; frame < frames; ++frame)
        {
            const auto start = Clock::now();
            before();
            scene.advance();
            sum += Clock::now() - start;
            scene.drain();
        }
        rounds.push_back(std::chrono::duration<double, std::micro>(sum).count() / frames);
    }
    std::nth_element(rounds.begin(), rounds.begin() + kLbRounds / 2, rounds.end());
    return rounds[kLbRounds / 2];
}
} // namespace

int main(int argc, char **argv)
{
    try
    {
#ifndef NDEBUG
        throw std::runtime_error("Use a Release build.");
#endif
        if (argc != 2) throw std::runtime_error("Usage: global_game_io_benchmarks <folder with SmallGlobal.lfxp and SmallOwn.lfxp>");
        const auto folder = std::string(argv[1]) + "/";
        constexpr auto wind = GlobalId{0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x47, 0x89, 0x8a, 0xbc, 0xde, 0xf0, 0x12, 0x34, 0x56, 0x78};
        std::cout << std::fixed << std::setprecision(3) << "effects,case,us_per_frame,ns_per_effect\n";
        for (const auto count : {std::size_t{1}, std::size_t{100}, std::size_t{1000}})
        {
            auto globals = std::shared_ptr<GlobalGameIo>{};
            check(GlobalGameIo::create(globals), "store");
            auto own = Scene(folder + "SmallOwn.lfxp", count, nullptr);
            auto unused = Scene(folder + "SmallOwn.lfxp", count, globals); // a store in the world, no global in the effects
            auto global = Scene(folder + "SmallGlobal.lfxp", count, globals);
            const auto frames = count == 1 ? 4000 : count == 100 ? 200 : 40;
            const auto report = [&](const char *name, double us) {
                std::cout << count << ',' << name << ',' << us << ',' << us * 1000 / static_cast<double>(count) << '\n';
            };
            auto value = 0.0;
            const auto nothing = [] {};
            report("own unchanged", measure(own, frames, nothing));
            report("own unchanged with a store in the world", measure(unused, frames, nothing));
            report("global unchanged", measure(global, frames, nothing));
            report("own set per effect", measure(own, frames, [&] {
                value += 1;
                const double values[3] = {value, 0, 0};
                for (auto &frame : own.frames) check(frame.host->setGameProperty("Wind", values, 3), "set");
            }));
            const auto before = global.heard;
            report("global set once", measure(global, frames, [&] {
                value += 1;
                const double values[3] = {value, 0, 0};
                check(globals->setProperty(wind, values, 3), "set");
            }));
            if (global.heard - before != count * static_cast<std::size_t>(frames) * kLbRounds) throw std::runtime_error("A value did not arrive.");
            // The call alone.
            const auto start = Clock::now();
            for (auto index = 0; index < 100000; ++index)
            {
                value += 1;
                const double values[3] = {value, 0, 0};
                check(globals->setProperty(wind, values, 3), "set");
            }
            std::cout << count << ",the set call alone,," << std::chrono::duration<double, std::nano>(Clock::now() - start).count() / 100000 << '\n';
        }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
