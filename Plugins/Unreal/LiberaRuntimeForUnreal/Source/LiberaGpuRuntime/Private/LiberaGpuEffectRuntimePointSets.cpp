// GPU Point Set sources (#140, docs/design/gpu-point-set-sources.md): the Point Sets a GPU particle program publishes,
// their per-frame snapshots, the scope's installs and the readback for CPU readers.
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"
#include "LiberaGpuPointSetPublish.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "RenderGraphUtils.h"

using liberafx::gpu::kLbGpuParticleStrideBytes;

bool FLiberaGpuState::RecordsEvents() const
{
    return EventCopies() != 0;
}

uint32 FLiberaGpuState::EventCopies() const
{
    auto copies = 0u;
    for (const auto& publish : PointSetPublishes)
        if (liberafx::gpu_point_set::eventKinds(publish->Desc.Events) != 0) copies = FMath::Max(copies, liberafx::gpu_point_set::publishCopies(publish->Desc.Events));
    return copies;
}

void FLiberaGpuState::AddPointSetSnapshotPasses(FRDGBuilder& graph, bool readBack,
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
        const auto topology = publish->Desc.Topology;
        publish->AddSnapshotPasses(graph, liberafx::gpu_point_set::eventKinds(publish->Desc.Events) != 0 ? events : particles,
            Topologies.IsValidIndex(topology) ? &Topologies[topology] : nullptr, *ProfileName, readBack);
    }
}

int32 ULiberaGpuEffectRuntime::GetPointSetPublishCount() const
{
    return State ? State->PointSetPublishes.Num() : 0;
}

const FLiberaGpuPointSetPublishDesc* ULiberaGpuEffectRuntime::GetPointSetPublish(int32 index) const
{
    return State && State->PointSetPublishes.IsValidIndex(index) ? &State->PointSetPublishes[index]->Desc : nullptr;
}

void ULiberaGpuEffectRuntime::SetPointSetScope(TConstArrayView<ULiberaGpuEffectRuntime*> scope)
{
    check(IsInGameThread());
    PointSetInstalls.Reset();
    for (const auto* runtime : scope)
        if (runtime && runtime->State)
            PointSetInstalls.Append(runtime->State->PointSetPublishes);
}

namespace
{
// The sources of one frame's snapshots, on their way from the game thread to the render thread. A list comes back empty with its
// memory, so there are as many as frames under way (#388).
struct FLiberaGpuSnapshotLists
{
    using FList = TArray<TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>>;
    FCriticalSection Lock;
    TArray<FList> Free;

    static FLiberaGpuSnapshotLists& Get()
    {
        static auto& lists = *new FLiberaGpuSnapshotLists; // never destroyed: a command may still give one back at exit
        return lists;
    }
    FList Take()
    {
        FScopeLock lock(&Lock);
        return Free.IsEmpty() ? FList{} : Free.Pop(EAllowShrinking::No);
    }
    void GiveBack(FList&& list)
    {
        list.Reset(); // outside the lock: it may drop the last owner of a state
        FScopeLock lock(&Lock);
        Free.Add(MoveTemp(list));
    }
};
}

void ULiberaGpuEffectRuntime::RecordPointSetSnapshots(TConstArrayView<ULiberaGpuEffectRuntime*> runtimes)
{
    check(IsInGameThread());
    const auto publishes = [](const ULiberaGpuEffectRuntime* runtime)
    {
        return runtime && runtime->bIsPlaying && runtime->State && !runtime->State->PointSetPublishes.IsEmpty() && !runtime->Fluid3DConfiguration;
    };
    if (!runtimes.ContainsByPredicate(publishes)) return;
    auto states = FLiberaGpuSnapshotLists::Get().Take();
    for (const auto* runtime : runtimes)
        if (publishes(runtime)) states.Add(runtime->State);
    // One render command ahead of the frame's simulation commands: every reader sees its sources' previous frame.
    ENQUEUE_RENDER_COMMAND(LiberaGpuPointSetSnapshots)([states = MoveTemp(states)](FRHICommandListImmediate& commandList) mutable
    {
        static auto leases = TArray<FLiberaGpuParticleConsumerLease>{}; // render thread; empty between frames, keeps its memory (#388)
        FRDGBuilder graph(commandList);
        for (const auto& state : states) state->AddPointSetSnapshotPasses(graph, true, leases);
        graph.Execute();
        leases.Reset();
        FLiberaGpuSnapshotLists::Get().GiveBack(MoveTemp(states));
    });
}

void ULiberaGpuEffectRuntime::SetPointSetReadBack(int32 index, bool readBack)
{
    check(IsInGameThread());
    if (State && State->PointSetPublishes.IsValidIndex(index)) State->PointSetPublishes[index]->bReadBack.store(readBack);
}

bool ULiberaGpuEffectRuntime::ConsumePointSet(int32 index, TArray<uint32>& words)
{
    check(IsInGameThread());
    return State && State->PointSetPublishes.IsValidIndex(index) && State->PointSetPublishes[index]->Consume(words);
}

void ULiberaGpuEffectRuntime::StopPointSet(int32 index, TArray<uint32>& words)
{
    check(IsInGameThread());
    if (!State || !State->PointSetPublishes.IsValidIndex(index)) return;
    State->PointSetPublishes[index]->Stop(words);
    ENQUEUE_RENDER_COMMAND(LiberaGpuStopPointSet)([state = State, index](FRHICommandListImmediate& commands)
    {
        const auto& publish = state->PointSetPublishes[index];
        FRDGBuilder graph(commands);
        publish->Forget(graph);
        // What the last step left for the next snapshot: the lines it built and the events it recorded.
        if (state->Topologies.IsValidIndex(publish->Desc.Topology)) state->Topologies[publish->Desc.Topology].bBuilt = false;
        const auto& events = state->ParticleResources->Events;
        if (liberafx::gpu_point_set::eventKinds(publish->Desc.Events) != 0 && events) AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(events)), 0u);
        graph.Execute();
    });
}

