// #128 limits and costs (docs/design/limits-and-costs.md): the limit registry generated from Editor/Assets/Limits/Limits.json
// and one effect's statistics (advance timing, engine report, engine-counted drops). CPU particle counts and drops per
// system are covered in CpuParticleTests (world) and the .NET --statistics suite (host through the C ABI).
#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include <algorithm>
#include <array>
#include "../TestCheck.h"
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {
using namespace liberafx;

void registry()
{
    auto ids = std::set<std::string>{};
    auto classes = std::array<int, 3>{};
    for (const auto& entry : limits::kLbLimits)
    {
        LIBERAFX_CHECK(entry.id && *entry.id && ids.insert(entry.id).second);
        LIBERAFX_CHECK(entry.title && *entry.title && entry.value && *entry.value);
        ++classes[static_cast<int>(entry.limitClass)];
        LIBERAFX_CHECK(findLimit(entry.id) == &entry);
    }
    // Every class has entries: temporary limits, guards for missing features and real constraints.
    LIBERAFX_CHECK(classes[0] > 0 && classes[1] > 0 && classes[2] > 0);
    LIBERAFX_CHECK(findLimit("no-such-limit") == nullptr && findLimit(nullptr) == nullptr);
    LIBERAFX_CHECK(std::strcmp(limitClassName(limits::LimitClass::Constraint), "real constraint") == 0);
    for (const auto& counter : limits::kLbCounters)
    {
        LIBERAFX_CHECK(counter.id && *counter.id && counter.kind && counter.limit);
        LIBERAFX_CHECK(!*counter.limit || findLimit(counter.limit));
    }
    LIBERAFX_CHECK(std::strcmp(counterEntry(StatisticsCounter::CpuSpawns).limit, "cpu-particle-capacity") == 0);
    LIBERAFX_CHECK(std::strcmp(counterEntry(StatisticsCounter::ParticleFieldTruncations).limit, "particle-field-points") == 0);
    LIBERAFX_CHECK(counterEntry(StatisticsCounter::FluidDrops).engine && counterEntry(StatisticsCounter::VisibilitySkips).engine);
    LIBERAFX_CHECK(counterEntry(StatisticsCounter::RendererMissing).engine);
    LIBERAFX_CHECK(counterEntry(StatisticsCounter::GpuEventSpawns).engine);
    LIBERAFX_CHECK(std::strcmp(counterEntry(StatisticsCounter::GpuEventSpawns).limit, "gpu-particle-capacity") == 0);
    LIBERAFX_CHECK(!counterEntry(StatisticsCounter::CpuSpawns).engine);
}

// A Time node and the host clock nodes: a host without CPU particles (the CoordinateTimeTests package).
auto timeOnly() -> SpawnablePackage
{
    auto package = SpawnablePackage{};
    package.autoDestroyWhenIdle = false;
    auto& bytes = package.parentBytecode;
    bytes.resize(16 + 6 * 256);
    std::memcpy(bytes.data(), "LFXB", 4); bytes[4] = 5; bytes[6] = 1; bytes[8] = 6; bytes[13] = 1;
    for (auto index = 0u; index < 6; ++index) {
        auto* op = bytes.data() + 16 + index * 256;
        op[15] = static_cast<std::uint8_t>(index + 1);
        op[16] = index == 0 ? 2 : 40; op[17] = 1;
        if (index == 0) { std::memset(op + 24, 255, 8); continue; }
        const auto type = std::array<std::uint8_t,16>{0xc9,0x82,0xe1,0xbe,0x8f,0x78,0x4d,0x28,
            0x9a,0x65,0x4f,0x4a,0xa4,0x52,0x49,static_cast<std::uint8_t>(0xe5 + index)};
        std::copy(type.begin(), type.end(), op + 24); op[40] = 1;
        for (auto input = 0u; input < 4; ++input) std::memset(op + 48 + input * 8, 255, 4);
        std::memset(op + 208, 255, 16);
    }
    package.parentBytecode = runtime_test_fixture::promoteSimpleProgram(package.parentBytecode);
    return package;
}

void hostStatistics()
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(timeOnly(), {}, host) == Result::Ok);
    auto stats = EffectStatistics{};
    auto systems = std::vector<SystemStatistics>{{}};
    LIBERAFX_CHECK(host->statistics(stats, &systems) == Result::Ok);
    LIBERAFX_CHECK(stats.advanceCount == 0 && stats.cpuParticles == 0 && systems.empty());
    for (auto frame = 0; frame < 3; ++frame) LIBERAFX_CHECK(host->advance(frame / 60.0, 1 / 60.0) == Result::Ok);
    LIBERAFX_CHECK(host->statistics(stats) == Result::Ok);
    LIBERAFX_CHECK(stats.advanceCount == 3 && stats.advanceMaxNs >= stats.advanceLastNs && stats.advanceTotalNs >= stats.advanceMaxNs);

    // The engine's report replaces the previous one; engine counters add up; runtime counters cannot be faked.
    auto report = EngineStatistics{};
    report.gpuCapacity = 4096; report.gpuBytes = 1 << 20; report.vertices = 400; report.gpuTimeNs = 12000; report.instances = 9;
    report.gpuTimeValid = true;
    host->reportEngineStatistics(report);
    // A fluid that the pool left out: each counts, the first one is said.
    auto said = std::string{};
    LIBERAFX_CHECK(!host->nextPointSetMessage(said));
    host->fluidLeftOut({gpu::FluidGridKind::Fluid3D, 64, 64, 32}, 16ull << 20);
    host->fluidLeftOut({gpu::FluidGridKind::Fluid2D, 256, 256, 1}, 16ull << 20);
    LIBERAFX_CHECK(host->nextPointSetMessage(said) && said.rfind("A Fluid 3D of 64 x 64 x 32 cells does not run: it needs 18 MiB, and all fluids of the game together may have 16 MiB", 0) == 0);
    LIBERAFX_CHECK(!host->nextPointSetMessage(said));
    host->modelWithoutMaterial("/Game/FX/Rock", 1); // #647
    LIBERAFX_CHECK(host->nextPointSetMessage(said) && said.rfind("The model '/Game/FX/Rock' has no material in slot 1, so this part of it has a plain look.", 0) == 0);
    LIBERAFX_CHECK(!host->nextPointSetMessage(said));
    host->decalsLeftOut("Floor", 8); // #546
    host->decalsLeftOut("Wall", 8);
    LIBERAFX_CHECK(host->nextPointSetMessage(said) && said.rfind("The mesh 'Floor' has more than 8 decals, and this renderer draws at most 8 on one mesh", 0) == 0);
    LIBERAFX_CHECK(!host->nextPointSetMessage(said));
    // #622: one that waits for the graphics card is said once, too, and is no fluid that was left out.
    host->fluidHeldBack({gpu::FluidGridKind::Fluid3D, 64, 64, 32});
    host->fluidHeldBack({gpu::FluidGridKind::Fluid2D, 256, 256, 1});
    LIBERAFX_CHECK(host->nextPointSetMessage(said) && said.rfind("A Fluid 3D of 64 x 64 x 32 cells runs slower than the effect", 0) == 0);
    LIBERAFX_CHECK(!host->nextPointSetMessage(said));
    LIBERAFX_CHECK(host->addEngineCount(StatisticsCounter::VisibilitySkips, 5) == Result::Ok);
    LIBERAFX_CHECK(host->addEngineCount(StatisticsCounter::VisibilitySkips, 1) == Result::Ok);
    LIBERAFX_CHECK(host->addEngineCount(StatisticsCounter::RendererMissing, 1) == Result::Ok);
    LIBERAFX_CHECK(host->addEngineCount(StatisticsCounter::CpuSpawns, 1) == Result::InvalidArgument);
    LIBERAFX_CHECK(host->addEngineCount(StatisticsCounter::Count, 1) == Result::InvalidArgument);
    LIBERAFX_CHECK(host->statistics(stats) == Result::Ok);
    LIBERAFX_CHECK(stats.engine.gpuCapacity == 4096 && stats.engine.vertices == 400 && stats.engine.instances == 9 && stats.engine.gpuTimeValid);
    LIBERAFX_CHECK(stats.counters[static_cast<std::size_t>(StatisticsCounter::FluidDrops)] == 2);
    LIBERAFX_CHECK(stats.counters[static_cast<std::size_t>(StatisticsCounter::VisibilitySkips)] == 6);
    LIBERAFX_CHECK(stats.counters[static_cast<std::size_t>(StatisticsCounter::RendererMissing)] == 1);
    LIBERAFX_CHECK(stats.counters[static_cast<std::size_t>(StatisticsCounter::CpuSpawns)] == 0);
    report = {};
    report.vertices = 8;
    host->reportEngineStatistics(report);
    LIBERAFX_CHECK(host->statistics(stats) == Result::Ok && stats.engine.vertices == 8 && stats.engine.gpuCapacity == 0);
}

