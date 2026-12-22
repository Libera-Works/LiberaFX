// #316: Current Phase and Phase Time in a CPU particle stage return the phase of the effect or Spawnable instance the
// particles belong to. The fixture (Tests/PhaseFixtures.cs) plays Start, Loop and End at the root and, at other times, in a
// Spawnable instance; further instances start between those signals, so instances of one group, which share their plans and
// working columns (#384), run in different phases in one step. In each system the size holds what the Update stage's own nodes read and the position what the owner's
// nodes give through a Particle Input: x = the phase (1, 2, 3), y = Phase Time. The life is what Spawn read:
// 1000 x phase + Phase Time. Batching on and off, 1, 2 and 8 lanes and a fixed step.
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

namespace liberafx::cpu_particle_phase_tests {
using Id = std::array<std::uint8_t, 16>;
using Ids = std::array<Id, 5>; // the root's select and time system, the group, its select and time system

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

// What one system showed so far.
struct Seen final {
    double phase = 1, seconds = 0;
    bool phases[3]{};
    std::uint32_t births[3]{};
};

// Compares what the stages read with their owner's values.
void compare(SpawnableHost& host, const SpawnableScope& scope, const Id& system, bool select, const Mode& mode, Seen& seen)
{
    auto count = std::size_t{};
    check(host.cpuParticleCount(scope, system.data(), count));
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto particle = CpuParticleSnapshot{};
        auto timing = CpuParticleTiming{};
        check(host.cpuParticleAt(scope, system.data(), index, particle));
        check(host.cpuParticleTiming(scope, system.data(), index, timing));
        require(particle.size[0] == particle.position[0] && particle.size[1] == particle.position[1],
            std::string(mode.name) + ": Update read phase " + std::to_string(particle.size[0]) + ", " + std::to_string(particle.size[1]) +
                " s; its owner's is " + std::to_string(particle.position[0]) + ", " + std::to_string(particle.position[1]) + " s");
        if (mode.fixedStepRate != 0) continue; // the readers mix two steps
        const auto phase = select ? particle.position[0] : 1.0;
        if (timing.age == 0) // born in this step
        {
            const auto expected = static_cast<float>(1000 * phase) + static_cast<float>(particle.position[1]);
            require(timing.life == expected, std::string(mode.name) + ": Spawn read " + std::to_string(timing.life) +
                "; its owner gives " + std::to_string(expected));
            ++seen.births[static_cast<int>(phase) - 1];
        }
        if (index + 1 == count)
        {
            if (select && phase != seen.phase) require(phase > seen.phase && particle.position[1] < seen.seconds,
                "The owner's phases did not play in order, each from 0 s.");
            seen.phase = phase;
            seen.seconds = particle.position[1];
            seen.phases[static_cast<int>(phase) - 1] = true;
        }
    }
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
    options.instanceGroupParticlesPerTask = 1;
    auto host = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(package, options, host));
    auto seen = std::array<Seen, 2>{};
    struct Child final {
        SpawnableScope scope{SpawnableScopeKind::Instance, {}, 0};
        std::array<Seen, 2> seen{};
    };
    auto children = std::vector<Child>{}; // the first plays every phase; a later one may go from Start to End
    auto mixed = 0;
    for (auto frame = 0; frame < 180; ++frame)
    {
        switch (frame)
        {
        case 20: case 60: case 90: case 115: case 150: check(host->fireGameSignal("start")); break;
        case 50: check(host->fireGameSignal("loop")); break;
        case 80: check(host->fireGameSignal("groupLoop")); break;
        case 110: check(host->fireGameSignal("end")); break;
        case 140: check(host->fireGameSignal("groupEnd")); break;
        default: break;
        }
        check(host->advance(frame / 60.0, frame == 0 ? 0.0 : 1.0 / 60));
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
            if (event.kind == SpawnableHostEventKind::Spawn)
            {
                auto& child = children.emplace_back();
                std::copy(ids[2].begin(), ids[2].end(), child.scope.containerId);
                child.scope.instanceId = event.instanceId;
            }
        compare(*host, {}, ids[0], true, mode, seen[0]);
        compare(*host, {}, ids[1], false, mode, seen[1]);
        for (auto& child : children)
        {
            compare(*host, child.scope, ids[3], true, mode, child.seen[0]);
            compare(*host, child.scope, ids[4], false, mode, child.seen[1]);
        }
        if (children.size() > 1 && children.front().seen[0].phase != children.back().seen[0].phase) ++mixed;
    }
    require(children.size() == 5, "The Spawnable Group did not start five times.");
    if (mode.fixedStepRate == 0)
    {
        for (const auto* played : {&seen[0], &children.front().seen[0]})
            for (auto phase = 0; phase < 3; ++phase)
                require(played->phases[phase] && played->births[phase] != 0, std::string(mode.name) +
                    ": a phase was not played, or no particle was born in it.");
        require(mixed > 60, std::string(mode.name) + ": the instances of the group were in one phase.");
    }
    // Both stay on the batch path: an Enum Select that Current Phase drives has a plan for each phase (#151).
    auto effect = EffectStatistics{};
    auto systems = std::vector<SystemStatistics>{};
    check(host->statistics(effect, &systems));
    require(systems.size() == 4, "The fixture does not have four systems.");
    for (const auto& system : systems)
    {
        const auto reason = system.stages[1].fallback;
        require(reason == (mode.batching ? CpuBatchFallback::None : CpuBatchFallback::Disabled),
            std::string(mode.name) + ": an Update stage reported " + cpuBatchFallbackName(reason));
    }
    check(host->stop());
}
} // namespace liberafx::cpu_particle_phase_tests

int main(int argc, char** argv)
{
    using namespace liberafx::cpu_particle_phase_tests;
    if (argc != 3)
    {
        std::cout << "SKIP: needs the compiler fixtures (CpuPhase.lfxp, CpuPhase.ids).\n";
        return 77;
    }
    try
    {
        const auto bytes = read(argv[1]), identities = read(argv[2]);
        auto ids = Ids{};
        require(identities.size() == sizeof(ids), "CpuPhase.ids does not hold five identities.");
        for (auto index = std::size_t{}; index < ids.size(); ++index) std::copy_n(identities.begin() + index * 16, 16, ids[index].begin());
        for (const auto& mode : {Mode{false, 1, 0, "interpreter"}, Mode{true, 1, 0, "batch"}, Mode{true, 2, 0, "2 lanes"},
                 Mode{true, 8, 0, "8 lanes"}, Mode{false, 1, 45, "interpreter, fixed step"}, Mode{true, 8, 45, "8 lanes, fixed step"}})
            play(bytes, ids, mode);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Particle stages read the phase and Phase Time of their effect or Spawnable instance.\n";
    return 0;
}
