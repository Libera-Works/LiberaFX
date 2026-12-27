// FLiberaGpuState::DispatchParticles: one simulation step of the shared interpreter, its Topology and Field passes.
#include "LiberaGpuState.h"
#include "LiberaGpuConstraints.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuParticleStep.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"
#include "Containers/StaticArray.h"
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

namespace step_work = liberafx::gpu_work;

step_work::ParticleStepInput LiberaGpuParticleStep(const FLiberaGpuFrame& frame, uint32 capacity, const FVector4f* fieldMappings)
{
    auto input = step_work::ParticleStepInput{};
    input.capacity = capacity;
    input.particleStride = liberafx::gpu::kLbGpuParticleRowBytes;
    input.qualityTier = frame.QualityTier;
    input.spawnStart = frame.SpawnStart;
    input.spawnCount = frame.SpawnCount;
    input.spawnTotal = frame.SpawnTotal; // #213: ids continue across the ring wrap
    input.emitterSeed = frame.Seed;
    input.spawnPerSlot = GLiberaGpuLiveOnly ? 0 : 1;
    input.deltaTime = frame.Delta;
    input.time = frame.Time;
    for (auto axis = 0; axis < 3; ++axis) input.emitterPosition[axis] = frame.Position[axis];
    for (auto row = 0; row < 4; ++row)
        for (auto lane = 0; lane < 4; ++lane) input.emitterRows[row][lane] = frame.EmitterTransform.M[row][lane];
    input.fieldMappings = &fieldMappings->X;
    return input;
}

TArrayView<FRDGBufferRef> AddLiberaGpuParticleWork(FRDGBuilder& graph, const step_work::List& list, const FLiberaGpuStepInputs& inputs,
    const TCHAR* profile)
{
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuSimulate, "LiberaGpu.Simulate");
    auto passes = uint64(list.dispatchCount), uploads = uint64(0), groups = uint64(0);
    for (auto index = 0u; index < list.resourceCount; ++index)
    {
        passes += list.resources[index].clear != 0 ? 1 : 0;
        uploads += list.resources[index].dataSize != 0 ? 1 : 0;
    }
    for (auto index = 0u; index < list.dispatchCount; ++index)
        if (list.dispatches[index].kernel == 0) groups += list.dispatches[index].groups[0]; // Simulate, not PrepareSpawn
    LiberaGpuCountDispatch(0, passes, uploads);
    LiberaGpuCountSimulationGroups(groups);
    return AddLiberaGpuWork(graph, list, inputs.Values, nullptr, profile);
}

auto FLiberaGpuState::IsOpen(const FLiberaGpuParticleResources& resources) const -> bool
{
    return resources.ScopeEpoch == ScopeEpoch && liberafx::gpu::generationOpen(ScopeEpoch) && liberafx::gpu::generationOpen(resources.Epoch);
}

auto FLiberaGpuState::BeginStep(const FLiberaGpuFrame& frame, const FLiberaGpuParticleResources& resources) -> bool
{
    if (!IsOpen(resources))
    {
        if (resources.ScopeEpoch == ScopeEpoch && liberafx::gpu::generationOpen(ScopeEpoch))
            UE_LOG(LogTemp, Error, TEXT("Cannot simulate Libera GPU particles that are retired."));
        return false;
    }
    // #109: Render Graphs of this state follow the tier of the frame being simulated.
    QualityTier = frame.QualityTier;
    Finish = frame.Finish;
    ScopeEpoch->invalidate();
    resources.Epoch->invalidate();
    return IsOpen(resources); // Epoch exhaustion is terminal, never reopen admission.
}

auto FLiberaGpuState::NeedsPoolSlot() const -> bool
{
#if WITH_DEV_AUTOMATION_TESTS
    if (!TestInitialParticles.IsEmpty()) return false;
#endif
    return bPooled && !ParticleResources->PoolSlot && !ParticleResources->Particles;
}

void FLiberaGpuState::TakePoolSlot(FRDGBuilder& graph)
{
    if (!NeedsPoolSlot()) return;
    ParticleResources->PoolSlot = LiberaGpuAllocatePoolSlot(graph, uint32(Capacity), CustomFloatStride, MaximumRegisters, Kernels);
    ParticleResources->PreviousParticles = nullptr; // #250: new particles have no previous step
    ParticleResources->bBlended = false;
}

