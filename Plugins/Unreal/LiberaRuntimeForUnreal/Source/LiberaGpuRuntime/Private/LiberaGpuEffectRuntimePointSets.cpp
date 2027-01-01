// GPU Point Set sources (#140, docs/design/gpu-point-set-sources.md): the Point Sets a GPU particle program publishes,
// and the snapshots of them.
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"
#include "LiberaGpuPointSetPublish.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "RenderGraphUtils.h"

uint32 FLiberaGpuState::EventCopies() const
{
    auto copies = 0u;
    for (const auto& publish : PointSetPublishes)
        if (publish->OfEvents()) copies = FMath::Max(copies, liberafx::gpu_point_set::publishCopies(publish->Desc->events));
    return copies;
}

void FLiberaGpuState::AddPointSetSnapshotPasses(FRDGBuilder& graph, bool last,
    TArray<FLiberaGpuParticleConsumerLease>& leases)
{
    // #399: a fluid makes its sets itself, after its steps.
    if (PointSetPublishes.IsEmpty() || Volume) return;
    // The particles as the last step left them; the topologies as the last step built them; #175 the Event Points copies
    // the last step recorded (the next step clears them).
    auto particles = FRDGBufferRef{};
    auto events = FRDGBufferRef{};
    if (const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(ParticleResources); consumer && consumer->Owner->Particles)
    {
        particles = graph.RegisterExternalBuffer(consumer->Owner->Particles);
        if (consumer->Owner->Events) events = graph.RegisterExternalBuffer(consumer->Owner->Events);
        leases.Add(*consumer);
    }
    for (const auto& publish : PointSetPublishes)
    {
        const auto topology = publish->FromTopology() ? int32(publish->Desc->topology) : INDEX_NONE;
        publish->AddSnapshotPasses(graph, publish->OfEvents() ? events : particles, ParticleLayout,
            Topologies.IsValidIndex(topology) ? &Topologies[topology] : nullptr, *ProfileName, last);
    }
}

int32 FLiberaGpuEffectRuntime::GetPointSetPublishCount() const
{
    return State ? State->PointSetPublishes.Num() : 0;
}

const liberafx::gpu_payload::PointSetPublish* FLiberaGpuEffectRuntime::GetPointSetPublish(int32 index) const
{
    return State && State->PointSetPublishes.IsValidIndex(index) ? State->PointSetPublishes[index]->Desc.get() : nullptr;
}
