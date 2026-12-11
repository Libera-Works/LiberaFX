// #128 limits and costs (docs/design/limits-and-costs.md): one effect's statistics.
#include "LbSpawnableHostInternal.h"

namespace liberafx {

void SpawnableHost::Impl::resetStatistics() noexcept
{
    retiredSystems.clear();
    retiredTruncations = {};
    engineStatistics = {};
    engineCounts = {};
    advanceCount = advanceLastNs = advanceMaxNs = advanceTotalNs = 0;
}

auto SpawnableHost::statistics(EffectStatistics& out, std::vector<SystemStatistics>* systems) const -> Result
{
    out = {};
    const auto& host = *impl_;
    if (host.operationActive) return Result::Busy;
    try
    {
        auto merged = host.retiredSystems;
        // Ended scopes keep their drop counts but are not live: reset their live numbers.
        for (auto& system : merged) system.scopes = 0, system.particles = system.capacity = system.bytes = 0;
        auto truncations = host.retiredTruncations;
        const auto addWorld = [&](const CpuParticleWorld* world) {
            if (!world) return;
            world->collectStatistics(merged, true);
            const auto counted = world->fieldTruncations();
            truncations.fields += counted.fields;
            truncations.particleFields += counted.particleFields;
            ++out.scopes;
        };
        addWorld(host.cpuParticles.get());
        for (const auto& state : host.templates)
        {
            if (!state) continue;
            for (const auto& instance : state->instances) addWorld(instance.cpuParticles.get());
        }
        for (const auto& system : merged)
        {
            if (system.scopes) ++out.systems;
            out.cpuParticles += system.particles;
            out.cpuCapacity += system.capacity;
            out.cpuBytes += system.bytes;
        }
        const auto drops = cpuParticleDrops();
        auto& counters = out.counters;
        counters[static_cast<std::size_t>(StatisticsCounter::CpuSpawns)] = drops.spawns;
        counters[static_cast<std::size_t>(StatisticsCounter::CpuEvents)] = drops.events;
        counters[static_cast<std::size_t>(StatisticsCounter::CpuSignals)] = drops.signals;
        counters[static_cast<std::size_t>(StatisticsCounter::FieldTruncations)] = truncations.fields;
        counters[static_cast<std::size_t>(StatisticsCounter::ParticleFieldTruncations)] = truncations.particleFields;
        for (std::size_t index = 0; index < counters.size(); ++index)
            if (limits::kLbCounters[index].engine) counters[index] = host.engineCounts[index];
        out.advanceCount = host.advanceCount;
        out.advanceLastNs = host.advanceLastNs;
        out.advanceMaxNs = host.advanceMaxNs;
        out.advanceTotalNs = host.advanceTotalNs;
        out.engine = host.engineStatistics;
        if (systems) *systems = std::move(merged);
        return Result::Ok;
    }
    catch (...)
    {
        out = {};
        return Result::InsufficientWork;
    }
}

void SpawnableHost::reportEngineStatistics(const EngineStatistics& values) noexcept
{
    impl_->engineStatistics = values;
}

auto SpawnableHost::addEngineCount(StatisticsCounter counter, std::uint64_t count) noexcept -> Result
{
    const auto index = static_cast<std::size_t>(counter);
    if (index >= impl_->engineCounts.size() || !limits::kLbCounters[index].engine) return Result::InvalidArgument;
    impl_->engineCounts[index] += count;
    return Result::Ok;
}

} // namespace liberafx
