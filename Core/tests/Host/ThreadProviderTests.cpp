// #251 (docs/design/thread-provider.md): the game's threads. 120 effects of four sizes (two big enough for lanes)
// advanced 120 frames by one effect world on one thread, on a parallel-for (form A, 2 and 8 lanes) and on the game's
// own worker threads (form B, 1 and 7 workers), with the frames in order, reversed and shuffled: every particle of
// every effect equal bit for bit. Also the WorkerThreads contract (every task once, stop, bad indices).
// Without fixtures (the everyday native-ctest) the same comparison runs on 120 effects built here: CPU systems with
// empty programs (emission, ids, ages, retirement and the scheduling of the three phases, no particle math).
#include <thread>
#include "../Vm/ProgramFixture.h"
#include "../TestThreads.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbStatistics.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::thread_provider_tests {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
void checkAt(Result value, int line)
{
    if (value != Result::Ok)
        throw std::runtime_error("Unexpected status " + std::to_string(static_cast<int>(value)) + " at line " +
                                 std::to_string(line));
}
#define check(value) checkAt((value), __LINE__)

struct Effect final {
    SpawnablePackage package;
    std::array<std::uint8_t, 16> system{};
    std::uint64_t weight = 0; // §6b: the compiler's weight from <fixture>.weight (0 = built in, none)
};
// A CPU system with empty Spawn/Update programs (the layout CpuParticleTests' payload() writes).
auto built(std::uint32_t capacity, std::uint32_t burst, double rate) -> Effect
{
    using Bytes = std::vector<std::uint8_t>;
    const auto u32 = [](Bytes& bytes, std::uint32_t value) {
        for (auto index = 0u; index < 4; ++index) bytes.push_back(static_cast<std::uint8_t>(value >> (index * 8)));
    };
    const auto number = [](Bytes& bytes, double value) {
        auto bits = std::uint64_t{};
        std::memcpy(&bits, &value, sizeof(bits));
        for (auto index = 0u; index < 8; ++index) bytes.push_back(static_cast<std::uint8_t>(bits >> (index * 8)));
    };
    const auto program = runtime_test_fixture::promoteSimpleProgram({'L', 'F', 'X', 'B', 2, 0, 1, 0, 0, 0, 0, 0, 96, 0, 0, 0});
    auto bytes = Bytes{};
    u32(bytes, formatVersions::kLbCpuParticlePackage);
    u32(bytes, 1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    u32(bytes, capacity);
    u32(bytes, 1234);
    u32(bytes, 32);
    number(bytes, rate);
    u32(bytes, burst);
    number(bytes, 0); // reserved
    bytes.resize(bytes.size() + 16, 0);
    u32(bytes, 0);
    u32(bytes, 0);
    bytes.resize(bytes.size() + 16, 0);
    u32(bytes, 0);
    bytes.push_back(1);
    for (auto stage = 0u; stage < 2; ++stage)
    {
        bytes.resize(bytes.size() + 16, 0);
        u32(bytes, static_cast<std::uint32_t>(program.size()));
        bytes.insert(bytes.end(), program.begin(), program.end());
        u32(bytes, 0);
    }
    u32(bytes, 0);
    bytes.push_back(0);
    u32(bytes, 0xffffffffu);
    u32(bytes, 0xffffffffu);
    u32(bytes, 0); // No Constraint (#469).
    u32(bytes, 0);
    u32(bytes, 0);
    u32(bytes, 0);
    auto effect = Effect{};
    effect.package.parentBytecode = program;
    effect.package.cpuPrograms = std::move(bytes);
    effect.package.autoDestroyWhenIdle = false;
    std::copy_n(effect.package.cpuPrograms.data() + 8, 16, effect.system.data());
    return effect;
}

auto load(const std::string& path) -> Effect
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Missing fixture " + path);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto effect = Effect{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), effect.package));
    require(effect.package.cpuPrograms.size() > 24, "Expected a CPU particle fixture: " + path);
    std::copy_n(effect.package.cpuPrograms.data() + 8, 16, effect.system.data());
    // §6b: the weight the compiler wrote next to the fixture is the one the package carries.
    auto weightFile = std::ifstream(path.substr(0, path.size() - 5) + ".weight");
    require(weightFile >> effect.weight && effect.weight > 0, "Missing compiled weight for " + path);
    require(effect.package.costWeight == effect.weight, "The package cost weight is not the compiled one: " + path);
    return effect;
}

