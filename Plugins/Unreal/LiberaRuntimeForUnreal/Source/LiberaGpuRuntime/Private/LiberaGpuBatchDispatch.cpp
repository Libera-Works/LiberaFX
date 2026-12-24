// #274 / #278 (docs/design/gpu-children.md): the simulation steps of the systems of one pool (one program content, in
// any effect or package) run as one interpreter pass per kernel over a range of its slots, with the per-instance
// values (counts, seed, delta, time, emitter rows) as data in the Instances table. The particles live in the pool, so
// nothing is copied. Time, delta, seed and step count never split a batch.
#include "LiberaGpuState.h"
#include "LiberaGpuPointSetPublish.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"

using liberafx::gpu::kLbGpuParticleStrideBytes;

// The same counters as LiberaGpuParticleDispatch.cpp.
void LiberaGpuCountDispatch(uint64 graphs, uint64 passes, uint64 uploads);
void LiberaGpuCountSimulationGroups(uint64 groups);

namespace
{
// One dispatch covers at most 65535 x 64 threads; a pool slice set stays below this many bytes of particles.
constexpr uint64 kLbBatchMaximumThreads = 65535ull * 64ull;
constexpr uint64 kLbBatchMaximumPoolBytes = 256ull * 1024ull * 1024ull;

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
        state.Capacity > 0 && owner.PoolSlot && owner.Registers && !owner.PhysicalBudget &&
        !owner.bWriteSealed && !owner.ExecutionTrace && !state.Programs.IsEmpty() &&
        state.Programs.Num() == state.Kernels.Num() && !state.Constraints.bEnabled && state.Topologies.IsEmpty() &&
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

void WriteInstanceRows(FVector4f* rows, uint32 slot, uint32 spawnStart, uint32 spawnCount, uint32 spawnTotal,
    const FLiberaGpuFrame& frame)
{
    auto* row = rows + slot * liberafx::gpu_batch::kLbInstanceRows;
    row[0] = FVector4f(FMath::AsFloat(spawnStart), FMath::AsFloat(spawnCount), FMath::AsFloat(spawnTotal),
        FMath::AsFloat(frame.Seed));
    row[1] = FVector4f(frame.Delta, frame.Time, FMath::AsFloat(frame.QualityTier), 1.0f); // w: active (#278)
    row[2] = FVector4f(frame.Position, 0.0f);
    for (auto r = 0; r < 4; ++r)
        row[3 + r] = FVector4f(frame.EmitterTransform.M[r][0], frame.EmitterTransform.M[r][1],
            frame.EmitterTransform.M[r][2], frame.EmitterTransform.M[r][3]);
    row[7] = FVector4f(FMath::AsFloat(slot * liberafx::gpu_batch::kLbFieldMappingRows), 0.0f, 0.0f, 0.0f);
}

// One range of pool slots: one pass per kernel step over the slots [first, first + count) (#278: the particles live
// there, nothing is copied). Rows of slots without a step in this round stay zero, so the shader leaves them alone.
void DispatchRange(FRHICommandListImmediate& commandList, const FLiberaGpuPool& pool, uint32 first, uint32 count,
    TArrayView<const FLbBatchMember> members, TArrayView<const uint32> slots, const TArray<FRHITexture*>& textures,
    const TArray<FVector4f>& memberMappings)
{
    auto& leader = *members[0].State;
    const auto capacity = pool.Capacity;
    auto graphs = uint64(0), passes = uint64(0), uploads = uint64(0);
    FRDGBuilder graph(commandList);
    auto particles = graph.RegisterExternalBuffer(pool.Particles);
    auto customData = graph.RegisterExternalBuffer(pool.CustomData);
    auto maximumRegisters = uint32(0);
    for (const auto& member : members) maximumRegisters = FMath::Max(maximumRegisters, member.State->MaximumRegisters);
    auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4,
        FMath::Max(1u, count * capacity * maximumRegisters)), TEXT("LiberaGpu.BatchRegisters"));
    // Spawn rows and Update rows (both with this step's range); FieldMappings rows of every slot, once.
    auto spawnRows = TArray<FVector4f>{}, updateRows = TArray<FVector4f>{}, mappings = TArray<FVector4f>{};
    spawnRows.SetNumZeroed(count * liberafx::gpu_batch::kLbInstanceRows);
    updateRows.SetNumZeroed(count * liberafx::gpu_batch::kLbInstanceRows);
    mappings.SetNumZeroed(count * liberafx::gpu_batch::kLbFieldMappingRows);
    for (auto index = 0; index < members.Num(); ++index)
    {
        const auto& frame = *members[index].Frame;
        const auto slot = slots[index] - first;
        // The ring wrap is one range: the shader reads (local - start) mod capacity, ids continue across it.
        const auto spawnCount = FMath::Min(frame.SpawnCount, capacity);
        WriteInstanceRows(spawnRows.GetData(), slot, spawnCount ? frame.SpawnStart % capacity : 0u, spawnCount,
            frame.SpawnTotal, frame);
        // #437: Update knows this step's births by the same range.
        WriteInstanceRows(updateRows.GetData(), slot, spawnCount ? frame.SpawnStart % capacity : 0u, spawnCount,
            frame.SpawnTotal, frame);
        FMemory::Memcpy(mappings.GetData() + slot * liberafx::gpu_batch::kLbFieldMappingRows,
            memberMappings.GetData() + index * liberafx::gpu_batch::kLbFieldMappingRows,
            sizeof(FVector4f) * liberafx::gpu_batch::kLbFieldMappingRows);
    }
    // #309: one thread a spawn, the slots' ranges one after another; no spawns in this round, no Spawn pass.
    const auto spawnThreads = liberafx::gpu_batch::assignSpawnThreads(reinterpret_cast<uint8*>(spawnRows.GetData()), count, capacity);
    const auto liveOnly = GLiberaGpuLiveOnly;
    const auto spawns = !liveOnly || spawnThreads != 0;
    const auto upload = [&](const TCHAR* name, const TArray<FVector4f>& rows)
    {
        ++uploads;
        return graph.CreateSRV(CreateStructuredBuffer(graph, name, sizeof(FVector4f), rows.Num(), rows.GetData(),
            rows.Num() * sizeof(FVector4f)));
    };
    const auto spawnInstances = spawns ? upload(TEXT("LiberaGpu.BatchSpawnInstances"), spawnRows) : nullptr;
    const auto updateInstances = upload(TEXT("LiberaGpu.BatchUpdateInstances"), updateRows);
    const auto fieldMappings = upload(TEXT("LiberaGpu.BatchFieldMappings"), mappings);
    // Stand-ins for what a batched program never touches (its fallback reason would have kept it out).
    auto worldFieldWords = 0u;
    auto worldFields = AddLiberaGpuWorldFieldUpload(graph, nullptr, {}, *leader.ProfileName, worldFieldWords);
    ++uploads;
    const auto standIn = [&](uint32 stride, uint32 elements, const TCHAR* name)
    {
        auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(stride, elements), name);
        AddClearUAVPass(graph, graph.CreateUAV(buffer), 0u);
        ++passes;
        return buffer;
    };
    auto trace = standIn(4, 2, TEXT("LiberaGpu.NoExecutionTrace"));
    auto volumeFields = standIn(sizeof(FVector4f), 2, TEXT("LiberaGpu.NoVolumeFields"));
    auto events = standIn(kLbGpuParticleStrideBytes, 1, TEXT("LiberaGpu.NoEvents"));
    auto spawnState = standIn(4, liberafx::gpu::event_spawn::kLbEventSpawnStateWords, TEXT("LiberaGpu.NoSpawnState"));
    auto shader = TShaderMapRef<FLiberaGpuInterpreterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    for (const auto& step : leader.Flow)
    {
        const auto spawn = step.Kind == TEXT("Spawn");
        if (spawn ? !spawns : step.Kind != TEXT("Update")) continue;
        auto parameters = graph.AllocParameters<FLiberaGpuInterpreterCS::FParameters>();
        for (auto textureIndex = 0; textureIndex < kLbLiberaGpuFlowMapTextureCount; ++textureIndex)
            BindFlowMapTexture(*parameters, textureIndex, textures[textureIndex]);
        parameters->LiberaGpuParticles = graph.CreateUAV(particles);
        parameters->LiberaGpuCustomData = graph.CreateUAV(customData);
        parameters->LiberaGpuRegisters = graph.CreateUAV(registers);
        parameters->LiberaGpuInstructions = graph.CreateSRV(graph.RegisterExternalBuffer(leader.Programs[step.Index]));
        parameters->LiberaGpuEvents = graph.CreateUAV(events);
        parameters->LiberaGpuSpawnState = graph.CreateUAV(spawnState);
        parameters->LiberaGpuTrace = graph.CreateUAV(trace);
        parameters->LiberaGpuTracePass = spawn && liveOnly ? liberafx::gpu_batch::kLbSpawnRangePass : 0u;
        parameters->LiberaGpuTraceCount = 0;
        parameters->LiberaGpuWorldFieldData = graph.CreateSRV(worldFields);
        parameters->LiberaGpuWorldFieldWordCount = 0;
        parameters->LiberaGpuVolumeFields = graph.CreateSRV(volumeFields);
        parameters->LiberaGpuFlowMapSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
        parameters->LiberaGpuCapacity = capacity;
        parameters->LiberaGpuParticleBase = first * capacity;
        parameters->LiberaGpuSpawnStart = count; // batched: the slot count
        parameters->LiberaGpuSpawnCount = liberafx::gpu_batch::kLbBatchedSpawnCount;
        parameters->LiberaGpuDeltaTime = 0;
        parameters->LiberaGpuTime = 0;
        parameters->LiberaGpuEmitterSeed = 0;
        parameters->LiberaGpuSpawnTotal = 0;
        parameters->LiberaGpuQualityTier = 0;
        parameters->LiberaGpuEmitterPosition = FVector4f(0, 0, 0, 0);
        for (auto row = 0; row < 4; ++row) parameters->LiberaGpuEmitterRows[row] = FVector4f(0, 0, 0, 0);
        parameters->LiberaGpuFieldMappings = fieldMappings;
        parameters->LiberaGpuInstances = spawn ? spawnInstances : updateInstances;
        ++passes;
        const auto groups = FMath::DivideAndRoundUp(spawn && liveOnly ? spawnThreads : count * capacity, 64u);
        LiberaGpuCountSimulationGroups(groups);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.Interpret.%s x%u", *leader.ProfileName,
            *leader.Kernels[step.Index].Id, members.Num()), shader, parameters,
            FIntVector(groups, 1, 1));
    }
    ++graphs;
    graph.Execute();
    for (const auto& member : members) ++member.State->StepsRecorded;
    LiberaGpuCountDispatch(graphs, passes, uploads);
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
    const auto span = uint32(FMath::Max<uint64>(1, FMath::Min(kLbBatchMaximumThreads / pool.Capacity,
        kLbBatchMaximumPoolBytes / (uint64(pool.Capacity) * 4ull * maximumRegisters))));
    auto range = TArray<FLbBatchMember>{};
    auto slots = TArray<uint32>{};
    auto rows = TArray<FVector4f>{};
    const auto flush = [&]
    {
        if (range.Num() == 1) range[0].State->DispatchParticles(commandList, *range[0].Frame, range[0].State->ParticleResources);
        else if (range.Num() > 1) DispatchRange(commandList, pool, slots[0], slots.Last() - slots[0] + 1, range, slots, textures, rows);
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
