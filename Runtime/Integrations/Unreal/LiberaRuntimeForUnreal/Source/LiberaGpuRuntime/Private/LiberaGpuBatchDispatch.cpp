// #274 (docs/design/gpu-children.md): the simulation steps of systems of one template run as one interpreter pass per
// kernel. Stage 1: each member's particles and custom data are copied into a slice of one scratch pool, the pass runs
// over slots x capacity with the per-instance values (counts, seed, delta, time, emitter rows) as data in the Instances
// table, and the slices are copied back. Time, delta, seed and step count never split a batch.
#include "LiberaGpuState.h"
#include "LiberaGpuPointSetPublish.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "liberafx/gpu/LbGpuBatch.h"
#include "liberafx/gpu/LbGpuEventSpawn.h"

// The same counters as LiberaGpuParticleDispatch.cpp.
void LiberaGpuCountDispatch(uint64 graphs, uint64 passes, uint64 uploads);
void LiberaGpuCountPool(uint64 slots, uint64 bytes);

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
        state.Capacity > 0 && owner.Particles && owner.CustomData && owner.Registers && !owner.PhysicalBudget &&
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
    if (owner.ScopeEpoch != state.ScopeEpoch || !liberafx::gpu::captureGeneration(state.ScopeEpoch).isCurrent() ||
        !liberafx::gpu::captureGeneration(owner.Epoch).isCurrent())
        return false;
    state.QualityTier = frame.QualityTier;
    state.ScopeEpoch->invalidate();
    owner.Epoch->invalidate();
    return liberafx::gpu::captureGeneration(state.ScopeEpoch).isCurrent() &&
        liberafx::gpu::captureGeneration(owner.Epoch).isCurrent();
}

void WriteInstanceRows(FVector4f* rows, uint32 slot, uint32 spawnStart, uint32 spawnCount, uint32 spawnTotal,
    const FLiberaGpuFrame& frame)
{
    auto* row = rows + slot * liberafx::gpu_batch::kLbInstanceRows;
    row[0] = FVector4f(FMath::AsFloat(spawnStart), FMath::AsFloat(spawnCount), FMath::AsFloat(spawnTotal),
        FMath::AsFloat(frame.Seed));
    row[1] = FVector4f(frame.Delta, frame.Time, FMath::AsFloat(frame.QualityTier), 0.0f);
    row[2] = FVector4f(frame.Position, 0.0f);
    for (auto r = 0; r < 4; ++r)
        row[3 + r] = FVector4f(frame.EmitterTransform.M[r][0], frame.EmitterTransform.M[r][1],
            frame.EmitterTransform.M[r][2], frame.EmitterTransform.M[r][3]);
    row[7] = FVector4f(FMath::AsFloat(slot * liberafx::gpu_batch::kLbFieldMappingRows), 0.0f, 0.0f, 0.0f);
}

