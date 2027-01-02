#include "../TestThreads.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"
#include <array>
#include <atomic>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace liberafx::effect_world_tests
{
void require(bool value, const char *message)
{
    if (!value)
    {
        throw std::runtime_error(message);
    }
}
void checkAt(Result value, int line)
{
    if (value != Result::Ok)
        throw std::runtime_error("Unexpected effect-world status " +
            std::to_string(static_cast<int>(value)) + " at line " + std::to_string(line));
}
#define check(value) checkAt((value), __LINE__)
Result debug(void *, const DebugNodeVisit &) noexcept
{
    return Result::Ok;
}
// Null for bytes that are no package.
std::shared_ptr<host::PreparedPools> preparedPools(const std::vector<std::uint8_t> &bytes)
{
    auto plan = std::shared_ptr<const host::EffectPlan>{};
    (void)host::processEffectPlans().get(bytes.data(), bytes.size(), plan);
    return host::PreparedPools::of(plan);
}
void fixture(const char *path, Threads threads = {})
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Missing effect-world fixture.");
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package));
    require(package.cpuPrograms.size() > 24, "Expected CPU particle fixture.");
    std::array<std::uint8_t, 16> system{};
    std::copy_n(package.cpuPrograms.data() + 8, 16, system.data());
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 8;
    // #153: pools grow past their first capacity by default; cap it so the ninth acquire exhausts the pool.
    options.maximumCapacity = 8;
    options.preparationWorkers = 3;
    auto cache = host::PreparedPlaybackCache{};
    const auto pools = preparedPools(bytes);
    check(cache.prepare(pools, options));
    auto compatible = host::PlaybackHost{};
    check(cache.acquireCompatible(pools, options.host, compatible));
    compatible.reset();
    auto incompatibleHost = options.host;
    ++incompatibleHost.maxActivePerTemplate;
    require(cache.acquireCompatible(pools, incompatibleHost, compatible) == Result::NotReady,
            "Changed child capacity acquired an incompatible prepared host.");
    auto otherBackend = options;
    otherBackend.host.topologyBackend = TopologyBackend::ComputeOnly;
    require(cache.acquire(pools, otherBackend, compatible) == Result::NotReady &&
                cache.acquireCompatible(pools, otherBackend.host, compatible) == Result::NotReady,
            "A changed topology backend acquired an incompatible prepared host.");
    auto changed = bytes;
    changed.back() ^= 1;
    require(cache.acquireCompatible(preparedPools(changed), options.host, compatible) == Result::NotReady,
            "Changed asset contents reused a stale prepared package.");
    std::array<host::PlaybackHost, 8> hosts;
    std::array<std::unique_ptr<SpawnableHost>, 8> references;
    std::array<EffectFrame, 8> frames{};
    auto world = std::unique_ptr<EffectWorld>{};
    auto worldOptions = EffectWorldOptions{};
    worldOptions.maximumEffects = 8;
    worldOptions.threads = threads;
    worldOptions.minimumParallelWork = 0;
    check(EffectWorld::create(worldOptions, world));
    auto wrongOwner = Result::Ok;
    std::thread other([&] { wrongOwner = world->advance(nullptr, 0, 0); });
    other.join();
    require(wrongOwner == Result::Busy, "Effect world accepted a different owner thread.");
    for (auto cycle = 0; cycle < 3; ++cycle)
    {
        for (auto index = 0u; index < hosts.size(); ++index)
        {
            check(cache.acquire(pools, options, hosts[index]));
            auto referenceOptions = SpawnableHostOptions{};
            referenceOptions.cpuParticleBatching = false;
            check(SpawnableHost::create(package, referenceOptions, references[index]));
            check(hosts[index]->setTimeScale(index == 0 ? .25 : 1));
            check(references[index]->setTimeScale(index == 0 ? .25 : 1));
        }
        auto excess = host::PlaybackHost{};
        require(cache.acquire(pools, options, excess) == Result::NotReady,
                "Prepared cache grew on exhaustion.");
        frames[0] = {hosts[0].get(), 0, 0};
        frames[1] = frames[0];
        require(world->advance(frames.data(), 2, 1 / 60.0) == Result::InvalidArgument && hosts[0]->timeSnapshot().realTime == 0,
                "Duplicate hosts were not rejected before work.");
        auto target = SpawnableDebugTarget{};
        check(hosts[1]->debugTarget({}, target));
        check(hosts[1]->setDebugHooks(target, {nullptr, debug}));
        frames[1] = {hosts[1].get(), 0, 0};
        require(world->advance(frames.data(), 2, 1 / 60.0) == Result::Busy, "Debug callbacks ran on the shared workers.");
        check(hosts[1]->setDebugHooks(target, {}));
        auto time = 0.0;
        for (auto frame = 0; frame < 120; ++frame)
        {
            const auto delta = frame == 0 ? 0.0 : frame % 7 == 0 ? .1 : 1.0 / 60;
            time += delta;
            for (auto i = 0u; i < hosts.size(); ++i)
            {
                frames[i] = {hosts[i].get(), time, delta};
            }
            check(world->advance(frames.data(), frames.size(), delta));
            for (auto i = 0u; i < hosts.size(); ++i)
            {
                const auto expected = references[i]->advance(time, delta);
                require(frames[i].result == expected, "World changed host execution result.");
                check(expected);
                std::size_t left = 0, right = 0;
                check(hosts[i]->cpuParticleCount(system.data(), left));
                check(references[i]->cpuParticleCount(system.data(), right));
                require(left == right, "World changed live count.");
                for (auto p = std::size_t{}; p < left; ++p)
                {
                    CpuParticleSnapshot a{}, b{};
                    CpuParticleTiming at{}, bt{};
                    check(hosts[i]->cpuParticleAt(system.data(), p, a));
                    check(references[i]->cpuParticleAt(system.data(), p, b));
                    check(hosts[i]->cpuParticleTiming({}, system.data(), p, at));
                    check(references[i]->cpuParticleTiming({}, system.data(), p, bt));
                    require(std::memcmp(&a, &b, sizeof(a)) == 0 && std::memcmp(&at, &bt, sizeof(at)) == 0,
                            "World/SoA changed particle state or order.");
                }
            }
            if (frame == 75)
            {
                for (auto i = 0u; i < hosts.size(); ++i)
                {
                    check(hosts[i]->finish());
                    check(references[i]->finish());
                }
            }
        }
        check(hosts[0]->forceTerminate({}));
        for (auto &value : hosts)
        {
            value.reset();
        }
    }
    // #386: a frame is measured to the nearest view of its own scene.
    {
        auto ranked = std::unique_ptr<EffectWorld>{};
        check(EffectWorld::create({}, ranked));
        auto tables = std::array<BudgetTable, 5>{};
        for (auto &table : tables) table.world[0] = 8;
        check(ranked->setBudget(tables.data(), tables.size()));
        check(cache.acquire(pools, options, hosts[0]));
        double origin[3] = {};
        hosts[0]->budgetPosition(origin);
        const double views[] = {origin[0] + 10, origin[1], origin[2], origin[0] + 4, origin[1], origin[2], origin[0] + 2, origin[1], origin[2]};
        const std::uint64_t scenes[] = {1, 1, 2};
        const auto distance = [&](std::uint64_t scene) {
            auto frame = EffectFrame{hosts[0].get(), 0, 0};
            frame.scene = scene;
            check(ranked->advance(&frame, 1, 0));
            return hosts[0]->budget().distance;
        };
        check(ranked->setViews(views, 3, scenes));
        require(distance(1) == 4 && distance(2) == 2 && distance(0) == 2 && distance(3) > 1e300,
                "The budget distance is not the nearest view of the effect's scene.");
        check(ranked->setViews(views, 2));
        require(distance(1) == 4 && distance(3) == 4, "Views without scenes do not count for every effect.");
        hosts[0].reset();
    }
    // Cache eviction must not destroy storage held by an outstanding playback.
    check(cache.acquire(pools, options, hosts[0]));
    cache.clear();
    check(hosts[0]->advance(0, 0));
    hosts[0].reset();
    require(world->stats().workers == (threads.parallel() ? threads.lanes : 1u) && world->stats().lastEffects == 8,
            "World lanes/stats changed.");
}
} // namespace liberafx::effect_world_tests
int main(int argc, char **argv)
{
    using namespace liberafx;
    using namespace effect_world_tests;
    try
    {
        auto world = std::unique_ptr<EffectWorld>{};
        auto invalid = EffectWorldOptions{};
        invalid.threads.lanes = 0;
        require(EffectWorld::create(invalid, world) == Result::InvalidArgument, "Zero lanes accepted.");
        check(EffectWorld::create({}, world));
        check(world->advance(nullptr, 0, 0));
        if (argc < 2)
        {
            std::cout << "Effect world option/empty-frame checks passed; compiler fixtures not supplied.\n";
            return 0;
        }
        for (auto i = 1; i < argc; ++i)
        {
            fixture(argv[i]);
            // #251: the game's threads, form A (a parallel-for) and form B (its own threads running workerMain).
            auto engine = test_threads::SpawnParallelFor{};
            engine.lanes = 4;
            fixture(argv[i], engine.threads());
            require(engine.peak.load() <= 4, "Shared executor exceeded its lanes.");
            require(engine.peak.load() > 1, "The game's parallel-for was never used for several effects.");
            auto workers = test_threads::TestWorkerThreads{3};
            fixture(argv[i], workers.threads());
        }
        std::cout << "Shared effects: pool reuse, SoA/interpreter parity, owner/debug/duplicate guards on the game's threads "
                     "(serial, parallel-for, worker threads) passed.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
