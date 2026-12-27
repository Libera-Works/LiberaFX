// #274 / #278 (docs/design/gpu-children.md): the simulation steps of the systems of one pool (one program content, in
// any effect or package) run as one interpreter pass per kernel over the slots of a chunk, with the per-instance
// values (counts, seed, delta, time, emitter rows) as data in the Instances table. The particles live in the pool, so
// nothing is copied. Time, delta, seed and step count never split a batch.
#include "LiberaGpuState.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuParticleStep.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"

namespace
{
struct FLbBatchMember
{
    FLiberaGpuState* State = nullptr;
    const FLiberaGpuFrame* Frame = nullptr;
    int32 Group = 0; // in the order in which the chunks appear
    auto Slot() const -> uint32 { return State->ParticleResources->PoolSlot->Place.slot; }
};

// A member may share its template's pass when its buffers exist and nothing of it needs a per-system binding.
bool CanJoin(const FLiberaGpuState& state)
{
    const auto& owner = state.ParticleResources.Get();
    return state.BatchFallback == liberafx::gpu_batch::Fallback::None && !state.bFluid2D && !state.Volume &&
        state.Capacity > 0 && owner.PoolSlot && owner.Registers && !state.Programs.IsEmpty() &&
        state.Programs.Num() == state.Kernels.Num() && state.Constraints.IsEmpty() && state.Topologies.IsEmpty() &&
        !state.FieldReadback && state.ParticleFields.IsEmpty() && state.EventSpawnPerEvent == 0 && !state.RecordsEvents();
}

bool SameShape(const FLiberaGpuState& a, const FLiberaGpuState& b)
{
    if (a.Capacity != b.Capacity || a.CustomFloatStride != b.CustomFloatStride || a.Flow.Num() != b.Flow.Num() ||
        a.Kernels.Num() != b.Kernels.Num())
        return false;
    for (auto index = 0; index < a.Flow.Num(); ++index)
        if (a.Flow[index].Kind != b.Flow[index].Kind || a.Flow[index].Index != b.Flow[index].Index) return false;
    return true;
}

// The same admission as DispatchParticles: the step mutates the live scope.
bool Admit(FLiberaGpuState& state, const FLiberaGpuFrame& frame)
{
    auto& owner = state.ParticleResources.Get();
    if (owner.ScopeEpoch != state.ScopeEpoch || !liberafx::gpu::generationOpen(state.ScopeEpoch) ||
        !liberafx::gpu::generationOpen(owner.Epoch))
        return false;
    state.QualityTier = frame.QualityTier;
    state.Finish = frame.Finish;
    state.ScopeEpoch->invalidate();
    owner.Epoch->invalidate();
    return liberafx::gpu::generationOpen(state.ScopeEpoch) &&
        liberafx::gpu::generationOpen(owner.Epoch);
}

// One pass per kernel over the slots of a chunk from the first member's to the last one's (#278: the particles live there, nothing is
// copied). A chunk is never larger than one dispatch. Core writes the rows of the members, which are in the order of their slots.
void DispatchChunk(FRHICommandListImmediate& commandList, TArrayView<const FLbBatchMember> members, FRHITexture* const* textures,
    const TArray<FVector4f>& memberMappings)
{
    namespace work = liberafx::gpu_work;
    auto& leader = *members[0].State;
    const auto& pool = *leader.ParticleResources->PoolSlot->Chunk;
    static auto builder = work::Builder{}; // render thread; these three keep their memory
    static auto steps = TArray<work::ParticleStepInput>{};
    static auto places = TArray<work::ParticleBatchMember>{};
    builder.reset();
    steps.Reset(members.Num());
    places.Reset(members.Num());
    for (auto index = 0; index < members.Num(); ++index)
        steps.Add(LiberaGpuParticleStep(*members[index].Frame, pool.Capacity,
            memberMappings.GetData() + index * liberafx::gpu_batch::kLbFieldMappingRows));
    for (auto index = 0; index < members.Num(); ++index) places.Add({members[index].Slot(), &steps[index]});

    FRDGBuilder graph(commandList);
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
    batch.registerWords = leader.MaximumRegisters; // the same packets
    batch.particleStride = liberafx::gpu::kLbGpuParticleRowBytes;
    batch.spawnPerSlot = GLiberaGpuLiveOnly ? 0 : 1;
    batch.memberCount = uint32(places.Num());
    batch.members = places.GetData();
    work::addParticleBatch(builder, batch, inputs.Buffers);
    AddLiberaGpuParticleWork(graph, builder.view(), inputs, *leader.ProfileName);
    graph.Execute();
    for (const auto& member : members) ++member.State->StepsRecorded;
    LiberaGpuCountDispatch(1, 0, 1); // the graph, and the World Field words
}

// The members of one chunk in a round, by slot. `mappings`: a list to use, which keeps its memory.
void DispatchGroup(FRHICommandListImmediate& commandList, TArrayView<FLbBatchMember> group, TArray<FVector4f>& mappings)
{
    // A group of one has nothing to share: the plain dispatch at its slot, without the batch's inputs.
    if (group.Num() == 1)
    {
        group[0].State->Dispatch(commandList, *group[0].Frame);
        return;
    }
    // The same textures as the first member, else alone (a scene-depth capture of its own).
    auto& leader = *group[0].State;
    FRHITexture* leaderTextures[kLbLiberaGpuFlowMapTextureCount] = {};
    auto joined = 0;
    mappings.Reset();
    for (auto index = 0; index < group.Num(); ++index)
    {
        const auto member = group[index];
        FRHITexture* textures[kLbLiberaGpuFlowMapTextureCount] = {};
        const auto rows = mappings.AddUninitialized(liberafx::gpu_batch::kLbFieldMappingRows);
        member.State->PrepareSimulationInputs(*member.Frame, mappings.GetData() + rows, textures);
        if (index == 0) FMemory::Memcpy(leaderTextures, textures, sizeof textures);
        const auto same = SameShape(leader, *member.State) && FMemory::Memcmp(leaderTextures, textures, sizeof textures) == 0;
        if (same && Admit(*member.State, *member.Frame))
        {
            group[joined++] = member;
            continue;
        }
        mappings.SetNum(rows, EAllowShrinking::No);
        if (!same) member.State->Dispatch(commandList, *member.Frame); // else: Stop or reset revoked this scope
    }
    if (joined == 1) group[0].State->DispatchParticles(commandList, *group[0].Frame, group[0].State->ParticleResources);
    else if (joined > 1) DispatchChunk(commandList, group.Left(joined), leaderTextures, mappings);
}
}