enum class Order { InOrder, Reversed, Shuffled, ShuffledEachFrame };
struct Config final {
    const char* name;
    Threads threads;
    Order order;
    std::size_t bigEffectWork = 2048;
    EffectSchedule schedule = EffectSchedule::Adaptive;
    bool async = false; // #256: every advance on another thread (claimOwnerThread there and back)
};
struct Run final {
    std::vector<std::uint64_t> digests; // per effect
    std::size_t big = 0, parallel = 0, liveParticles = 0;
    double frameMilliseconds = 0; // per frame, steady state (frames kWarmupFrames.. averaged)
};

inline void mix(std::uint64_t& hash, const void* data, std::size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (auto index = std::size_t{}; index < size; ++index) hash = (hash ^ bytes[index]) * 1099511628211ull;
}

auto run(const std::vector<Effect>& effects, const std::vector<std::size_t>& kinds, const Config& config) -> Run
{
    auto hosts = std::vector<std::unique_ptr<SpawnableHost>>(kinds.size());
    for (auto index = std::size_t{}; index < kinds.size(); ++index)
    {
        check(SpawnableHost::create(effects[kinds[index]].package, {}, hosts[index]));
        check(hosts[index]->setTimeScale(0.5 + static_cast<double>(index % 5) * 0.25));
    }
    auto options = EffectWorldOptions{};
    options.maximumEffects = kinds.size();
    options.threads = config.threads;
    options.minimumParallelWork = 0;
    options.bigEffectWork = config.bigEffectWork;
    options.schedule = config.schedule;
    auto world = std::unique_ptr<EffectWorld>{};
    check(EffectWorld::create(options, world));
    auto order = std::vector<std::size_t>(kinds.size());
    for (auto index = std::size_t{}; index < order.size(); ++index) order[index] = index;
    auto random = std::mt19937{251};
    if (config.order == Order::Reversed) std::reverse(order.begin(), order.end());
    if (config.order == Order::Shuffled) std::shuffle(order.begin(), order.end(), random);
    auto frames = std::vector<EffectFrame>(kinds.size());
    auto result = Run{};
    auto time = 0.0;
    constexpr auto kWarmupFrames = 20;
    auto start = std::chrono::steady_clock::now();
    for (auto frame = 0; frame < 120; ++frame)
    {
        if (frame == kWarmupFrames) start = std::chrono::steady_clock::now();
        const auto delta = frame == 0 ? 0.0 : frame % 7 == 0 ? .1 : 1.0 / 60;
        time += delta;
        if (config.order == Order::ShuffledEachFrame) std::shuffle(order.begin(), order.end(), random);
        for (auto slot = std::size_t{}; slot < order.size(); ++slot) frames[slot] = {hosts[order[slot]].get(), time, delta};
        if (config.async)
        {
            // #256: the advance on a task thread (the engine's game work would run here), then the world comes back.
            require(world->setViews(nullptr, 0) == Result::Ok, "The owner sets views before the task claims the world.");
            auto status = Result::NotReady;
            auto task = std::thread([&] {
                check(world->claimOwnerThread());
                status = world->advance(frames.data(), frames.size(), delta);
            });
            task.join();
            require(world->setViews(nullptr, 0) == Result::Busy, "The game thread used the world the task claimed.");
            check(world->claimOwnerThread());
            check(status);
        }
        else check(world->advance(frames.data(), frames.size(), delta));
        for (const auto& entry : frames) check(entry.result);
        result.big = std::max(result.big, world->stats().lastBigEffects);
        result.parallel = std::max(result.parallel, world->stats().lastParallelEffects);
    }
    result.frameMilliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / (120 - kWarmupFrames);
    // §6a/§6b: every effect was measured (its EWMA is in its statistics) and carries its work estimate and the
    // compiled weight the scheduler ordered it by before that.
    for (auto index = std::size_t{}; index < hosts.size(); ++index)
    {
        auto statistics = EffectStatistics{};
        check(hosts[index]->statistics(statistics, nullptr));
        require(statistics.scheduleCostNs > 0 && statistics.scheduleWork > 0, "An effect's schedule cost was not measured.");
        require(statistics.scheduleWeight == effects[kinds[index]].weight &&
                    hosts[index]->costWeight() == effects[kinds[index]].weight,
                "The compiled cost weight did not reach the scheduler.");
    }
    for (auto index = std::size_t{}; index < hosts.size(); ++index)
    {
        auto hash = std::uint64_t{1469598103934665603ull};
        auto count = std::size_t{};
        const auto& system = effects[kinds[index]].system;
        check(hosts[index]->cpuParticleCount(system.data(), count));
        result.liveParticles += count;
        mix(hash, &count, sizeof(count));
        for (auto particle = std::size_t{}; particle < count; ++particle)
        {
            auto snapshot = CpuParticleSnapshot{};
            auto timing = CpuParticleTiming{};
            check(hosts[index]->cpuParticleAt(system.data(), particle, snapshot));
            check(hosts[index]->cpuParticleTiming({}, system.data(), particle, timing));
            mix(hash, &snapshot, sizeof(snapshot));
            mix(hash, &timing.age, sizeof(timing.age));
            mix(hash, &timing.life, sizeof(timing.life));
        }
        result.digests.push_back(hash);
    }
    return result;
}

