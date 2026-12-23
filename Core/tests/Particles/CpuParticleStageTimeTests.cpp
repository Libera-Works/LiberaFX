// #389: Time, Instance Age and an F-Curve without a wire in a CPU particle stage read the time of the effect or Spawnable
// instance the particles belong to, not the particle's age. The fixture (Tests/StageTimeFixtures.cs) says what each system
// writes where. Batching on and off, 1, 2 and 8 lanes and a fixed step.
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../TestThreads.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::cpu_particle_stage_time_tests {
using Id = std::array<std::uint8_t, 16>;
using Ids = std::array<Id, 5>; // the root's time and rate system, the group, its time and rate system

struct Mode final {
    bool batching = false;
    std::uint32_t lanes = 1;
    std::uint16_t fixedStepRate = 0;
    const char* name = "";
};

void require(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
void check(Result result) { require(result == Result::Ok, "Unexpected native result: " + std::to_string(static_cast<int>(result))); }

auto read(const char* path) -> std::vector<std::uint8_t>
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), std::string("Could not read ") + path);
    return {std::istreambuf_iterator<char>(stream), {}};
}

enum class Kind { Time, Rate };

auto near(double left, double right) -> bool { return std::abs(left - right) <= 1e-6 * std::max(1.0, std::abs(right)); }

// Compares what the stages read with their owner's values. Returns how many particles it looked at.
auto compare(SpawnableHost& host, const SpawnableScope& scope, const Id& system, Kind kind, double effectTime, const Mode& mode) -> std::size_t
{
    auto count = std::size_t{};
    check(host.cpuParticleCount(scope, system.data(), count));
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto particle = CpuParticleSnapshot{};
        auto timing = CpuParticleTiming{};
        check(host.cpuParticleAt(scope, system.data(), index, particle));
        check(host.cpuParticleTiming(scope, system.data(), index, timing));
        const auto text = [&](const char* what) {
            return std::string(mode.name) + ": " + what + ": read " + std::to_string(particle.size[0]) + ", " + std::to_string(particle.size[1]) +
                "; its owner's are " + std::to_string(particle.position[0]) + ", " + std::to_string(particle.position[1]) +
                " (age " + std::to_string(timing.age) + ", life " + std::to_string(timing.life) + ")";
        };
        if (kind == Kind::Rate)
        {
            // Emitter Rate counts the particle's own seconds.
            if (mode.fixedStepRate != 0) continue; // the readers mix two steps
            const auto total = 60 * timing.age;
            require(particle.size[0] == std::floor(total - 1e-6) || particle.size[0] == std::floor(total + 1e-6), text("Emitter Rate"));
            continue;
        }
        require(particle.size[0] == particle.position[0] && particle.size[1] == particle.position[1],
            text("Time and F-Curve"));
        require(std::abs(particle.size[1] - 10 - particle.size[0]) < 1e-3 /* its table */, text("an F-Curve without a wire samples the time"));
        if (mode.fixedStepRate != 0) continue; // the readers mix two steps
        require(particle.color[0] == particle.size[0] && near(particle.color[1], particle.position[2]) && near(particle.color[2], effectTime),
            text("Instance Age, its real output or Effect Age"));
        if (timing.age == 0) require(near(timing.life, 1000 + particle.position[0]), text("Time in Spawn"));
    }
    return count;
}

void play(const std::vector<std::uint8_t>& bytes, const Ids& ids, const Mode& mode)
{
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package));
    if (mode.fixedStepRate != 0)
    {
        package.fixedStepRate = mode.fixedStepRate;
        package.fixedStepMaxSteps = 4;
    }
    auto threads = test_threads::SpawnParallelFor{};
    threads.lanes = mode.lanes;
    auto options = SpawnableHostOptions{};
    options.cpuParticleBatching = mode.batching;
    if (mode.lanes > 1) options.threads = threads.threads();
    options.cpuParticlesPerLane = mode.lanes == 1 ? 1024 : 8;
    auto host = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(package, options, host));
    auto child = SpawnableScope{SpawnableScopeKind::Instance, {}, 0};
    std::copy(ids[2].begin(), ids[2].end(), child.containerId);
    auto seen = std::array<std::size_t, 4>{};
    for (auto frame = 0; frame < 150; ++frame)
    {
        const auto time = frame / 60.0;
        if (frame == 40) check(host->fireGameSignal("start"));
        check(host->advance(time, frame == 0 ? 0.0 : 1.0 / 60));
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
            if (event.kind == SpawnableHostEventKind::Spawn) child.instanceId = event.instanceId;
        seen[0] += compare(*host, {}, ids[0], Kind::Time, time, mode);
        seen[1] += compare(*host, {}, ids[1], Kind::Rate, time, mode);
        if (child.instanceId == 0) continue;
        seen[2] += compare(*host, child, ids[3], Kind::Time, time, mode);
        seen[3] += compare(*host, child, ids[4], Kind::Rate, time, mode);
    }
    for (const auto count : seen) require(count > 1000, "A system played almost no particles.");
    // Time and an F-Curve on it keep a stage on the batch path.
    auto effect = EffectStatistics{};
    auto systems = std::vector<SystemStatistics>{};
    check(host->statistics(effect, &systems));
    auto batched = 0;
    for (const auto& system : systems) batched += system.stages[1].fallback == CpuBatchFallback::None;
    require(batched == (mode.batching ? 2 : 0), std::string(mode.name) + ": " + std::to_string(batched) + " Update stages ran in blocks.");
    check(host->stop());
}