void LiberaGpuDispatchBatches(FRHICommandListImmediate& commandList, const TArray<FLiberaGpuBatchEntry>& entries)
{
    // #388: these keep their memory from frame to frame.
    static auto stepsOf = TMap<const FLiberaGpuState*, int32>{};
    static auto groupOf = TMap<const FLiberaGpuPoolChunk*, int32>{};
    static auto roundOf = TArray<int32>{};
    static auto members = TArray<FLbBatchMember>{};
    static auto mappings = TArray<FVector4f>{};
    // Round k holds the k-th step of every system: a system's steps stay in order, systems are independent.
    stepsOf.Reset();
    roundOf.Reset(entries.Num());
    auto rounds = 0;
    for (const auto& entry : entries)
    {
        const auto round = stepsOf.FindOrAdd(entry.State.Get(), 0)++;
        roundOf.Add(round);
        rounds = FMath::Max(rounds, round + 1);
    }
    for (auto round = 0; round < rounds; ++round)
    {
        // Group by chunk of a pool (#278: one pool per program content, across effects and packages) in first-appearance order;
        // members that cannot join (no slot yet: their first step allocates it) dispatch alone, as before.
        groupOf.Reset();
        members.Reset();
        for (auto index = 0; index < entries.Num(); ++index)
        {
            if (roundOf[index] != round) continue;
            const auto& entry = entries[index];
            auto& state = *entry.State;
            // #250 copies and mixes keep their place among the state's steps (its earlier steps ran in earlier rounds).
            if (entry.Kind == FLiberaGpuBatchEntry::EKind::CapturePrevious) state.CaptureRenderPrevious(commandList);
            else if (entry.Kind == FLiberaGpuBatchEntry::EKind::Blend) state.BlendRender(commandList, entry.Alpha);
            else if (!CanJoin(state)) state.Dispatch(commandList, entry.Frame);
            else members.Add({&state, &entry.Frame, groupOf.FindOrAdd(state.ParticleResources->PoolSlot->Chunk.Get(), groupOf.Num())});
        }
        members.Sort([](const FLbBatchMember& a, const FLbBatchMember& b) { return a.Group != b.Group ? a.Group < b.Group : a.Slot() < b.Slot(); });
        for (auto first = 0; first < members.Num();)
        {
            auto end = first + 1;
            while (end < members.Num() && members[end].Group == members[first].Group) ++end;
            DispatchGroup(commandList, MakeArrayView(members).Slice(first, end - first), mappings);
            first = end;
        }
    }
}
