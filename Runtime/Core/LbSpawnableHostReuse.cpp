#include <algorithm>
#include "LbSpawnableHostInternal.h"

namespace liberafx
{
void SpawnableHost::Impl::configureExecutionSafety() noexcept
{
    callbackReuseSafe = callbackWorkerSafe = callbackPreparationSafe = true;
    const auto usedBy = [](const auto &bindings, const CustomNodeDescriptor &descriptor)
    {
        return std::any_of(bindings.begin(), bindings.end(), [&](const auto &binding)
                           { return binding.descriptor && sameCustomNodeDescriptor(*binding.descriptor, descriptor); });
    };
    auto builtinCount = std::size_t{};
    const auto *builtins = cpuEmitterNodes(builtinCount);
    for (const auto &descriptor : projectDescriptors)
    {
        if (std::any_of(builtins, builtins + builtinCount,
                        [&](const auto &builtin) { return sameCustomNodeDescriptor(builtin, descriptor); }))
        {
            continue;
        }
        auto used = usedBy(parentBindings, descriptor) || (cpuParticles && cpuParticles->usesDescriptor(descriptor));
        for (const auto &state : templates)
        {
            used = used || usedBy(state->bindings, descriptor) ||
                   (state->cpuDescriptorWorld && state->cpuDescriptorWorld->usesDescriptor(descriptor));
        }
        if (!used)
        {
            continue;
        }
        const auto policy =
            std::find_if(options.customNodePolicies.begin(), options.customNodePolicies.end(),
                         [&](const auto &item) { return sameCustomNodeDescriptor(item.descriptor, descriptor); });
        const auto declared = policy != options.customNodePolicies.end();
        callbackReuseSafe &= declared && policy->reusable;
        callbackWorkerSafe &= declared && policy->workerSafe;
        callbackPreparationSafe &= declared && policy->parallelPreparation;
    }
}
Result SpawnableHost::Impl::recycleCpuWorld(TemplateState &state, InstanceInfo &instance) noexcept
{
    if (!instance.cpuParticles)
    {
        return Result::Ok;
    }
    // #264: an instance ending while its advance waits for its template's group advances first, as it did before.
    if (const auto flushed = flushCpuStep(instance); flushed != Result::Ok) return flushed;
    // #109: keep the instance's counted drops before its world is reset or released.
    const auto drops = instance.cpuParticles->drops();
    retiredDrops.spawns += drops.spawns;
    retiredDrops.events += drops.events;
    retiredDrops.signals += drops.signals;
    // #128: per-system drop counts and Field truncations outlive the scope too.
    try { instance.cpuParticles->collectStatistics(retiredSystems, false); }
    catch (...) { return Result::InsufficientWork; }
    const auto truncations = instance.cpuParticles->fieldTruncations();
    retiredTruncations.fields += truncations.fields;
    retiredTruncations.particleFields += truncations.particleFields;
    // #257: every host keeps the worlds of ended instances for its next spawns when they can be reset (a launcher
    // spawns the same template again and again); a prepared host has reserved the bank, another grows it here.
    if (!retainForPool && (!options.recycleInstanceWorlds || !instance.cpuParticles->supportsPoolReuse()))
    {
        return Result::Ok;
    }
    auto result = instance.cpuParticles->resetForPoolReuse();
    if (result == Result::Ok && options.cpuTopologyJournal)
    {
        result = instance.cpuParticles->enableAllLifecycleJournals(options.cpuTopologyJournalCapacityPerSystem);
    }
    if (result != Result::Ok)
    {
        // A host that is not prepared releases the world with its instance instead (as before #257).
        if (!retainForPool) instance.cpuParticles.reset();
        return retainForPool ? result : Result::Ok;
    }
    // Storage is reserved before playback. Never allocate a bank entry on return.
    if (state.idleCpuWorlds.size() == state.idleCpuWorlds.capacity())
    {
        if (retainForPool) return Result::InsufficientWork;
        try { state.idleCpuWorlds.reserve(std::max<std::size_t>(8, state.idleCpuWorlds.capacity() * 2)); }
        catch (...) { return Result::Ok; } // not kept: the world is released with its instance
    }
    state.idleCpuWorlds.push_back(instance.cpuParticles.release());
    return Result::Ok;
}
Result SpawnableHost::Impl::prepareIdleCpuWorlds(TemplateState &state, std::size_t target) noexcept
{
    // The bank was reserved to maxActivePerTemplate, so neither growth nor a return reallocates it.
    try
    {
        while (state.preparedCpuWorlds < target)
        {
            auto world = std::unique_ptr<CpuParticleWorld>{};
            auto result = CpuParticleWorld::create(state.data->cpuPrograms.data(), state.data->cpuPrograms.size(),
                                                   projectDescriptors.data(), projectDescriptors.size(), world,
                                                   options.cpuParticleBatching);
            if (result != Result::Ok)
            {
                return result;
            }
            world->usePointSetMeshes(&pointSetMeshes);
            if (result = configureCpuStops(*world, state.data->containerId.data()); result != Result::Ok) return result; // #231
            if (options.cpuTopologyJournal)
            {
                result = world->enableAllLifecycleJournals(options.cpuTopologyJournalCapacityPerSystem);
                if (result != Result::Ok)
                {
                    return result;
                }
            }
            state.idleCpuWorlds.push_back(std::move(world));
            ++state.preparedCpuWorlds;
        }
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
Result SpawnableHost::prepareForPoolReuse() noexcept
{
    if (!supportsPoolReuse())
    {
        return Result::UnsupportedBinary;
    }
    auto &host = *impl_;
    try
    {
        // A prepared host's playback frames are allocation-free: its own CPU systems hold every slot now instead of
        // growing them on the first spawns (child worlds still grow theirs as a spawn needs them).
        if (host.cpuParticles)
        {
            const auto reserved = host.cpuParticles->reserveAllSlots();
            if (reserved != Result::Ok)
            {
                return reserved;
            }
        }
        for (auto &state : host.templates)
        {
            // #153: a few slots now; a spawn past them makes more (child storage grows like the idle worlds).
            auto result = state->pool->prepareStorage(Impl::kLbPreparedWorldsPerTemplate);
            if (result != Result::Ok)
            {
                return result;
            }
            state->instances.reserve(host.options.maxActivePerTemplate);
            state->idleCpuWorlds.reserve(host.options.maxActivePerTemplate);
            if (state->data->cpuPrograms.empty())
            {
                continue;
            }
            result = host.prepareIdleCpuWorlds(
                *state, std::min(host.options.maxActivePerTemplate, Impl::kLbPreparedWorldsPerTemplate));
            if (result != Result::Ok)
            {
                return result;
            }
        }
        // #128: returning a scope merges its per-system drop counts into retiredSystems. Reserve one entry per
        // distinct system of every template now, so a return never grows the vector.
        auto systems = std::size_t{};
        for (const auto &state : host.templates)
        {
            if (!state->idleCpuWorlds.empty() && state->idleCpuWorlds.front())
            {
                systems += state->idleCpuWorlds.front()->systemCount();
            }
        }
        host.retiredSystems.reserve(host.retiredSystems.size() + systems);
        // #120: captureWorldFields' Local Field scratch (owner per live instance, one scope's age chain).
        host.captureOwners.reserve(host.templates.size() * host.options.maxActivePerTemplate);
        host.captureScopeTimes.reserve(Impl::kLbMaxScopeDepth + 2);
        host.retainForPool = true;
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}
} // namespace liberafx

namespace liberafx {
CpuParticleWorld::Drops SpawnableHost::cpuParticleDrops() const noexcept
{
    auto total = impl_->retiredDrops;
    if (impl_->cpuParticles)
    {
        const auto drops = impl_->cpuParticles->drops();
        total.spawns += drops.spawns;
        total.events += drops.events;
        total.signals += drops.signals;
    }
    for (const auto& state : impl_->templates)
    {
        if (!state) continue;
        for (const auto& instance : state->instances)
        {
            if (!instance.cpuParticles) continue;
            const auto drops = instance.cpuParticles->drops();
            total.spawns += drops.spawns;
            total.events += drops.events;
            total.signals += drops.signals;
        }
    }
    return total;
}
} // namespace liberafx
