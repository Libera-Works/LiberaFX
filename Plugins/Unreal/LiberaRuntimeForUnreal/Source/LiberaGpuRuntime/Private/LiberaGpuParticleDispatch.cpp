// FLiberaGpuState::DispatchParticles: one simulation step of the shared interpreter, its Topology and Field passes.
#include "LiberaGpuState.h"
#include "LiberaGpuConstraints.h"
#include "LiberaGpuPointSetPublish.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include <atomic>

void FLiberaGpuParticleResources::ReadEventSpawnDrops(FRDGBuilder& graph, FRDGBufferRef spawnState, std::atomic<uint64>& drops)
{
    constexpr auto kLbBytes = uint32(liberafx::gpu::event_spawn::kLbEventSpawnStateWords * 4);
    if (bEventSpawnReading)
    {
        if (!EventSpawnReadback.IsReady()) return;
        bEventSpawnReading = false;
        if (const auto* words = static_cast<const uint32*>(EventSpawnReadback.Get().Lock(kLbBytes)))
        {
            drops += liberafx::gpu::event_spawn::droppedSince(EventSpawnDropsSeen, words[liberafx::gpu::event_spawn::kLbEventSpawnDropped]);
            EventSpawnReadback.Get().Unlock();
        }
    }
    if (!bEventsTaken) return;
    bEventsTaken = false;
    bEventSpawnReading = true;
    EventSpawnReadback.Enqueue(graph, spawnState, kLbBytes, TEXT("LiberaGpu.EventSpawnReadback"));
}

using liberafx::gpu::kLbGpuParticleStrideBytes;

// #128: engine-wide GPU time for "stat gpu" (per effect GPU time is not measured: limit gpu-time-per-effect).
DECLARE_GPU_STAT_NAMED(LiberaFxGpuSimulate, TEXT("LiberaFX GPU Simulate"));

namespace
{
std::atomic<uint64> GLiberaGpuGraphs{0}, GLiberaGpuPasses{0}, GLiberaGpuUploads{0}; // #274
std::atomic<uint64> GLiberaGpuSimulationGroups{0}; // #309
std::atomic<uint64> GLiberaGpuStageGroups{0}, GLiberaGpuStagedSystems{0}; // #336
std::atomic<uint64> GLiberaGpuStagePasses{0}, GLiberaGpuStageDispatches{0}, GLiberaGpuLonePasses{0};
std::atomic<int64> GLiberaGpuInstanceWorks{0}, GLiberaGpuKeptInstanceWorks{0}; // #388
}

bool GLiberaGpuLiveOnly = true;

void LiberaGpuCountSimulationGroups(uint64 groups)
{
    GLiberaGpuSimulationGroups += groups;
}

void LiberaGpuCountStages(uint64 systems)
{
    ++GLiberaGpuStageGroups;
    GLiberaGpuStagedSystems += systems;
}

void LiberaGpuCountStagePass(uint64 dispatches)
{
    ++GLiberaGpuStagePasses;
    GLiberaGpuStageDispatches += dispatches;
}

void LiberaGpuCountLonePass()
{
    ++GLiberaGpuLonePasses;
}

void LiberaGpuCountInstanceWork(int64 made, int64 kept)
{
    GLiberaGpuInstanceWorks += made;
    GLiberaGpuKeptInstanceWorks += kept;
}

void LiberaGpuCountDispatch(uint64 graphs, uint64 passes, uint64 uploads)
{
    GLiberaGpuGraphs += graphs;
    GLiberaGpuPasses += passes;
    GLiberaGpuUploads += uploads;
}

std::atomic<int64> GLiberaGpuLiveResources{0};

void LiberaGpuCountParticleResources(int64 change)
{
    GLiberaGpuLiveResources += change;
}

FLiberaGpuDispatchCounts LiberaGpuReadDispatchCounts()
{
    return {GLiberaGpuGraphs.load(), GLiberaGpuPasses.load(), GLiberaGpuUploads.load(),
        uint64(FMath::Max<int64>(0, GLiberaGpuLiveResources.load())), GLiberaGpuSimulationGroups.load(),
        GLiberaGpuStageGroups.load(), GLiberaGpuStagedSystems.load(), GLiberaGpuStagePasses.load(),
        GLiberaGpuStageDispatches.load(), GLiberaGpuLonePasses.load(), uint64(GLiberaGpuInstanceWorks.load()),
        uint64(GLiberaGpuKeptInstanceWorks.load())};
}