void ULiberaGpuEffectRuntime::CountPointSetHandOff(int32 index)
{
    if (index < 0 || index >= 64) return;
    if (PointSetHandOffs.Num() <= index) PointSetHandOffs.SetNumZeroed(index + 1);
    ++PointSetHandOffs[index];
}

int32 ULiberaGpuEffectRuntime::GetPointSetHandOffs(int32 index) const
{
    return PointSetHandOffs.IsValidIndex(index) ? PointSetHandOffs[index] : 0;
}

int32 ULiberaGpuEffectRuntime::GetPointSetReadbacksQueued(int32 index) const
{
    return State && State->PointSetPublishes.IsValidIndex(index) ? State->PointSetPublishes[index]->ReadbacksQueued.load() : 0;
}

#if !UE_BUILD_SHIPPING
bool ULiberaGpuEffectRuntime::ReadPointSetPublishForTest(int32 index, TArray<uint32>& region, TArray<uint8>& particles,
    TArray<FVector4f>& points, TArray<uint32>& segments, TArray<uint32>& counters, FString& report)
{
    region.Reset();
    particles.Reset();
    points.Reset();
    segments.Reset();
    counters.Reset();
    if (!State || GUsingNullRHI || !State->PointSetPublishes.IsValidIndex(index))
    {
        report = TEXT("No playing GPU instance with that Point Set publish.");
        return false;
    }
    auto state = State;
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestPointSetReadback)([state, index, &region, &particles, &points, &segments, &counters,
        &copied, &report](FRHICommandListImmediate& commandList)
    {
        const auto& publish = state->PointSetPublishes[index];
        const auto topologyIndex = publish->Desc.Topology;
        const auto* topology = state->Topologies.IsValidIndex(topologyIndex) ? &state->Topologies[topologyIndex] : nullptr;
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        const auto source = !consumer ? TRefCountPtr<FRDGPooledBuffer>{}
            : liberafx::gpu_point_set::eventKinds(publish->Desc.Events) != 0 ? consumer->Owner->Events : consumer->Owner->Particles;
        if (!source || (topologyIndex >= 0 && (!topology || !topology->bBuilt)))
        {
            report = TEXT("The source has no particles or no built topology yet.");
            return;
        }
        FRHIGPUBufferReadback regionReadback(TEXT("LiberaGpu.TestPointSetRegion"));
        FRHIGPUBufferReadback sourceReadback(TEXT("LiberaGpu.TestPointSetSource"));
        FRHIGPUBufferReadback segmentReadback(TEXT("LiberaGpu.TestPointSetSegments"));
        FRHIGPUBufferReadback counterReadback(TEXT("LiberaGpu.TestPointSetCounters"));
        const auto regionBytes = publish->Desc.RegionWords * 4u;
        const auto sourceBytes = topologyIndex < 0 ? publish->Desc.Slots * kLbGpuParticleStrideBytes : publish->Desc.Slots * 48u;
        const auto segmentBytes = topologyIndex < 0 ? 0u : publish->Desc.Slots * 4u;
        {
            FRDGBuilder graph(commandList);
            auto particleBuffer = graph.RegisterExternalBuffer(source);
            publish->AddSnapshotPasses(graph, particleBuffer, topology, *state->ProfileName, false);
            AddEnqueueCopyPass(graph, &regionReadback, publish->RegisterRegion(graph), regionBytes);
            if (topologyIndex < 0)
            {
                AddEnqueueCopyPass(graph, &sourceReadback, particleBuffer, sourceBytes);
            }
            else
            {
                AddEnqueueCopyPass(graph, &sourceReadback, graph.RegisterExternalBuffer(topology->Points), sourceBytes);
                AddEnqueueCopyPass(graph, &segmentReadback, graph.RegisterExternalBuffer(topology->Segments), segmentBytes);
                AddEnqueueCopyPass(graph, &counterReadback, graph.RegisterExternalBuffer(topology->Counters), 32);
            }
            graph.Execute();
        }
        if (!WaitForLiberaGpuReadback(commandList, regionReadback) || !WaitForLiberaGpuReadback(commandList, sourceReadback) ||
            (topologyIndex >= 0 && (!WaitForLiberaGpuReadback(commandList, segmentReadback) ||
                !WaitForLiberaGpuReadback(commandList, counterReadback))))
        {
            report = TEXT("GPU Point Set readback timed out.");
            return;
        }
        const auto copy = [](FRHIGPUBufferReadback& readback, uint32 bytes, void* out)
        {
            if (const auto* data = readback.Lock(bytes)) FMemory::Memcpy(out, data, bytes);
            readback.Unlock();
        };
        region.SetNumZeroed(int32(publish->Desc.RegionWords));
        copy(regionReadback, regionBytes, region.GetData());
        if (topologyIndex < 0)
        {
            particles.SetNumZeroed(int32(sourceBytes));
            copy(sourceReadback, sourceBytes, particles.GetData());
        }
        else
        {
            points.SetNumZeroed(int32(publish->Desc.Slots * 3u));
            copy(sourceReadback, sourceBytes, points.GetData());
            segments.SetNumZeroed(int32(publish->Desc.Slots));
            copy(segmentReadback, segmentBytes, segments.GetData());
            counters.SetNumZeroed(8);
            copy(counterReadback, 32, counters.GetData());
        }
        copied = true;
    });
    FlushRenderingCommands();
    return copied;
}
#endif
