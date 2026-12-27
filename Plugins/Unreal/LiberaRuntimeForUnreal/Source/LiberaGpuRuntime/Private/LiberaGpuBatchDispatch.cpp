// #274 / #278 (docs/design/gpu-children.md): the simulation steps of the systems of one pool (one program content, in
// any effect or package) run as one interpreter pass per kernel over a range of its slots, with the per-instance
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

// One range of pool slots: one pass per kernel over the slots from the first member's to the last one's (#278: the particles live
// there, nothing is copied). Core writes the rows of the members.
void DispatchRange(FRHICommandListImmediate& commandList, const FLiberaGpuPool& pool, uint32 registerWords, TArrayView<const FLbBatchMember> members,
    TArrayView<const uint32> slots, const TArray<FRHITexture*>& textures, const TArray<FVector4f>& memberMappings)
{
    namespace work = liberafx::gpu_work;
    auto& leader = *members[0].State;
    static auto builder = work::Builder{}; // render thread; these three keep their memory
    static auto steps = TArray<work::ParticleStepInput>{};
    static auto places = TArray<work::ParticleBatchMember>{};
    builder.reset();
    steps.Reset(members.Num());
    places.Reset(members.Num());
    for (auto index = 0; index < members.Num(); ++index)
        steps.Add(LiberaGpuParticleStep(*members[index].Frame, pool.Capacity,
            memberMappings.GetData() + index * liberafx::gpu_batch::kLbFieldMappingRows));
    for (auto index = 0; index < members.Num(); ++index) places.Add({slots[index], &steps[index]});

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
    batch.registerWords = registerWords;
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

// The members of one pool in this round, by slot: ranges that fit one dispatch and the register bound.
void DispatchPool(FRHICommandListImmediate& commandList, TArray<FLbBatchMember>& members,
    const TArray<FRHITexture*>& textures, TArray<FVector4f>& mappings)
{
    auto order = TArray<int32>{};
    for (auto index = 0; index < members.Num(); ++index) order.Add(index);
    const auto slotOf = [&](int32 index) { return members[index].State->ParticleResources->PoolSlot->Slot; };
    order.Sort([&](int32 a, int32 b) { return slotOf(a) < slotOf(b); });
    const auto& pool = *members[0].State->ParticleResources->PoolSlot->Pool;
    auto maximumRegisters = uint32(1);
    for (const auto& member : members) maximumRegisters = FMath::Max(maximumRegisters, member.State->MaximumRegisters);
    const auto span = liberafx::gpu_work::particleBatchSlots(pool.Capacity, maximumRegisters);
    auto range = TArray<FLbBatchMember>{};
    auto slots = TArray<uint32>{};
    auto rows = TArray<FVector4f>{};
    const auto flush = [&]
    {
        if (range.Num() == 1) range[0].State->DispatchParticles(commandList, *range[0].Frame, range[0].State->ParticleResources);
        else if (range.Num() > 1) DispatchRange(commandList, pool, maximumRegisters, range, slots, textures, rows);
        range.Reset();
        slots.Reset();
        rows.Reset();
    };
    for (const auto index : order)
    {
        const auto slot = slotOf(index);
        if (!slots.IsEmpty() && slot - slots[0] >= span) flush();
        range.Add(members[index]);
        slots.Add(slot);
        rows.Append(mappings.GetData() + index * liberafx::gpu_batch::kLbFieldMappingRows, liberafx::gpu_batch::kLbFieldMappingRows);
    }
    flush();
}
}

void LiberaGpuDispatchBatches(FRHICommandListImmediate& commandList, TArray<FLiberaGpuBatchEntry>&& entries)
{
    // Round k holds the k-th step of every system: a system's steps stay in order, systems are independent.
    auto rounds = TArray<TArray<int32>>{};
    {
        auto seen = TMap<FLiberaGpuState*, int32>{};
        for (auto index = 0; index < entries.Num(); ++index)
        {
            auto& round = seen.FindOrAdd(entries[index].State.Get(), 0);
            if (rounds.Num() <= round) rounds.AddDefaulted();
            rounds[round++].Add(index);
        }
    }
    for (const auto& round : rounds)
    {
        // Group by pool (#278: one per program content, across effects and packages) in first-appearance order;
        // members that cannot join (no slot yet: their first step allocates it) dispatch alone, as before.
        auto groups = TArray<TArray<FLbBatchMember>>{};
        auto groupOf = TMap<const FLiberaGpuPool*, int32>{};
        for (const auto index : round)
        {
            auto& entry = entries[index];
            auto& state = *entry.State;
            // #250 copies and mixes keep their place among the state's steps (its earlier steps ran in earlier rounds).
            if (entry.Kind == FLiberaGpuBatchEntry::EKind::CapturePrevious)
            {
                state.CaptureRenderPrevious(commandList);
                continue;
            }
            if (entry.Kind == FLiberaGpuBatchEntry::EKind::Blend)
            {
                state.BlendRender(commandList, entry.Alpha);
                continue;
            }
            if (!CanJoin(state))
            {
                state.Dispatch(commandList, entry.Frame);
                continue;
            }
            const auto* pool = state.ParticleResources->PoolSlot->Pool.Get();
            const auto* found = groupOf.Find(pool);
            if (!found) found = &groupOf.Add(pool, groups.AddDefaulted());
            groups[*found].Add({&state, &entry.Frame});
        }
        for (auto& group : groups)
        {
            // A group of one has nothing to share: the plain dispatch at its slot, without the batch's inputs.
            if (group.Num() == 1)
            {
                group[0].State->Dispatch(commandList, *group[0].Frame);
                continue;
            }
            // The same textures as the first member, else alone (a scene-depth capture of its own).
            auto& leader = *group[0].State;
            auto leaderMappings = TArray<FVector4f>{};
            leaderMappings.SetNumUninitialized(liberafx::gpu_batch::kLbFieldMappingRows);
            FRHITexture* leaderTextures[kLbLiberaGpuFlowMapTextureCount] = {};
            leader.PrepareSimulationInputs(*group[0].Frame, leaderMappings.GetData(), leaderTextures);
            auto members = TArray<FLbBatchMember>{};
            auto mappings = TArray<FVector4f>{};
            for (const auto& member : group)
            {
                auto& state = *member.State;
                FRHITexture* textures[kLbLiberaGpuFlowMapTextureCount] = {};
                auto rows = TArray<FVector4f>{};
                rows.SetNumUninitialized(liberafx::gpu_batch::kLbFieldMappingRows);
                state.PrepareSimulationInputs(*member.Frame, rows.GetData(), textures);
                auto sameTextures = SameShape(leader, state);
                for (auto t = 0; t < kLbLiberaGpuFlowMapTextureCount; ++t) sameTextures &= textures[t] == leaderTextures[t];
                if (!sameTextures)
                {
                    state.Dispatch(commandList, *member.Frame);
                    continue;
                }
                if (!Admit(state, *member.Frame)) continue; // Stop/reset revoked this scope
                members.Add(member);
                mappings.Append(rows);
            }
            if (!members.IsEmpty())
                DispatchPool(commandList, members, TArray<FRHITexture*>(leaderTextures, kLbLiberaGpuFlowMapTextureCount), mappings);
        }
    }
}