auto FLiberaGpuState::DispatchParticles(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame,
    const TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> resourceOwner,
    const FLiberaGpuParticleResources* copySource) -> bool
{
    if (resourceOwner->ScopeEpoch != ScopeEpoch ||
        !liberafx::gpu::generationOpen(ScopeEpoch))
    {
        return false; // Stop/reset revoked this scope, including queued dispatches.
    }
    if (resourceOwner->bWriteSealed || !liberafx::gpu::generationOpen(resourceOwner->Epoch) ||
        (!copySource && resourceOwner->ExecutionTrace))
    {
        UE_LOG(LogTemp, Error, TEXT("Cannot mutate an evidence-bearing Libera GPU candidate through legacy dispatch."));
        return false;
    }
    // #109: Render Graphs of this state follow the tier of the frame being simulated.
    QualityTier = frame.QualityTier;
    Finish = frame.Finish;
    if (!copySource)
    {
        // Direct legacy dispatches (including private verification) mutate
        // the scope too. Inactive writes must not revoke their own source.
        if (resourceOwner->PhysicalBudget)
        {
            if (resourceOwner->Particles)
            {
                return false; // Immutable private bootstrap, never reset in-place.
            }
        }
        else
        {
            ScopeEpoch->invalidate();
        }
    }
    resourceOwner->Epoch->invalidate();
    if (!liberafx::gpu::generationOpen(ScopeEpoch) ||
        !liberafx::gpu::generationOpen(resourceOwner->Epoch))
    {
        return false; // Epoch exhaustion is terminal, never reopen admission.
    }
    FRDGBuilder graph(commandList);
    FRDGBufferRef particles;
    FRDGBufferRef registers;
    FRDGBufferRef customData;
    auto executionTrace = FRDGBufferRef{};
    auto identityIds = FRDGBufferRef{};
    auto expectedBirths = FRDGBufferRef{};
    auto receipt = FRDGBufferRef{};
    auto frameSelector = FRDGBufferRef{};
    auto sourceParticles = FRDGBufferRef{};
    auto sourceIds = FRDGBufferRef{};
    auto sourceReceipt = FRDGBufferRef{};
    if (copySource)
    {
        check(&resourceOwner.Get() != copySource);
        check(!resourceOwner->Particles && !resourceOwner->CustomData && !resourceOwner->Registers);
        executionTrace = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, (uint32(Capacity) + 1) * 2),
            TEXT("LiberaGpu.ExecutionTrace"));
        AddClearUAVPass(graph, graph.CreateUAV(executionTrace), 0);
        resourceOwner->ExecutionTrace = graph.ConvertToExternalBuffer(executionTrace);
#if WITH_DEV_AUTOMATION_TESTS
        resourceOwner->ExecutionPasses = TestTraceFirstOrdinal;
