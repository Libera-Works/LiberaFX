// #128 limits and costs (docs/design/limits-and-costs.md): what one CPU particle world costs and what it dropped.
#include "LbCpuParticlesInternal.h"

namespace liberafx {
using namespace cpu_particle_detail;

auto CpuParticleWorld::fieldTruncations() const noexcept -> FieldTruncations
{
    return {impl_->fieldTruncations, impl_->particleFieldTruncations};
}
void CpuParticleWorld::collectStatistics(std::vector<SystemStatistics>& out, bool live) const
{
    for (const auto& pointer : impl_->systems)
    {
        const auto& system = *pointer;
        auto found = std::find_if(out.begin(), out.end(), [&](const SystemStatistics& item) {
            return std::equal(item.id.begin(), item.id.end(), system.id.begin());
        });
        if (found == out.end())
        {
            out.emplace_back();
            found = std::prev(out.end());
            std::copy(system.id.begin(), system.id.end(), found->id.begin());
        }
        found->droppedSpawns += system.droppedSpawns;
        found->droppedEvents += system.droppedEvents;
        found->droppedSignals += system.droppedSignals;
        if (!live) continue;
        // #144 stage 4: what the system holds now (slots grow lazily), including its VMs and batch plans.
        const auto bytes = system.memoryBytes();
        ++found->scopes;
        found->particles += system.live;
        found->capacity += system.capacity;
        found->bytes += bytes;
    }
}
} // namespace liberafx