void FLiberaGpuState::BindPrograms(FRDGBuilder& graph)
{
    // Program packets are immutable scope inputs, not per-payload scratch.
    // Binding another payload must not append duplicate program resources.
    if (!Programs.IsEmpty()) return;
    Programs.Reserve(Kernels.Num());
    for (const auto& kernel : Kernels)
    {
        auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.Program"), 16,
            kernel.Bytes.Num() / 16, kernel.Bytes.GetData(), kernel.Bytes.Num());
        Programs.Add(graph.ConvertToExternalBuffer(program));
    }
}

auto FLiberaGpuState::DispatchParticles(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame,
    const TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> resourceOwner) -> bool
{
    if (!BeginStep(frame, resourceOwner.Get())) return false; // Stop/reset revoked this scope, including queued dispatches.
    FRDGBuilder graph(commandList);
    FRDGBufferRef particles;
    FRDGBufferRef registers;
    FRDGBufferRef customData;
    TakePoolSlot(graph);
    if (resourceOwner->PoolSlot)
    {
        // #278: particles and custom data in the pool slot; registers stay the system's own scratch.
        particles = graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer());
        customData = graph.RegisterExternalBuffer(resourceOwner->CustomBuffer());
        if (!resourceOwner->Registers)
        {
            registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * MaximumRegisters)), TEXT("LiberaGpu.Registers"));
            resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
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
    BindPrograms(graph);
    // W6-1: one upload of the World Field bindings for every kernel this frame (a zero word when none). #140: only the
    // words before the GPU Point Set regions are uploaded; the scope's sources install their snapshots there.
    auto worldFieldWords = 0u;
    auto worldFields = AddLiberaGpuWorldFieldUpload(graph, frame.WorldFields.Get(), frame.PointSets, *ProfileName, worldFieldWords);
    ++GLiberaGpuUploads;
    // #175 GPU Event Points: the copies the last frame recorded were read by this frame's snapshot (recorded before the
    // systems step), so the step's list clears them first. Without events it has a stand-in.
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
    // #212: SpawnState (its initial words on the first step) and whether this step takes the Event Points: the first
    // step after a new snapshot of the set.
    const auto eventSpawn = EventSpawnPerEvent != 0;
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
    // #108, #469: Begin and the links of the first Constraint after Spawn, the Constraints after Update, each further one behind its
    // links (one transient scratch a step, one persistent Links buffer).
    auto constraintBuffers = Constraints.IsEmpty() ? FLiberaGpuConstraintBuffers{}
        : CreateLiberaGpuConstraintBuffers(graph, Constraints, ConstraintLinks, uint32(Capacity));
    // Solve writes the links it breaks after the particle events, when an Event Points set reads them.
    constraintBuffers.BreakEvents = eventCopies == liberafx::gpu_point_set::kLbLinkEventCopies
        ? uint32(Capacity) * liberafx::gpu_point_set::kLbEventCopies : 0u;
    ConstraintSpawnTotal = LiberaGpuConstraintSpawnTotal(ConstraintSpawnTotal, frame.SpawnStart, frame.SpawnCount, uint32(Capacity));
    for (auto& topology : Topologies) topology.Born = ConstraintSpawnTotal; // #479
    const auto constraintStep = FLiberaGpuConstraintStep{particles, customData, uint32(Capacity), CustomFloatStride, ConstraintSpawnTotal,
        frame.SpawnCount, frame.Delta, *ProfileName};
    // The topologies between Constraint `constraint` and the one above it, built where the particles are now, then its links.
    const auto linkConstraint = [&](int32 constraint)
    {
        AddTopologyPasses(graph, particles, nullptr, frame.Time, ELiberaGpuTopologyStage::All, constraint);
        AddLiberaGpuConstraintLinkPasses(graph, Constraints, constraint, constraintBuffers, constraintStep, Topologies);
    };
    // Spawn and Update, with the solver between and behind them.
    auto fieldMappings = TStaticArray<FVector4f, FLiberaGpuEffectValues::FieldMappingsRowCount>{};
    auto inputs = FLiberaGpuStepInputs{};
    FRHITexture* textures[kLbLiberaGpuFlowMapTextureCount] = {};
    PrepareSimulationInputs(frame, fieldMappings.GetData(), textures);
    auto values = LiberaGpuParticleStep(frame, uint32(Capacity), fieldMappings.GetData());
    values.particleBase = resourceOwner->ParticleBase(); // #278
    values.worldFieldWords = worldFieldWords;
    values.eventSpawn = eventSpawn ? 1 : 0;
    values.takeEvents = takeEvents ? 1 : 0;
    values.clearEvents = 1;
    inputs.Add(inputs.Buffers.particles, {particles});
    inputs.Add(inputs.Buffers.customData, {customData});
    inputs.Add(inputs.Buffers.registers, {registers});
    inputs.Add(inputs.Buffers.worldFields, {worldFields});
    if (events) inputs.Add(inputs.Buffers.events, {events});
    if (spawnState) inputs.Add(inputs.Buffers.spawnState, {spawnState});
    for (auto index = 0; index < kLbLiberaGpuFlowMapTextureCount; ++index) inputs.Add(inputs.Buffers.textures[index], {nullptr, nullptr, textures[index]});
    auto spawns = false, updates = false; // tests have programs with one kernel
    for (const auto& step : Flow)
    {
        const auto spawn = step.Kind == TEXT("Spawn");
        if (!spawn && step.Kind != TEXT("Update")) continue;
        (spawn ? spawns : updates) = true;
        inputs.Add(spawn ? inputs.Buffers.spawnProgram : inputs.Buffers.updateProgram, {graph.RegisterExternalBuffer(Programs[step.Index])});
    }
    const auto record = [&](step_work::ParticleStepPart part)
    {
        static auto builder = step_work::Builder{}; // render thread; keeps its memory
        builder.reset();
        const auto made = step_work::addParticleStep(builder, values, inputs.Buffers, part);
        const auto buffers = AddLiberaGpuParticleWork(graph, builder.view(), inputs, *ProfileName);
        if (part != step_work::ParticleStepPart::Spawn || buffers.IsEmpty()) return;
        // The second list goes on with what the first one made.
        events = buffers[made.events];
        inputs.Add(inputs.Buffers.events, {events});
        inputs.Add(inputs.Buffers.spawnState, {buffers[made.spawnState]});
        inputs.Add(inputs.Buffers.fieldMappings, {buffers[made.fieldMappings]});
        values.clearEvents = 0;
    };
    if (Constraints.IsEmpty() || !updates)
    {
        record(spawns && updates ? step_work::ParticleStepPart::All : spawns ? step_work::ParticleStepPart::Spawn : step_work::ParticleStepPart::Update);
    }
    else
    {
        record(step_work::ParticleStepPart::Spawn);
        constraintBuffers.Events = events;
        AddLiberaGpuConstraintBeginPass(graph, Constraints, constraintBuffers, constraintStep);
        linkConstraint(0);
        record(step_work::ParticleStepPart::Update);
        for (auto constraint = 0; constraint < Constraints.Num(); ++constraint)
        {
            if (constraint > 0) linkConstraint(constraint);
            AddLiberaGpuConstraintSolvePasses(graph, Constraints, constraint, constraintBuffers, constraintStep);
        }
    }
    if (eventSpawn && frame.EventSpawnDrops) resourceOwner->ReadEventSpawnDrops(graph, spawnState, *frame.EventSpawnDrops); // #399
    TopologyTime = frame.Time;
    AddTopologyPasses(graph, particles, nullptr, frame.Time,
        bBlendsRender ? ELiberaGpuTopologyStage::Step : ELiberaGpuTopologyStage::All); // #277
    if (FieldReadback) FieldReadback->AddPasses(commandList, graph, particles, Capacity, *ProfileName);
    for (const auto& field : ParticleFields)
        field->AddPasses(graph, particles, customData, Capacity, CustomFloatStride, *ProfileName);
    ++GLiberaGpuGraphs;
    graph.Execute();
    resourceOwner->bStepped = true;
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