// One pool for the members (same template, same shape, same textures): copy in, one pass per kernel step, copy out.
void DispatchPool(FRHICommandListImmediate& commandList, TArrayView<const FLbBatchMember> members,
    const TArray<FRHITexture*>& textures, const TArray<FVector4f>& mappings)
{
    auto& leader = *members[0].State;
    const auto count = uint32(members.Num());
    const auto capacity = uint32(leader.Capacity);
    const auto customWords = FMath::Max(1u, capacity * leader.CustomFloatStride);
    auto graphs = uint64(0), passes = uint64(0), uploads = uint64(0);
    FRDGBuilder graph(commandList);
    auto particles = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(80, count * capacity),
        TEXT("LiberaGpu.BatchParticles"));
    auto customData = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, count * customWords),
        TEXT("LiberaGpu.BatchCustom"));
    auto maximumRegisters = uint32(0);
    for (const auto& member : members) maximumRegisters = FMath::Max(maximumRegisters, member.State->MaximumRegisters);
    auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4,
        FMath::Max(1u, count * capacity * maximumRegisters)), TEXT("LiberaGpu.BatchRegisters"));
    auto sources = TArray<FRDGBufferRef>{}, customs = TArray<FRDGBufferRef>{};
    for (auto slot = 0u; slot < count; ++slot)
    {
        auto& owner = members[slot].State->ParticleResources.Get();
        sources.Add(graph.RegisterExternalBuffer(owner.Particles));
        customs.Add(graph.RegisterExternalBuffer(owner.CustomData));
        AddCopyBufferPass(graph, particles, uint64(slot) * capacity * 80, sources[slot], 0, uint64(capacity) * 80);
        AddCopyBufferPass(graph, customData, uint64(slot) * customWords * 4, customs[slot], 0, uint64(customWords) * 4);
        passes += 2;
    }
    // Spawn rows (this step's range) and Update rows (no range); FieldMappings rows of every slot, once.
    auto spawnRows = TArray<FVector4f>{}, updateRows = TArray<FVector4f>{};
    spawnRows.SetNumZeroed(count * liberafx::gpu_batch::kLbInstanceRows);
    updateRows.SetNumZeroed(count * liberafx::gpu_batch::kLbInstanceRows);
    for (auto slot = 0u; slot < count; ++slot)
    {
        const auto& frame = *members[slot].Frame;
        // The ring wrap is one range: the shader reads (local - start) mod capacity, ids continue across it.
        const auto spawnCount = FMath::Min(frame.SpawnCount, capacity);
        WriteInstanceRows(spawnRows.GetData(), slot, spawnCount ? frame.SpawnStart % capacity : 0u, spawnCount,
            frame.SpawnTotal, frame);
        WriteInstanceRows(updateRows.GetData(), slot, 0u, 0u, frame.SpawnTotal, frame);
    }
    const auto upload = [&](const TCHAR* name, const TArray<FVector4f>& rows)
    {
        ++uploads;
        return graph.CreateSRV(CreateStructuredBuffer(graph, name, sizeof(FVector4f), rows.Num(), rows.GetData(),
            rows.Num() * sizeof(FVector4f)));
    };
    const auto spawnInstances = upload(TEXT("LiberaGpu.BatchSpawnInstances"), spawnRows);
    const auto updateInstances = upload(TEXT("LiberaGpu.BatchUpdateInstances"), updateRows);
    const auto fieldMappings = upload(TEXT("LiberaGpu.BatchFieldMappings"), mappings);
    // Stand-ins for what a batched program never touches (its fallback reason would have kept it out).
    auto worldFields = AddLiberaGpuWorldFieldUpload(graph, nullptr, {}, *leader.ProfileName);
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
    auto events = standIn(80, 1, TEXT("LiberaGpu.NoEvents"));
    auto spawnState = standIn(4, liberafx::gpu::event_spawn::kLbEventSpawnStateWords, TEXT("LiberaGpu.NoSpawnState"));
    auto shader = TShaderMapRef<FLiberaGpuInterpreterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    for (const auto& step : leader.Flow)
    {
        const auto spawn = step.Kind == TEXT("Spawn");
        if (!spawn && step.Kind != TEXT("Update")) continue;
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
        parameters->LiberaGpuTracePass = 0;
        parameters->LiberaGpuTraceCount = 0;
        parameters->LiberaGpuWorldFieldData = graph.CreateSRV(worldFields);
        parameters->LiberaGpuWorldFieldWordCount = 0;
        parameters->LiberaGpuVolumeFields = graph.CreateSRV(volumeFields);
        parameters->LiberaGpuFlowMapSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
        parameters->LiberaGpuCapacity = capacity;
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
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.Interpret.%s x%u", *leader.ProfileName,
            *leader.Kernels[step.Index].Id, count), shader, parameters,
            FIntVector(FMath::DivideAndRoundUp(count * capacity, 64u), 1, 1));
    }
    for (auto slot = 0u; slot < count; ++slot)
    {
        AddCopyBufferPass(graph, sources[slot], 0, particles, uint64(slot) * capacity * 80, uint64(capacity) * 80);
        AddCopyBufferPass(graph, customs[slot], 0, customData, uint64(slot) * customWords * 4, uint64(customWords) * 4);
        passes += 2;
    }
    ++graphs;
    graph.Execute();
    LiberaGpuCountDispatch(graphs, passes, uploads);
    LiberaGpuCountPool(count, uint64(count) * (uint64(capacity) * (80 + 4ull * maximumRegisters) + 4ull * customWords +
        16ull * (2 * liberafx::gpu_batch::kLbInstanceRows + liberafx::gpu_batch::kLbFieldMappingRows)));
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
        // Group by template in first-appearance order; members that cannot join dispatch alone, as before.
        auto groups = TArray<TArray<FLbBatchMember>>{};
        auto groupOf = TMap<uint64, int32>{};
        for (const auto index : round)
        {
            auto& entry = entries[index];
            auto& state = *entry.State;
            if (!CanJoin(state))
            {
                state.Dispatch(commandList, entry.Frame);
                continue;
            }
            const auto* found = groupOf.Find(state.BatchKey);
            if (!found) found = &groupOf.Add(state.BatchKey, groups.AddDefaulted());
            groups[*found].Add({&state, &entry.Frame});
        }
        for (auto& group : groups)
        {
            // A group of one has nothing to share: the plain dispatch, without the pool's inputs and admission.
            if (group.Num() == 1)
            {
                group[0].State->Dispatch(commandList, *group[0].Frame);
                continue;
            }
            // Same shape and the same textures as the first member, else alone; then in pools that fit one dispatch.
            auto& leader = *group[0].State;
            auto leaderMappings = TArray<FVector4f>{};
            leaderMappings.SetNumUninitialized(liberafx::gpu_batch::kLbFieldMappingRows);
            FRHITexture* leaderTextures[kLbLiberaGpuFlowMapTextureCount] = {};
            leader.PrepareSimulationInputs(*group[0].Frame, leaderMappings.GetData(), leaderTextures);
            auto pool = TArray<FLbBatchMember>{};
            auto mappings = TArray<FVector4f>{};
            const auto capacity = uint64(leader.Capacity);
            const auto bytesPerMember = capacity * (80 + 4ull * FMath::Max(1u, leader.CustomFloatStride) +
                4ull * leader.MaximumRegisters);
            const auto poolMembers = FMath::Max<uint64>(1, FMath::Min(kLbBatchMaximumThreads / capacity,
                kLbBatchMaximumPoolBytes / FMath::Max<uint64>(1, bytesPerMember)));
            const auto flush = [&]
            {
                if (pool.Num() == 1) pool[0].State->DispatchParticles(commandList, *pool[0].Frame, pool[0].State->ParticleResources);
                else if (pool.Num() > 1)
                    DispatchPool(commandList, pool, TArray<FRHITexture*>(leaderTextures, kLbLiberaGpuFlowMapTextureCount), mappings);
                pool.Reset();
                mappings.Reset();
            };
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
                pool.Add(member);
                mappings.Append(rows);
                if (uint64(pool.Num()) == poolMembers) flush();
            }
            flush(); // a pool of one takes the plain path (admitted again there), as before
        }
    }
}