void workerThreadsContract()
{
    auto created = std::unique_ptr<WorkerThreads>{};
    require(WorkerThreads::create(0, created) == Result::InvalidArgument, "Zero workers accepted.");
    require(WorkerThreads::create(kLbMaxThreadLanes, created) == Result::InvalidArgument, "Too many workers accepted.");
    auto workers = test_threads::TestWorkerThreads{7};
    const auto threads = workers.threads();
    require(threads.lanes == 8 && threads.parallel(), "Form B lanes are not workers + 1.");
    struct Counts final {
        std::array<std::atomic<int>, 5000> hits{};
    };
    auto counts = std::make_unique<Counts>();
    for (auto round = 0; round < 50; ++round)
        parallelFor(threads, 5000, [](void* context, std::uint32_t index) noexcept {
            static_cast<Counts*>(context)->hits[index].fetch_add(1);
        }, counts.get());
    for (const auto& hit : counts->hits) require(hit.load() == 50, "A task ran twice or never.");
    // A stopped (or never started) set of workers runs on the caller.
    check(WorkerThreads::create(2, created));
    require(created->workerMain(5) == Result::InvalidArgument, "An out-of-range worker index was accepted.");
    auto ran = std::atomic<int>{0};
    parallelFor(created->threads(), 10, [](void* context, std::uint32_t) noexcept {
        static_cast<std::atomic<int>*>(context)->fetch_add(1);
    }, &ran);
    require(ran.load() == 10, "Workers that never started stalled or lost a batch.");
    created->stop();
    require(created->workerMain(0) == Result::Ok, "workerMain did not return after stop.");
    require(created->workerMain(0) == Result::InvalidArgument, "A worker index was accepted twice.");
}
} // namespace liberafx::thread_provider_tests

namespace liberafx::thread_provider_tests {
// #259: the three orders (§6a) timed against each other, rounds interleaved so a slow moment hits them all alike;
// the median and the fastest of each, ms per frame. Two sets: the mixed 120 effects, and 119 small effects with one
// 10000-particle effect last in frame order and no big phase (where the order alone decides when it starts).
void scheduleTiming(const std::vector<Effect>& effects, const std::vector<std::size_t>& mixed, Threads threads,
                    const Run& reference, int rounds)
{
    auto skewed = std::vector<std::size_t>(120, 0);
    skewed.back() = 3;
    const std::pair<const char*, EffectSchedule> schedules[] = {
        {"adaptive (measured time)", EffectSchedule::Adaptive},
        {"static (weight only)", EffectSchedule::Static},
        {"frame order", EffectSchedule::None}};
    for (const auto set : {0, 1})
    {
        const auto& kinds = set == 0 ? mixed : skewed;
        const auto big = set == 0 ? std::size_t{2048} : ~std::size_t{};
        auto times = std::vector<std::vector<double>>(3);
        auto digests = std::vector<std::vector<std::uint64_t>>(3);
        for (auto round = 0; round < rounds; ++round)
            for (auto index = 0; index < 3; ++index)
            {
                const auto result = run(effects, kinds, {"timing", threads, Order::InOrder, big, schedules[index].second});
                times[index].push_back(result.frameMilliseconds);
                if (round == 0) digests[index] = result.digests;
            }
        require(digests[0] == digests[1] && digests[1] == digests[2], "The schedules changed a result.");
        if (set == 0) require(digests[0] == reference.digests, "The timing set differs from one thread.");
        std::cout << "schedule timing, " << (set == 0 ? "120 mixed effects" : "119 small + 1 big last, no big phase")
                  << ", " << (threads.parallel() ? threads.lanes : 1u) << " lanes, " << rounds << " rounds:\n";
        for (auto index = 0; index < 3; ++index)
        {
            auto sorted = times[index];
            std::sort(sorted.begin(), sorted.end());
            std::cout << "  " << schedules[index].first << ": median " << sorted[sorted.size() / 2] << " ms/frame, fastest "
                      << sorted.front() << ", slowest " << sorted.back() << "\n";
        }
    }
}
} // namespace liberafx::thread_provider_tests

