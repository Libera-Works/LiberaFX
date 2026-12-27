// #274 / #278 (docs/design/gpu-children.md §8): the simulation steps that were collected in a frame. Core decides which systems step
// together and in what order (LbGpuStepOrder.h): the systems of one chunk run as one interpreter pass per kernel over its slots, with the
// per-instance values (counts, seed, delta, time, emitter rows) as data in the Instances table. The particles live in the pool, so
// nothing is copied. Time, delta, seed and step count never split a batch.
#include "LiberaGpuState.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuParticleStep.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "liberafx/engine/Gpu/LbGpuStepOrder.h"

namespace gpu_batch = liberafx::gpu_batch;

namespace
{
using FLbStepTextures = TStaticArray<FRHITexture*, kLbLiberaGpuFlowMapTextureCount>;
static_assert(kLbLiberaGpuFlowMapTextureCount == std::tuple_size_v<decltype(gpu_batch::StepEntry::textures)>);

// The slots of the systems that step for the first time, so that they can share that step.
void TakePoolSlots(FRHICommandListImmediate& commandList, const TArray<FLiberaGpuBatchEntry>& entries)
{
    const auto needsSlot = [](const FLiberaGpuBatchEntry& entry)
    {
        return entry.Kind == FLiberaGpuBatchEntry::EKind::Step && entry.State->NeedsPoolSlot() && entry.State->IsOpen(entry.State->ParticleResources.Get());
    };
    if (!entries.ContainsByPredicate(needsSlot)) return;
    FRDGBuilder graph(commandList);
    for (const auto& entry : entries)
        if (needsSlot(entry)) entry.State->TakePoolSlot(graph);
    graph.Execute();
}

// One pass per kernel over the slots of a chunk from the first member's to the last one's. `members`: numbers of entries, by slot;
// `mappings` and `textures` by the number of the entry. Core writes the rows of the members.
void DispatchBatch(FRHICommandListImmediate& commandList, const TArray<FLiberaGpuBatchEntry>& entries, TConstArrayView<uint32> members,
    const TArray<FVector4f>& mappings, const FLbStepTextures& textures)
{
    namespace work = liberafx::gpu_work;
    auto& leader = *entries[members[0]].State;
    const auto& pool = *leader.ParticleResources->PoolSlot->Chunk;
    static auto builder = work::Builder{}; // render thread; these three keep their memory
    static auto steps = TArray<work::ParticleStepInput>{};
    static auto places = TArray<work::ParticleBatchMember>{};
    builder.reset();
    steps.Reset(members.Num());
    places.Reset(members.Num());
    for (const auto member : members)
    {
        const auto& entry = entries[member];
        auto& resources = entry.State->ParticleResources.Get();
        if (!entry.State->BeginStep(entry.Frame, resources)) continue; // Stop or reset revoked this scope
        const auto& step = steps.Add_GetRef(LiberaGpuParticleStep(entry.Frame, pool.Capacity, mappings.GetData() + member * gpu_batch::kLbFieldMappingRows));
        places.Add({resources.PoolSlot->Place.slot, &step}); // steps never grows: it has room for all
        resources.bStepped = true;
        ++entry.State->StepsRecorded;
    }
    if (places.IsEmpty()) return;

    FRDGBuilder graph(commandList);
    leader.BindPrograms(graph); // the same packets as every other member
    auto inputs = FLiberaGpuStepInputs{};
    // A batched program reads no World Fields (its fallback reason would have kept it out).
    auto worldFieldWords = 0u;
    inputs.Add(inputs.Buffers.particles, {graph.RegisterExternalBuffer(pool.Particles)});
    inputs.Add(inputs.Buffers.customData, {graph.RegisterExternalBuffer(pool.CustomData)});
    inputs.Add(inputs.Buffers.worldFields, {AddLiberaGpuWorldFieldUpload(graph, nullptr, {}, *leader.ProfileName, worldFieldWords)});
    for (auto index = 0; index < kLbLiberaGpuFlowMapTextureCount; ++index) inputs.Add(inputs.Buffers.textures[index], {nullptr, nullptr, textures[index]});
    for (const auto& step : leader.Flow)
    {
        const auto spawn = step.Kind == TEXT("Spawn");
        if (!spawn && step.Kind != TEXT("Update")) continue;
        inputs.Add(spawn ? inputs.Buffers.spawnProgram : inputs.Buffers.updateProgram, {graph.RegisterExternalBuffer(leader.Programs[step.Index])});
    }
    auto batch = work::ParticleBatchInput{};
    batch.capacity = pool.Capacity;
    batch.registerWords = leader.MaximumRegisters;
    batch.particleStride = liberafx::gpu::kLbGpuParticleRowBytes;
    batch.spawnPerSlot = GLiberaGpuLiveOnly ? 0 : 1;
    batch.memberCount = uint32(places.Num());
    batch.members = places.GetData();
    work::addParticleBatch(builder, batch, inputs.Buffers);
    AddLiberaGpuParticleWork(graph, builder.view(), inputs, *leader.ProfileName);
    graph.Execute();
    LiberaGpuCountDispatch(1, 0, 1); // the graph, and the World Field words
}
}

void LiberaGpuDispatchBatches(FRHICommandListImmediate& commandList, const TArray<FLiberaGpuBatchEntry>& entries)
{
    // #388: these keep their memory from frame to frame.
    static auto order = gpu_batch::StepOrder{};
    static auto mappings = TArray<FVector4f>{};
    static auto textures = TArray<FLbStepTextures>{};
    TakePoolSlots(commandList, entries);
    order.clear();
    mappings.SetNumUninitialized(entries.Num() * int32(gpu_batch::kLbFieldMappingRows), EAllowShrinking::No);
    textures.SetNumUninitialized(entries.Num(), EAllowShrinking::No);
    for (auto index = 0; index < entries.Num(); ++index)
    {
        const auto& entry = entries[index];
        auto& state = *entry.State;
        auto reported = gpu_batch::StepEntry{};
        reported.system = uint64(reinterpret_cast<UPTRINT>(&state));
        // #250: the copy before a step and the mix after it keep their place among the steps of their system.
        reported.step = entry.Kind == FLiberaGpuBatchEntry::EKind::Step;
        reported.fallback = state.BatchFallback;
        if (reported.step && state.ParticleResources->PoolSlot)
        {
            reported.place = state.ParticleResources->PoolSlot->Place;
            state.PrepareSimulationInputs(entry.Frame, mappings.GetData() + index * gpu_batch::kLbFieldMappingRows, textures[index].GetData());
            for (auto slot = 0; slot < kLbLiberaGpuFlowMapTextureCount; ++slot)
                reported.textures[slot] = uint64(reinterpret_cast<UPTRINT>(textures[index][slot]));
        }
        order.add(reported);
    }
    for (const auto& run : order.plan())
    {
        const auto members = TConstArrayView<uint32>(order.entries().data() + run.first, int32(run.count));
        const auto& entry = entries[members[0]];
        if (run.batch) DispatchBatch(commandList, entries, members, mappings, textures[members[0]]);
        else if (entry.Kind == FLiberaGpuBatchEntry::EKind::CapturePrevious) entry.State->CaptureRenderPrevious(commandList);
        else if (entry.Kind == FLiberaGpuBatchEntry::EKind::Blend) entry.State->BlendRender(commandList, entry.Alpha);
        else entry.State->Dispatch(commandList, entry.Frame);
    }
}