// #419: the engine's time does not know of a warm-up, the effect's is so much later, whatever the time scale at the start.
void warmUp(const std::vector<std::uint8_t>& bytes, const Ids& ids, std::uint16_t fixedStepRate)
{
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package));
    package.fixedStepRate = fixedStepRate;
    package.fixedStepMaxSteps = fixedStepRate ? 4 : 0;
    const auto make = [&](double warmupTime) {
        auto own = package;
        own.warmupTime = warmupTime;
        own.warmupRate = 60;
        auto host = std::unique_ptr<SpawnableHost>{};
        check(SpawnableHost::create(own, SpawnableHostOptions{}, host));
        return host;
    };
    const auto warmed = make(1.5), plain = make(0);
    check(warmed->setTimeScale(0.5));
    check(warmed->advance(0, 0));
    for (auto frame = 0; frame <= 90; ++frame) check(plain->advance(frame / 60.0, frame == 0 ? 0 : 1.0 / 60));
    const auto same = [&](double real, const char* when) {
        const auto clock = warmed->timeSnapshot(), other = plain->timeSnapshot();
        require(near(clock.realTime, real) && near(clock.effectTime, other.effectTime), std::string("Warm-up, ") + when + ": the engine's time is " +
            std::to_string(clock.realTime) + ", the effect's " + std::to_string(clock.effectTime) + ", without one " + std::to_string(other.effectTime));
        auto counts = std::array<std::size_t, 2>{};
        check(warmed->cpuParticleCount({}, ids[0].data(), counts[0]));
        check(plain->cpuParticleCount({}, ids[0].data(), counts[1]));
        require(counts[0] == counts[1] && counts[0] > 0, std::string("Warm-up, ") + when + ": " + std::to_string(counts[0]) + " particles, without one " + std::to_string(counts[1]));
    };
    same(0, "the first frame");
    for (auto frame = 1; frame <= 30; ++frame)
    {
        check(warmed->advance(frame / 30.0, 1.0 / 30));
        check(plain->advance((90 + frame) / 60.0, 1.0 / 60));
    }
    same(1, "one second later at half speed");
    check(warmed->setTimeScale(1));
    check(warmed->advanceBy(0.25));
    check(plain->advanceBy(0.25));
    same(1.25, "after an Advance By");
    check(warmed->advance(1.5, 0.25));
    check(plain->advance(2.5, 0.25));
    same(1.5, "after it");
}
} // namespace liberafx::cpu_particle_stage_time_tests

int main(int argc, char** argv)
{
    using namespace liberafx::cpu_particle_stage_time_tests;
    if (argc != 3)
    {
        std::cout << "SKIP: needs the compiler fixtures (CpuStageTime.lfxp, CpuStageTime.ids).\n";
        return 77;
    }
    try
    {
        const auto bytes = read(argv[1]), identities = read(argv[2]);
        auto ids = Ids{};
        require(identities.size() == sizeof(ids), "CpuStageTime.ids does not hold five identities.");
        for (auto index = std::size_t{}; index < ids.size(); ++index) std::copy_n(identities.begin() + index * 16, 16, ids[index].begin());
        for (const auto& mode : {Mode{false, 1, 0, "interpreter"}, Mode{true, 1, 0, "batch"}, Mode{true, 2, 0, "2 lanes"},
                 Mode{true, 8, 0, "8 lanes"}, Mode{false, 1, 45, "interpreter, fixed step"}, Mode{true, 8, 45, "8 lanes, fixed step"}})
            play(bytes, ids, mode);
        for (const auto rate : {0, 60}) warmUp(bytes, ids, static_cast<std::uint16_t>(rate));
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Particle stages read the time of their effect or Spawnable instance.\n";
    return 0;
}
