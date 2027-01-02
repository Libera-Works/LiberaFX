// #128 limits and costs (docs/design/limits-and-costs.md): one effect's statistics.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"

namespace liberafx {

auto SpawnableHost::counters(
    std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)>& counters) const noexcept -> Result
{
    counters = {};
    const auto& host = *impl_;
    if (host.operationActive) return Result::Busy;
    auto truncations = host.retiredTruncations;
    const auto addWorld = [&](const CpuParticleWorld* world) {
        if (!world) return;
        const auto counted = world->fieldTruncations();
        truncations.fields += counted.fields;
        truncations.particleFields += counted.particleFields;
    };
    addWorld(host.cpuParticles.get());
    for (const auto& state : host.templates)
    {
        if (!state) continue;
        for (const auto& instance : state->instances) addWorld(instance.cpuParticles.get());
    }
    const auto drops = cpuParticleDrops();
    counters[static_cast<std::size_t>(StatisticsCounter::CpuSpawns)] = drops.spawns;
    counters[static_cast<std::size_t>(StatisticsCounter::CpuEvents)] = drops.events;
    counters[static_cast<std::size_t>(StatisticsCounter::CpuSignals)] = drops.signals;
    counters[static_cast<std::size_t>(StatisticsCounter::FieldTruncations)] = truncations.fields;
    counters[static_cast<std::size_t>(StatisticsCounter::ParticleFieldTruncations)] = truncations.particleFields;
    auto qualityStopSpawns = std::uint64_t{};
    for (const auto& state : host.templates)
        if (state) qualityStopSpawns += state->qualitySkippedSpawns;
    counters[static_cast<std::size_t>(StatisticsCounter::QualityStopSpawns)] = qualityStopSpawns;
    for (const auto& state : host.templates) // #376
    {
        if (!state || !state->pool) continue;
        counters[static_cast<std::size_t>(StatisticsCounter::GroupInstanceRejects)] += state->pool->leftOut(false);
        counters[static_cast<std::size_t>(StatisticsCounter::GroupMemoryRejects)] += state->pool->leftOut(true);
    }
    counters[static_cast<std::size_t>(StatisticsCounter::SignalValueRejects)] = host.valuedSignalRejects; // #257
    if (const auto* properties = host.signalProperties())
        counters[static_cast<std::size_t>(StatisticsCounter::SignalPropertyDrops)] = properties->drops;
    for (std::size_t index = 0; index < counters.size(); ++index)
        if (limits::kLbCounters[index].engine) counters[index] = host.engineCounts[index];
    return Result::Ok;
}

auto instanceLimitText(const InstanceLimitReport& report, std::string_view group, std::string_view setting) -> std::string
{
    auto out = "the Spawnable Group '" + std::string(group) + "' left out " + std::to_string(report.rejected) + " new instance(s), over its " +
        (report.memory ? "memory limit of " + std::to_string(report.limit / 1024) + " KiB. " : "limit of " + std::to_string(report.limit) + " live instances. ") +
        "Check its Life Time against how often it is spawned, and groups inside groups. ";
    if (report.memory)
        out += "If you need that much, raise " + std::string(setting) + ", or memoryPerTemplateKiB in the platform profile, whose value goes first.";
    else if (report.limit < kLbMaxInstancesPerGroup)
        out += "The limit is lowered by " + std::string(setting) + ", or by maxActivePerTemplate in the platform profile, whose value goes first.";
    else out += "A group can not run more.";
    return out;
}

auto SpawnableHost::instanceLimitReport(bool memory, InstanceLimitReport& out) const -> Result
{
    out = {};
    if (impl_->operationActive) return Result::Busy;
    for (const auto& state : impl_->templates)
    {
        const auto rejected = state && state->pool ? state->pool->leftOut(memory) : 0;
        if (rejected <= out.rejected) continue;
        out.containerId = state->data->containerId;
        out.rejected = rejected;
        out.limit = state->pool->limit(memory);
        out.memory = memory;
    }
    return out.rejected ? Result::Ok : Result::NotReady;
}

auto SpawnableHost::groupName(const std::uint8_t containerId[16], std::string& out) const -> Result
{
    return spawnableGroupName(impl_->packageData, containerId, out);
}

auto spawnableGroupName(const SpawnablePackage& package, const std::uint8_t containerId[16], std::string& out) -> Result
{
    out.clear();
    if (!containerId) return Result::InvalidArgument;
    const auto find = [&](const std::uint8_t* id) {
        return std::find_if(package.templates.begin(), package.templates.end(),
            [&](const auto& item) { return std::equal(item.containerId.begin(), item.containerId.end(), id); });
    };
    const auto ownName = [&](std::size_t index) {
        auto at = std::size_t{};
        if (package.groupNames.empty()) return std::string{};
        for (auto item = std::size_t{}; item < index; ++item) at += 1u + package.groupNames[at];
        return std::string(reinterpret_cast<const char*>(package.groupNames.data()) + at + 1, package.groupNames[at]);
    };
    auto group = find(containerId);
    if (group == package.templates.end()) return Result::NodeNotFound;
    out = ownName(static_cast<std::size_t>(group - package.templates.begin()));
    if (out.empty())
    {
        constexpr auto digits = "0123456789abcdef";
        for (auto index = 0; index < 16; ++index)
        {
            if (index == 4 || index == 6 || index == 8 || index == 10) out += '-';
            out += digits[containerId[index] >> 4];
            out += digits[containerId[index] & 15];
        }
    }
    while (group->parentContainerId) // the package's reader refused rings
    {
        group = find(group->parentContainerId->data());
        if (group == package.templates.end()) break;
        if (const auto name = ownName(static_cast<std::size_t>(group - package.templates.begin())); !name.empty())
            out = name + " / " + out;
    }
    return Result::Ok;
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
            // #384: what the group's worlds share.
            if (state->cpuDescriptorWorld) out.cpuBytes += state->cpuDescriptorWorld->sharedBytes();
        }
        for (const auto& system : merged)
        {
            if (system.scopes) ++out.systems;
            out.cpuParticles += system.particles;
            out.cpuCapacity += system.capacity;
            out.cpuBytes += system.bytes;
        }
        (void)counters(out.counters);
        out.advanceCount = host.advanceCount;
        out.advanceLastNs = host.advanceLastNs;
        out.advanceMaxNs = host.advanceMaxNs;
        out.advanceTotalNs = host.advanceTotalNs;
        out.engine = host.engineStatistics;
        out.scheduleWork = simulationWorkEstimate();
        out.scheduleWeight = costWeight();
        out.scheduleCostNs = host.measuredAdvanceSeconds > 0 ? static_cast<std::uint64_t>(host.measuredAdvanceSeconds * 1e9) : 0;
        out.instanceGroups = host.cpuGroupPath;
        if (systems) *systems = std::move(merged);
        return Result::Ok;
    }
    catch (...)
    {
        out = {};
        return Result::InsufficientWork;
    }
}