int main(int argc, char** argv)
{
    using namespace liberafx;
    using namespace liberafx::thread_provider_tests;
    try
    {
        workerThreadsContract();
        auto effects = std::vector<Effect>{};
        // #259: --schedule-timing ROUNDS (after the fixture folder) times the three orders on a quiet machine.
        auto timingRounds = 0;
        for (auto index = 1; index + 1 < argc; ++index)
            if (std::string(argv[index]) == "--schedule-timing") timingRounds = std::stoi(argv[index + 1]);
        const auto fixtures = argc >= 2 && std::string(argv[1]) != "--schedule-timing";
        if (fixtures)
        {
            const auto root = std::string(argv[1]);
            for (const auto* name : {"CpuFountain-100", "CpuFountain-512", "CpuFountain-1000", "CpuFountain-10000"})
                effects.push_back(load(root + "/" + name + ".lfxp"));
        }
        else
        {
            // Sizes like the fixtures': a steady stream, bursts, and two big systems.
            effects.push_back(built(100, 10, 60));
            effects.push_back(built(512, 50, 300));
            effects.push_back(built(1000, 100, 600));
            effects.push_back(built(10000, 1000, 6000));
        }
        auto kinds = std::vector<std::size_t>(120, 0);
        for (auto index = std::size_t{}; index < kinds.size(); ++index)
            kinds[index] = index % 60 == 7 ? 3 : index % 15 == 3 ? 2 : index % 4 == 1 ? 1 : 0;
        auto spawn2 = test_threads::SpawnParallelFor{};
        spawn2.lanes = 2;
        auto spawn8 = test_threads::SpawnParallelFor{};
        spawn8.lanes = 8;
        auto workers1 = test_threads::TestWorkerThreads{1};
        auto workers7 = test_threads::TestWorkerThreads{7};
        const auto reference = run(effects, kinds, {"one thread", {}, Order::InOrder});
        const Config configs[] = {
            {"form A, 2 lanes", spawn2.threads(), Order::InOrder},
            {"form A, 8 lanes, reversed", spawn8.threads(), Order::Reversed},
            {"form A, 8 lanes, no big phase", spawn8.threads(), Order::Shuffled, ~std::size_t{}},
            {"form A, 8 lanes, every effect big", spawn8.threads(), Order::InOrder, 0},
            {"form B, 1 worker, shuffled", workers1.threads(), Order::Shuffled},
            {"form B, 7 workers, shuffled every frame", workers7.threads(), Order::ShuffledEachFrame},
            {"one thread, reversed", {}, Order::Reversed},
            // #256 async advance: each frame advances on another thread that claims the world.
            {"form B, 7 workers, advanced on another thread", workers7.threads(), Order::InOrder, 2048, EffectSchedule::Adaptive, true},
            // §6a: the schedule changes the order only; the comparison below also times them.
            {"form B, 7 workers, static schedule", workers7.threads(), Order::InOrder, 2048, EffectSchedule::Static},
            {"form B, 7 workers, frame order", workers7.threads(), Order::InOrder, 2048, EffectSchedule::None},
            {"form B, 7 workers, adaptive schedule", workers7.threads(), Order::InOrder, 2048, EffectSchedule::Adaptive},
        };
        // Timings: milliseconds per frame (steady state, after warm-up) for the whole world.
        std::cout << kinds.size() << " effects, " << reference.liveParticles << " live particles at the last frame\n";
        std::cout << "one thread (1 lane): " << reference.frameMilliseconds << " ms/frame\n";
        for (const auto& config : configs)
        {
            const auto other = run(effects, kinds, config);
            for (auto index = std::size_t{}; index < kinds.size(); ++index)
                require(other.digests[index] == reference.digests[index],
                        std::string(config.name) + ": effect " + std::to_string(index) + " differs from one thread");
            // With 8 lanes the two 10000-particle effects are each more than a lane's share: they run alone with lanes.
            if (config.threads.parallel() && config.bigEffectWork == 2048)
                require(other.parallel > 0 && (config.threads.lanes < 8 || other.big >= 2),
                        std::string(config.name) + ": the big and parallel phases were not both used");
            std::cout << config.name << " (" << (config.threads.parallel() ? config.threads.lanes : 1u) << " lanes): "
                      << other.frameMilliseconds << " ms/frame\n";
        }
        require(spawn8.peak.load() > 1, "The 8-lane parallel-for never ran two tasks at once.");
        if (timingRounds > 0) scheduleTiming(effects, kinds, workers7.threads(), reference, timingRounds);
        std::cout << "Thread provider: 120 " << (fixtures ? "fixture" : "built-in") <<
            " effects x 120 frames bit-identical on one thread, forms A and B, any order.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