#endif
        const auto copy = [&](const TRefCountPtr<FRDGPooledBuffer>& source,
            const FRDGBufferDesc& description, const TCHAR* name, uint64 bytes)
        {
            auto target = graph.CreateBuffer(description, name);
            AddCopyBufferPass(graph, target, 0, graph.RegisterExternalBuffer(source), 0, bytes);
            return target;
        };
        const auto customCount = FMath::Max(1u, uint32(Capacity) * CustomFloatStride);
        const auto registerCount = FMath::Max(1u, uint32(Capacity) * MaximumRegisters);
        // #278: a pooled source is read at its slot.
        const auto copyAt = [&](const TRefCountPtr<FRDGPooledBuffer>& source, const FRDGBufferDesc& description,
            const TCHAR* name, uint64 offset, uint64 bytes)
        {
            auto target = graph.CreateBuffer(description, name);
            AddCopyBufferPass(graph, target, 0, graph.RegisterExternalBuffer(source), offset, bytes);
            return target;
        };
        particles = copyAt(copySource->ParticleBuffer(), LiberaGpuParticlesDesc(Capacity),
            TEXT("LiberaGpu.InactiveParticles"), uint64(copySource->ParticleBase()) * kLbGpuParticleStrideBytes, uint64(Capacity) * kLbGpuParticleStrideBytes);
        customData = copyAt(copySource->CustomBuffer(), FRDGBufferDesc::CreateStructuredDesc(4, customCount),
            TEXT("LiberaGpu.InactiveCustom"), uint64(copySource->ParticleBase()) * CustomFloatStride * 4, uint64(customCount) * 4);
        registers = copy(copySource->Registers, FRDGBufferDesc::CreateStructuredDesc(4, registerCount),
            TEXT("LiberaGpu.InactiveRegisters"), uint64(registerCount) * 4);
        resourceOwner->Particles = graph.ConvertToExternalBuffer(particles);
        resourceOwner->CustomData = graph.ConvertToExternalBuffer(customData);
        resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
        sourceParticles = copyAt(copySource->ParticleBuffer(), LiberaGpuParticlesDesc(Capacity),
            TEXT("LiberaGpu.InactiveSource"), uint64(copySource->ParticleBase()) * kLbGpuParticleStrideBytes, uint64(Capacity) * kLbGpuParticleStrideBytes);
        identityIds = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(8, Capacity), TEXT("LiberaGpu.IdentityIds"));
        expectedBirths = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Capacity), TEXT("LiberaGpu.ExpectedBirths"));
        receipt = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 9), TEXT("LiberaGpu.ParticleReceipt"));
        frameSelector = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 1), TEXT("LiberaGpu.FrameSelector"));
        AddClearUAVPass(graph, graph.CreateUAV(receipt), 0);
        AddClearUAVPass(graph, graph.CreateUAV(frameSelector), 0);
        resourceOwner->IdentityIds = graph.ConvertToExternalBuffer(identityIds);
        resourceOwner->ExpectedBirths = graph.ConvertToExternalBuffer(expectedBirths);
        resourceOwner->ParticleReceipt = graph.ConvertToExternalBuffer(receipt);
        resourceOwner->FrameSelector = graph.ConvertToExternalBuffer(frameSelector);
        if (copySource->ParticleReceipt)
        {
            sourceIds = graph.RegisterExternalBuffer(copySource->IdentityIds);
            sourceReceipt = graph.RegisterExternalBuffer(copySource->ParticleReceipt);
        }
        else
        {
            const auto zeroId = uint64{};
            const auto zeroReceipt = std::array<uint32, 9>{};
            sourceIds = CreateStructuredBuffer(graph, TEXT("LiberaGpu.EmptyIdentity"), 8, 1, &zeroId, 8);
            sourceReceipt = CreateStructuredBuffer(graph, TEXT("LiberaGpu.EmptyReceipt"), 4, 9, zeroReceipt.data(), 36);
        }
    }
    else if (resourceOwner->PoolSlot || (bPooled && !resourceOwner->Particles && !resourceOwner->PhysicalBudget
#if WITH_DEV_AUTOMATION_TESTS
        && TestInitialParticles.IsEmpty()
#endif
        && (resourceOwner->PoolSlot = LiberaGpuAllocatePoolSlot(graph, BatchKey, uint32(Capacity), CustomFloatStride, Kernels))))
    {
        // #278: particles and custom data in the pool slot; registers stay the system's own scratch.
        particles = graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer());
        customData = graph.RegisterExternalBuffer(resourceOwner->CustomBuffer());
        if (!resourceOwner->Registers)
        {
            registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * MaximumRegisters)), TEXT("LiberaGpu.Registers"));
            resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
            resourceOwner->PreviousParticles = nullptr; // #250: new particles have no previous step
            resourceOwner->bBlended = false;
        }
        else registers = graph.RegisterExternalBuffer(resourceOwner->Registers);
    }
    else
    {
        if (!resourceOwner->CustomData)
        {
            customData = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * CustomFloatStride)), TEXT("LiberaGpu.CustomData"));
            AddClearUAVPass(graph, graph.CreateUAV(customData), 0);
            resourceOwner->CustomData = graph.ConvertToExternalBuffer(customData);
        }
        else
        {
            customData = graph.RegisterExternalBuffer(resourceOwner->CustomData);
        }
        if (!resourceOwner->Particles)
        {
#if WITH_DEV_AUTOMATION_TESTS
            if (TestInitialParticles.Num() == int32(Capacity * kLbGpuParticleStrideBytes))
            {
                particles = CreateStructuredBuffer(graph, TEXT("LiberaGpu.TestParticles"), liberafx::gpu::kLbGpuParticleRowBytes,
                        Capacity * liberafx::gpu::kLbGpuParticleRows, TestInitialParticles.GetData(), TestInitialParticles.Num());
            }
            else
#endif
            {
                particles = graph.CreateBuffer(LiberaGpuParticlesDesc(Capacity), TEXT("LiberaGpu.Particles"));
                AddClearUAVPass(graph, graph.CreateUAV(particles), 0);
            }
            // #225: register words (MaximumRegisters is the largest kernel's word count), word-major.
            registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * MaximumRegisters)), TEXT("LiberaGpu.Registers"));
            resourceOwner->Particles = graph.ConvertToExternalBuffer(particles);
            resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
            // #250: new particles have no previous step (seeds restart with them).
            resourceOwner->PreviousParticles = nullptr;
            resourceOwner->bBlended = false;
        }
        else
        {
            particles = graph.RegisterExternalBuffer(resourceOwner->Particles);
            registers = graph.RegisterExternalBuffer(resourceOwner->Registers);
        }
    }
    const auto recordReceipt = [&](uint32 phase)
    {
        auto parameters = graph.AllocParameters<FLiberaGpuRecordedReceiptCS::FParameters>();
        parameters->LiberaGpuReceiptSourceParticles = graph.CreateSRV(sourceParticles);
        parameters->LiberaGpuReceiptCandidateParticles = graph.CreateSRV(particles);
        parameters->LiberaGpuReceiptSourceIds = graph.CreateSRV(sourceIds);
        parameters->LiberaGpuReceiptSourceReceipt = graph.CreateSRV(sourceReceipt);
        parameters->LiberaGpuReceiptExecutionTrace = graph.CreateSRV(executionTrace);
        parameters->LiberaGpuReceiptCandidateIds = graph.CreateUAV(identityIds);
        parameters->LiberaGpuReceiptExpectedBirths = graph.CreateUAV(expectedBirths);
        parameters->LiberaGpuReceiptReceipt = graph.CreateUAV(receipt);
        parameters->LiberaGpuReceiptFrameSelector = graph.CreateUAV(frameSelector);
        parameters->LiberaGpuReceiptCapacity = Capacity;
        parameters->LiberaGpuReceiptSpawnStart = frame.SpawnStart == uint32(Capacity) ? 0u : frame.SpawnStart;
        parameters->LiberaGpuReceiptSpawnCount = frame.SpawnCount;
        parameters->LiberaGpuReceiptExpectedPasses = phase == 0 ? 1u : resourceOwner->ExecutionPasses;
        parameters->LiberaGpuReceiptBootstrap = copySource->ParticleReceipt ? 0u : 1u;
        parameters->LiberaGpuReceiptSourceSelector = resourceOwner->RecordedSourceSelector;
        parameters->LiberaGpuReceiptPhase = phase;
        parameters->LiberaGpuReceiptScope = FUintVector2(uint32(resourceOwner->RecordedScope), uint32(resourceOwner->RecordedScope >> 32));
        parameters->LiberaGpuReceiptNonce = FUintVector2(uint32(resourceOwner->RecordedNonce), uint32(resourceOwner->RecordedNonce >> 32));
        parameters->LiberaGpuReceiptSourceNonce = FUintVector2(uint32(copySource->RecordedNonce), uint32(copySource->RecordedNonce >> 32));
        TShaderMapRef<FLiberaGpuRecordedReceiptCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.RealReceipt.%u", phase),
            shader, parameters, FIntVector(1, 1, 1));
    };
    if (copySource)
    {
        recordReceipt(0);
    }
    // Program packets are immutable scope inputs, not per-payload scratch.
    // Binding another payload must not append duplicate program resources.
    if (Programs.IsEmpty())
    {
        Programs.Reserve(Kernels.Num());
        for (const auto& kernel : Kernels)
        {
            auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.Program"), 16,
                kernel.Bytes.Num() / 16, kernel.Bytes.GetData(), kernel.Bytes.Num());
            Programs.Add(graph.ConvertToExternalBuffer(program));
        }
    }
    if (copySource || resourceOwner->bStrictRetirement)
    {
        resourceOwner->RecordedPrograms = Programs;
    }
    auto shader = TShaderRef<FLiberaGpuInterpreterCS>(TShaderMapRef<FLiberaGpuInterpreterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)));
    // Untraced frames bind a stand-in trace (LiberaGpuTraceCount = 0 switches tracing off).
    auto traceBuffer = executionTrace;
    if (!traceBuffer)
    {
        traceBuffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 2), TEXT("LiberaGpu.NoExecutionTrace"));
        AddClearUAVPass(graph, graph.CreateUAV(traceBuffer), 0u); ++GLiberaGpuPasses;
    }
    // W6-1: one upload of the World Field bindings for every kernel this frame (a zero word when none). #140: only the
    // words before the GPU Point Set regions are uploaded; the scope's sources install their snapshots there.
    auto worldFieldWords = 0u;
    auto worldFields = AddLiberaGpuWorldFieldUpload(graph, frame.WorldFields.Get(), frame.PointSets, *ProfileName, worldFieldWords);
    ++GLiberaGpuUploads;
    // #175 GPU Event Points: the copies the last frame recorded were read by this frame's snapshot (recorded before the
    // systems step), so the frame's first step starts from a cleared buffer; a cleared stand-in without events.
    auto events = FRDGBufferRef{};
    const auto eventCopies = EventCopies();
    if (eventCopies != 0)
    {
        if (!resourceOwner->Events)
        {
            events = graph.CreateBuffer(LiberaGpuParticlesDesc(uint32(Capacity) * eventCopies), TEXT("LiberaGpu.Events"));
            resourceOwner->Events = graph.ConvertToExternalBuffer(events);
        }
        else
        {
            events = graph.RegisterExternalBuffer(resourceOwner->Events);
        }
    }
    else
    {
        events = graph.CreateBuffer(LiberaGpuParticlesDesc(1), TEXT("LiberaGpu.NoEvents"));
    }
    AddClearUAVPass(graph, graph.CreateUAV(events), 0u); ++GLiberaGpuPasses;
    // #212: SpawnState (its initial words on the first step) and whether this step takes the Event Points: the first
    // step after a new snapshot of the set. Private recorded copies keep the host's range.
    const auto eventSpawn = EventSpawnPerEvent != 0 && !copySource;
    auto spawnState = FRDGBufferRef{};
    auto takeEvents = false;
    if (eventSpawn)
    {
        if (!resourceOwner->SpawnState)
        {
            const auto initial = liberafx::gpu::event_spawn::initialState(EventSpawnSet, EventSpawnPerEvent);
            spawnState = CreateStructuredBuffer(graph, TEXT("LiberaGpu.SpawnState"), 4, uint32(initial.size()), initial.data(),
                uint32(initial.size() * 4));
            resourceOwner->SpawnState = graph.ConvertToExternalBuffer(spawnState);
        }
        else spawnState = graph.RegisterExternalBuffer(resourceOwner->SpawnState);
        for (const auto& publish : frame.PointSets)
            // Core checked that the set is of Event Points; those of a water (#399) have no kinds.
            if (publish && publish->Desc.Set == EventSpawnSet && publish->Snapshots != EventSpawnSeen)
            {
                EventSpawnSeen = publish->Snapshots;
                takeEvents = !frame.EventSpawnEnded;
                resourceOwner->bEventsTaken |= takeEvents;
            }
    }
    else
    {
        spawnState = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, liberafx::gpu::event_spawn::kLbEventSpawnStateWords),
            TEXT("LiberaGpu.NoSpawnState"));
        AddClearUAVPass(graph, graph.CreateUAV(spawnState), 0u); ++GLiberaGpuPasses;
    }
    // #108, #469: Begin and the links of the first Constraint after Spawn, the Constraints after Update, each further one behind its
    // links (one transient scratch a step, one persistent Links buffer).
    auto constraintBuffers = Constraints.IsEmpty() ? FLiberaGpuConstraintBuffers{}
        : CreateLiberaGpuConstraintBuffers(graph, Constraints, ConstraintLinks, uint32(Capacity));
    // Solve writes the links it breaks after the particle events, when an Event Points set reads them.
    constraintBuffers.Events = events;
    constraintBuffers.BreakEvents = eventCopies == liberafx::gpu_point_set::kLbLinkEventCopies
        ? uint32(Capacity) * liberafx::gpu_point_set::kLbEventCopies : 0u;
    if (!copySource || !Constraints.IsEmpty())
    {
        ConstraintSpawnTotal = LiberaGpuConstraintSpawnTotal(ConstraintSpawnTotal, frame.SpawnStart, frame.SpawnCount, uint32(Capacity));
        for (auto& topology : Topologies) topology.Born = ConstraintSpawnTotal; // #479
    }
    const auto constraintStep = FLiberaGpuConstraintStep{particles, customData, uint32(Capacity), CustomFloatStride, ConstraintSpawnTotal,
        frame.SpawnCount, frame.Delta, *ProfileName};
    // The topologies between Constraint `constraint` and the one above it, built where the particles are now, then its links. A private
    // recorded copy builds no topologies: its particles keep the links they have.
    const auto linkConstraint = [&](int32 constraint)
    {
        if (copySource) return;
        AddTopologyPasses(graph, particles, nullptr, frame.Time, ELiberaGpuTopologyStage::All, constraint);
        AddLiberaGpuConstraintLinkPasses(graph, Constraints, constraint, constraintBuffers, constraintStep, Topologies);
    };
    for (const auto& step : Flow)
    {
        if (step.Kind != TEXT("Spawn") && step.Kind != TEXT("Update")) continue;
        if (step.Kind == TEXT("Update") && !Constraints.IsEmpty())
        {
            AddLiberaGpuConstraintBeginPass(graph, Constraints, constraintBuffers, constraintStep);
            linkConstraint(0);
        }
        const auto& kernel = Kernels[step.Index];
        auto program = graph.RegisterExternalBuffer(Programs[step.Index]);
        auto dispatch = [&](uint32 start, uint32 count, uint32 bornBefore)
        {
            RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuSimulate, "LiberaGpu.Simulate");
            auto parameters = graph.AllocParameters<FLiberaGpuInterpreterCS::FParameters>();
            auto fieldMappings = TArray<FVector4f>{};
            fieldMappings.SetNumUninitialized(FLiberaGpuEffectValues::FieldMappingsRowCount);
            FRHITexture* textures[kLbLiberaGpuFlowMapTextureCount] = {};
            PrepareSimulationInputs(frame, fieldMappings.GetData(), textures);
            for (auto textureIndex = 0; textureIndex < kLbLiberaGpuFlowMapTextureCount; ++textureIndex)
                BindFlowMapTexture(*parameters, textureIndex, textures[textureIndex]);
            parameters->LiberaGpuParticles = graph.CreateUAV(particles);
            parameters->LiberaGpuCustomData = graph.CreateUAV(customData);
            parameters->LiberaGpuRegisters = graph.CreateUAV(registers);
            parameters->LiberaGpuInstructions = graph.CreateSRV(program);
            parameters->LiberaGpuEvents = graph.CreateUAV(events);
            parameters->LiberaGpuSpawnState = graph.CreateUAV(spawnState);
            parameters->LiberaGpuTrace = graph.CreateUAV(traceBuffer);
            parameters->LiberaGpuTracePass = executionTrace ? ++resourceOwner->ExecutionPasses : 0;
            parameters->LiberaGpuTraceCount = executionTrace && executionTrace->Desc.BytesPerElement == 4 ? executionTrace->Desc.NumElements / 2 : 0;
            parameters->LiberaGpuWorldFieldData = graph.CreateSRV(worldFields);
            parameters->LiberaGpuWorldFieldWordCount = worldFieldWords;
            parameters->LiberaGpuFlowMapSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
            parameters->LiberaGpuCapacity = Capacity;
            parameters->LiberaGpuParticleBase = resourceOwner->ParticleBase(); // #278
            parameters->LiberaGpuSpawnStart = start;
            parameters->LiberaGpuSpawnCount = count;
            parameters->LiberaGpuDeltaTime = frame.Delta;
            parameters->LiberaGpuTime = frame.Time;
            parameters->LiberaGpuEmitterSeed = frame.Seed;
            parameters->LiberaGpuSpawnTotal = bornBefore; // #213: ids continue across the ring wrap
            parameters->LiberaGpuQualityTier = frame.QualityTier;
            parameters->LiberaGpuEmitterPosition = FVector4f(frame.Position, 0.0f);
            for (auto row = 0; row < 4; ++row)
                parameters->LiberaGpuEmitterRows[row] = FVector4f(frame.EmitterTransform.M[row][0], frame.EmitterTransform.M[row][1],
                    frame.EmitterTransform.M[row][2], frame.EmitterTransform.M[row][3]);
            // Counts, stage and the default-age flag are read from the packet header by the shader.
            ++GLiberaGpuUploads;
            parameters->LiberaGpuFieldMappings = graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.FieldMappings"),
                sizeof(FVector4f), fieldMappings.Num(), fieldMappings.GetData(), fieldMappings.Num() * sizeof(FVector4f)));
            parameters->LiberaGpuInstances = parameters->LiberaGpuFieldMappings; // #274: not read by one system
            if (eventSpawn && step.Kind == TEXT("Spawn"))
            {
                // #212: PrepareSpawn with the host's count (bit 31: take the events), then the range from SpawnState.
                auto prepare = graph.AllocParameters<FLiberaGpuInterpreterCS::FParameters>();
                *prepare = *parameters;
                prepare->LiberaGpuSpawnCount = count | (takeEvents ? liberafx::gpu::event_spawn::kLbEventSpawnTakeEvents : 0u);
                parameters->LiberaGpuSpawnCount = liberafx::gpu::event_spawn::kLbEventSpawnFromState;
                TShaderMapRef<FLiberaGpuPrepareSpawnCS> prepareShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                ++GLiberaGpuPasses;
                FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.PrepareSpawn", *ProfileName), prepareShader, prepare, FIntVector(1, 1, 1));
            }
            // #309: a Spawn over the host's range takes one thread a spawn; a range decided on the GPU and a recorded
            // frame (it counts every slot) take one a slot, as Update does.
            auto threads = uint32(Capacity);
            if (GLiberaGpuLiveOnly && step.Kind == TEXT("Spawn") && !eventSpawn && !executionTrace)
            {
                parameters->LiberaGpuTracePass = liberafx::gpu_batch::kLbSpawnRangePass;
                threads = liberafx::gpu_batch::spawnThreads(count, uint32(Capacity));
            }
            ++GLiberaGpuPasses;
            const auto groups = FMath::DivideAndRoundUp(threads, 64u);
            LiberaGpuCountSimulationGroups(groups);
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.Interpret.%s", *ProfileName, *kernel.Id),
                shader, parameters, FIntVector(groups, 1, 1));
        };
        if (step.Kind == TEXT("Spawn") && eventSpawn)
        {
            dispatch(frame.SpawnStart, frame.SpawnCount, frame.SpawnTotal); // one pass: the shader wraps the GPU-decided range (ids from SpawnState)
        }
        else if (step.Kind == TEXT("Spawn"))
        {
            // #274: one pass; the shader reads the range modulo the ring, so the Spawn Index and ids run on across the
            // wrap (the same range a batched dispatch reads from its Instances row).
            const auto count = FMath::Min(frame.SpawnCount, uint32(Capacity));
            if (count) dispatch(frame.SpawnStart % uint32(Capacity), count, frame.SpawnTotal);
        }
        else
        {
            // #437: Update knows this step's births by the same range as Spawn, also by one that the GPU decided (#502).
            const auto count = eventSpawn ? liberafx::gpu::event_spawn::kLbEventSpawnFromState : FMath::Min(frame.SpawnCount, uint32(Capacity));
            dispatch(count ? frame.SpawnStart % uint32(Capacity) : 0u, count, frame.SpawnTotal);
            for (auto constraint = 0; constraint < Constraints.Num(); ++constraint)
            {
                if (constraint > 0) linkConstraint(constraint);
                AddLiberaGpuConstraintSolvePasses(graph, Constraints, constraint, constraintBuffers, constraintStep);
            }
        }
    }
    if (copySource)
    {
        recordReceipt(1);
        recordReceipt(2);
        graph.SetBufferAccessFinal(identityIds, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(expectedBirths, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(receipt, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(frameSelector, ERHIAccess::SRVMask);
        graph.SetBufferAccessFinal(executionTrace, ERHIAccess::SRVMask);
    }
    if (eventSpawn && frame.EventSpawnDrops) resourceOwner->ReadEventSpawnDrops(graph, spawnState, *frame.EventSpawnDrops); // #399
    if (!copySource)
    {
        TopologyTime = frame.Time;
        AddTopologyPasses(graph, particles, nullptr, frame.Time,
            bBlendsRender ? ELiberaGpuTopologyStage::Step : ELiberaGpuTopologyStage::All); // #277
        if (FieldReadback) FieldReadback->AddPasses(commandList, graph, particles, Capacity, *ProfileName);
        for (const auto& field : ParticleFields)
            field->AddPasses(graph, particles, customData, Capacity, CustomFloatStride, *ProfileName);
    }
    if (resourceOwner->PhysicalBudget)
    {
        const auto completion=RHICreateGPUFence(TEXT("LiberaGpu.ProducerAndSourceRead"));
        if (!resourceOwner->RegisterConsumer(completion) ||
            (copySource && !copySource->RegisterConsumer(completion)))
        {
            UE_LOG(LogTemp,Error,TEXT("Private GPU producer fence unavailable; recording rejected."));
            return false;
        }
        auto parameters=graph.AllocParameters<FLiberaGpuRecordedFenceParameters>();
        parameters->Particles=particles;
        parameters->CustomData=customData;
        parameters->Registers=registers;
        graph.AddPass(RDG_EVENT_NAME("LiberaGpu.ProducerCompletion"),parameters,
            ERDGPassFlags::Compute|ERDGPassFlags::NeverCull,
            [completion](FRHICommandList& commands)
            {
                // Executed after the tracked writes AND source-copy/mesh
                // reads, not merely after CPU graph construction.
                commands.WriteGPUFence(completion);
            });
    }
    ++GLiberaGpuGraphs;
    graph.Execute();
    ++StepsRecorded;
    return true; // Command recording only, NOT GPU completion.
}

// The step's FieldMappings rows (texture slots, #128 discontinuity, #182 emitter delta) and the textures of the four
// slots: one system's dispatch and every slot of a batch (#274) read them the same way.
void FLiberaGpuState::PrepareSimulationInputs(const FLiberaGpuFrame& frame, FVector4f* rows, FRHITexture** textures)
{
    for (auto row = 0; row < FLiberaGpuEffectValues::FieldMappingsRowCount; ++row) rows[row] = FVector4f(0, 0, 0, 0);
    // #128: the six Owner Discontinuity rows after the 4 x 4 texture-slot rows; the defaults when the effect provides none.
    for (auto row = 0; row < FLiberaGpuEffectValues::RowCount; ++row)
        rows[FLiberaGpuEffectValues::FieldMappingsRow + row] = frame.EffectValues.Rows[row];
    for (auto row = 0; row < FLiberaGpuEffectValues::EmitterDeltaRowCount; ++row) // #182
        rows[FLiberaGpuEffectValues::FieldMappingsRow + FLiberaGpuEffectValues::RowCount + row] = frame.EmitterDelta[row];
    for (auto row = 0; row < FLiberaGpuEffectValues::BirthRowCount; ++row) // #437
        rows[FLiberaGpuEffectValues::BirthRow + row] = frame.EffectValues.Births[row];
    for (auto textureIndex = 0; textureIndex < kLbLiberaGpuFlowMapTextureCount; ++textureIndex)
    {
        auto texture = textureIndex < Textures.Num() ? Textures[textureIndex].GetTexture() : nullptr;
        // W7c: the last captured scene depth; without one the rows stay zero and nothing collides.
        if (textureIndex < Textures.Num() && Textures[textureIndex].bSceneDepth)
        {
            texture = SceneDepth.IsValid() ? SceneDepth.Texture->GetRHI() : nullptr;
            LiberaSceneDepthMapping(SceneDepth, DrawTransform, HostOrigin, &rows[textureIndex * 4]);
        }
        if (!texture)
        {
            texture = GWhiteTexture ? GWhiteTexture->TextureRHI.GetReference() : nullptr;
        }
        textures[textureIndex] = texture;
    }
}