std::uint64_t SpawnableHost::reservedBytes() const noexcept
{
    const auto& host = *impl_;
    auto bytes = std::uint64_t{sizeof(SpawnableHost) + sizeof(Impl)};
    bytes += host.events.capacity() * sizeof(SpawnableHostEvent) +
             host.pendingForceEvents.capacity() * sizeof(SpawnableHostEvent) +
             host.childGameEvents.bytes();
    if (const auto* properties = host.signalProperties()) bytes += properties->bytes();
    bytes += host.parentProgram.workBytes() + host.parentProgram.parameterValueCount() * sizeof(double);
    if (host.cpuParticles) bytes += host.cpuParticles->reservedBytes();
    for (const auto& state : host.templates)
    {
        if (!state) continue;
        bytes += sizeof(*state) + state->instances.capacity() * sizeof(Impl::InstanceInfo) +
                 state->idleCpuWorlds.capacity() * sizeof(state->idleCpuWorlds.front());
        if (state->pool) bytes += state->pool->reservedBytes();
        if (state->cpuDescriptorWorld) bytes += state->cpuDescriptorWorld->sharedBytes();
        for (const auto& world : state->idleCpuWorlds)
            if (world) bytes += world->reservedBytes();
        for (const auto& instance : state->instances)
            if (instance.cpuParticles) bytes += instance.cpuParticles->reservedBytes();
    }
    return bytes;
}

auto SpawnableHost::takeStatisticsTurn() noexcept -> bool
{
    auto& host = *impl_;
    if (!host.statisticsDue && host.realElapsed - host.statisticsAt < kLbStatisticsSeconds && !host.pointSetMessages.any() &&
        !host.rootScope.finished && !host.rootScope.stopped) return false;
    host.statisticsDue = false;
    host.statisticsAt = host.realElapsed;
    return true;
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

// "A Fluid 3D of 64 x 64 x 32 cells"
static auto fluidName(const gpu::FluidGridKey& fluid) -> std::string
{
    const auto volume = fluid.kind == gpu::FluidGridKind::Fluid3D;
    return std::string("A Fluid ") + (volume ? "3D" : "2D") + " of " + std::to_string(fluid.width) + " x " + std::to_string(fluid.height) +
        (volume ? " x " + std::to_string(fluid.depth) : std::string{}) + " cells";
}

void SpawnableHost::fluidHeldBack(const gpu::FluidGridKey& fluid)
{
    if (std::exchange(impl_->toldFluidHeldBack, true)) return;
    impl_->pointSetMessages.add(fluidName(fluid) +
        " runs slower than the effect: all fluids of the game together ask for more work than the graphics card gets for one picture. With more, a slow"
        " card would not answer in time, and the system would take it away from the game. Use smaller grids, fewer Pressure iterations or fewer Maximum substeps.");
}

void SpawnableHost::fluidLeftOut(const gpu::FluidGridKey& fluid, std::uint64_t cap)
{
    static_cast<void>(addEngineCount(StatisticsCounter::FluidDrops, 1));
    if (std::exchange(impl_->toldFluidLeftOut, true)) return;
    const auto mebibytes = [](std::uint64_t bytes) { return std::to_string((bytes + 1024 * 1024 - 1) / (1024 * 1024)); };
    impl_->pointSetMessages.add(fluidName(fluid) + " does not run: it needs " + mebibytes(gpu::fluidGridBytes(fluid)) +
        " MiB, and all fluids of the game together may have " + mebibytes(cap) +
        " MiB (fluidMemoryMiB in the platform profile). The rest of the effect plays. Use smaller grids, or raise fluidMemoryMiB.");
}

void SpawnableHost::modelWithoutMaterial(std::string_view mesh, std::uint32_t slot)
{
    impl_->pointSetMessages.add("The model '" + std::string(mesh) + "' has no material in slot " + std::to_string(slot) +
        ", so this part of it has a plain look. Give the model a material, or connect one to the Material pin of the Model Renderer.");
}

void SpawnableHost::decalsLeftOut(std::string_view mesh, std::uint32_t most)
{
    if (std::exchange(impl_->toldDecalsLeftOut, true)) return;
    impl_->pointSetMessages.add("The mesh '" + std::string(mesh) + "' has more than " + std::to_string(most) + " decals, and this renderer draws at most " +
        std::to_string(most) + " on one mesh, so some are missing. Split the mesh into smaller ones, or use fewer and larger decals.");
}

} // namespace liberafx
