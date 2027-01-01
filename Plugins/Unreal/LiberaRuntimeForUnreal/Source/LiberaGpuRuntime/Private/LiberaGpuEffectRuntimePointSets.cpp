// GPU Point Set sources (#140, docs/design/gpu-point-set-sources.md): the Point Sets a GPU particle program publishes,
// their per-frame snapshots and the scope's installs.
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

int32 ULiberaGpuEffectRuntime::GetPointSetPublishCount() const
{
    return State ? State->PointSetPublishes.Num() : 0;
}

const liberafx::gpu_payload::PointSetPublish* ULiberaGpuEffectRuntime::GetPointSetPublish(int32 index) const
{
    return State && State->PointSetPublishes.IsValidIndex(index) ? State->PointSetPublishes[index]->Desc.get() : nullptr;
}

void ULiberaGpuEffectRuntime::SetPointSetScope(TConstArrayView<ULiberaGpuEffectRuntime*> scope)
{
    check(IsInGameThread());
    PointSetInstalls.Reset();
    for (const auto* runtime : scope)
        if (runtime && runtime->State)
            PointSetInstalls.Append(runtime->State->PointSetPublishes);
}

void ULiberaGpuEffectRuntime::RecordPointSetSnapshots(TConstArrayView<ULiberaGpuEffectRuntime*> runtimes, bool last)
{
    check(IsInGameThread());
    const auto publishes = [](const ULiberaGpuEffectRuntime* runtime)
    {
        return runtime && runtime->bIsPlaying && runtime->State && !runtime->State->PointSetPublishes.IsEmpty() && !runtime->Fluid3DConfiguration;
    };
    if (!runtimes.ContainsByPredicate(publishes)) return;
    using FStates = TLiberaGpuReturnedLists<TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>>; // #388
    auto states = FStates::Get().Take();
    for (const auto* runtime : runtimes)
        if (publishes(runtime)) states.Add(runtime->State);
    // One render command ahead of the frame's simulation commands: every reader sees its sources' previous step.
    ENQUEUE_RENDER_COMMAND(LiberaGpuPointSetSnapshots)([states = MoveTemp(states), last](FRHICommandListImmediate& commandList) mutable
    {
        static auto leases = TArray<FLiberaGpuParticleConsumerLease>{}; // render thread; empty between frames, keeps its memory (#388)
        FRDGBuilder graph(commandList);
        for (const auto& state : states) state->AddPointSetSnapshotPasses(graph, last, leases);
        graph.Execute();
        leases.Reset();
        FStates::Get().GiveBack(MoveTemp(states));
    });
}