// When an engine collects: in the first frame, then every quarter of a second of unscaled time, and at once for what cannot wait.
void statisticsTurn()
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(timeOnly(), {}, host) == Result::Ok);
    auto turns = [&host, frame = 0](int frames) mutable {
        auto taken = std::vector<int>{};
        for (auto index = 0; index < frames; ++index, ++frame)
        {
            LIBERAFX_CHECK(host->advance(frame / 60.0, 1 / 60.0) == Result::Ok);
            if (host->takeStatisticsTurn()) taken.push_back(frame);
        }
        return taken;
    };
    LIBERAFX_CHECK((turns(46) == std::vector<int>{0, 15, 30, 45}));
    LIBERAFX_CHECK(!host->takeStatisticsTurn());
    // A message does not wait; once it is read, the quarter of a second begins anew.
    host->fluidLeftOut({gpu::FluidGridKind::Fluid2D, 256, 256, 1}, 16ull << 20);
    LIBERAFX_CHECK(host->takeStatisticsTurn());
    auto said = std::string{};
    LIBERAFX_CHECK(host->nextPointSetMessage(said) && !host->takeStatisticsTurn());
    // What is counted between two turns stays counted.
    LIBERAFX_CHECK(turns(5).empty() && host->addEngineCount(StatisticsCounter::GpuEventSpawns, 3) == Result::Ok);
    LIBERAFX_CHECK(turns(5).empty() && host->addEngineCount(StatisticsCounter::GpuEventSpawns, 4) == Result::Ok);
    auto counted = decltype(EffectStatistics::counters){};
    LIBERAFX_CHECK(turns(6).size() == 1 && host->counters(counted) == Result::Ok);
    LIBERAFX_CHECK(counted[static_cast<std::size_t>(StatisticsCounter::GpuEventSpawns)] == 7);
    // The last frame of a play always has one: nobody asks after it.
    LIBERAFX_CHECK(host->finish(0) == Result::Ok && host->rootFinished() && host->takeStatisticsTurn());
}
} // namespace

int main()
{
    registry();
    statisticsTurn();
    hostStatistics();
    return 0;
}
