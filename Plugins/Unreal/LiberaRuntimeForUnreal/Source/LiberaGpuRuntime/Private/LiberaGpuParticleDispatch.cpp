// FLiberaGpuState::DispatchParticles: one simulation step of the shared interpreter, its Topology and Field passes.
#include "LiberaGpuState.h"
#include "LiberaGpuConstraints.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuParticleStep.h"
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

step_work::ParticleStepInput LiberaGpuParticleStep(const FLiberaGpuStep& step)
{
    auto input = step_work::ParticleStepInput{};
    static_assert(sizeof input == sizeof step.Step->values); // one record, for C and for C++ (LbInteropGpuWork.cpp)
    FMemory::Memcpy(&input, &step.Step->values, sizeof input);
    input.spawnPerSlot = GLiberaGpuLiveOnly ? 0 : 1;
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

auto FLiberaGpuState::BeginStep(const FLiberaGpuParticleResources& resources) -> bool
{
    if (!IsOpen(resources))
    {
        if (resources.ScopeEpoch == ScopeEpoch && liberafx::gpu::generationOpen(ScopeEpoch))
            UE_LOG(LogTemp, Error, TEXT("Cannot simulate Libera GPU particles that are retired."));
        return false;
    }
    ScopeEpoch->invalidate();
    resources.Epoch->invalidate();
    return IsOpen(resources); // Epoch exhaustion is terminal, never reopen admission.
}

auto FLiberaGpuState::NeedsPoolSlot() const -> bool
{
    return bPooled && !ParticleResources->PoolSlot && !ParticleResources->Particles;
}

void FLiberaGpuState::TakePoolSlot(FRDGBuilder& graph)
{
    if (!NeedsPoolSlot()) return;
    ParticleResources->PoolSlot = LiberaGpuAllocatePoolSlot(graph, uint32(Capacity), ParticleLayout, MaximumRegisters, Program->kernels);
    ParticleResources->PreviousParticles = nullptr; // #250: new particles have no previous step
    ParticleResources->bBlended = false;
}

void FLiberaGpuState::BindPrograms(FRDGBuilder& graph)
{
    // Program packets are immutable scope inputs, not per-payload scratch.
    // Binding another payload must not append duplicate program resources.
    if (!Programs.IsEmpty()) return;
    for (const auto& kernel : Program->kernels)
    {
        if (kernel.packet.empty()) continue; // tests have programs with one kernel
        auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.Program"), 16,
            uint32(kernel.packet.size() / 16), kernel.packet.data(), kernel.packet.size());
        Programs.Add(graph.ConvertToExternalBuffer(program));
    }
}

auto FLiberaGpuState::DispatchParticles(FRHICommandListImmediate& commandList, const FLiberaGpuStep& frame,
    const TSharedRef<FLiberaGpuParticleResources, ESPMode::ThreadSafe> resourceOwner) -> bool
{
    if (!BeginStep(resourceOwner.Get())) return false; // Stop/reset revoked this scope, including queued dispatches.
    const auto constraintTotal = frame.Step->constraintTotal;
    auto values = LiberaGpuParticleStep(frame);
    values.particleBase = resourceOwner->ParticleBase(); // #278
    FRDGBuilder graph(commandList);
    FRDGBufferRef particles;
    FRDGBufferRef registers;
    TakePoolSlot(graph);
    if (resourceOwner->PoolSlot)
    {
        // #278: the particles in the pool slot; registers stay the system's own scratch.
        particles = graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer());
        if (!resourceOwner->Registers)
        {
            registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * MaximumRegisters)), TEXT("LiberaGpu.Registers"));
            resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
        }
        else registers = graph.RegisterExternalBuffer(resourceOwner->Registers);
    }
    else
    {
        if (!resourceOwner->Particles)
        {
            particles = graph.CreateBuffer(LiberaGpuParticlesDesc(Capacity, ParticleLayout), TEXT("LiberaGpu.Particles"));
            AddClearUAVPass(graph, graph.CreateUAV(particles), 0);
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
    auto worldFields = AddLiberaGpuWorldFieldUpload(graph, frame, *ProfileName);
    ++GLiberaGpuUploads;
    // #175 GPU Event Points: the copies the last frame recorded were read by this frame's snapshot (recorded before the
    // systems step), so the step's list clears them first. Without events it has a stand-in.
    auto events = FRDGBufferRef{};
    const auto eventCopies = EventCopies();
    if (eventCopies != 0)
    {
        if (!resourceOwner->Events)
        {
            events = graph.CreateBuffer(LiberaGpuParticlesDesc(uint32(Capacity) * eventCopies, liberafx::gpu::kLbGpuFullParticleLayout), TEXT("LiberaGpu.Events"));
            resourceOwner->Events = graph.ConvertToExternalBuffer(events);
        }
        else
        {
            events = graph.RegisterExternalBuffer(resourceOwner->Events);
        }
    }
    // #212: SpawnState (its initial words on the first step). Core says whether this step takes the Event Points.
    const auto eventSpawn = EventSpawnPerEvent != 0;
    auto spawnState = FRDGBufferRef{};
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
        resourceOwner->bEventsTaken |= values.takeEvents != 0;
    }
    // #108, #469: Begin and the links of the first Constraint after Spawn, the Constraints after Update, each further one behind its
    // links (one transient scratch a step, one persistent Links buffer).
    const auto& constraints = Program->constraints;
    auto constraintBuffers = constraints.empty() ? FLiberaGpuConstraintBuffers{}
        : CreateLiberaGpuConstraintBuffers(graph, constraints, ConstraintLinks, uint32(Capacity));
    // Solve writes the links it breaks after the particle events, when an Event Points set reads them.
    constraintBuffers.BreakEvents = step_work::constraintBreakEvents(*Program, uint32(Capacity));
    for (auto& topology : Topologies) topology.Born = constraintTotal; // #479
    const auto constraintStep = FLiberaGpuConstraintStep{particles, uint32(Capacity), ParticleLayout, constraintTotal,
        values.spawnCount, values.deltaTime, *ProfileName};
    // The topologies between Constraint `constraint` and the one above it, built where the particles are now, then its links.
    const auto linkConstraint = [&](int32 constraint)
    {
        AddTopologyPasses(graph, particles, nullptr, ELiberaGpuTopologyStage::All, constraint);
        AddLiberaGpuConstraintLinkPasses(graph, constraints, constraint, constraintBuffers, constraintStep, Topologies);
    };
    // Spawn and Update, with the solver between and behind them.
    auto inputs = FLiberaGpuStepInputs{};
    FRHITexture* textures[kLbLiberaGpuFlowMapTextureCount] = {};
    PrepareSimulationInputs(frame, textures);
    inputs.Add(inputs.Buffers.particles, {particles});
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
    if (constraints.empty() || !updates)
    {
        record(spawns && updates ? step_work::ParticleStepPart::All : spawns ? step_work::ParticleStepPart::Spawn : step_work::ParticleStepPart::Update);
    }
    else
    {
        record(step_work::ParticleStepPart::Spawn);
        constraintBuffers.Events = events;
        AddLiberaGpuConstraintBeginPass(graph, constraints, constraintBuffers, constraintStep);
        linkConstraint(0);
        record(step_work::ParticleStepPart::Update);
        for (auto constraint = 0; constraint < int32(constraints.size()); ++constraint)
        {
            if (constraint > 0) linkConstraint(constraint);
            AddLiberaGpuConstraintSolvePasses(graph, constraints, constraint, constraintBuffers, constraintStep);
        }
    }
    if (eventSpawn && EventSpawnDrops) resourceOwner->ReadEventSpawnDrops(graph, spawnState, *EventSpawnDrops); // #399
    AddTopologyPasses(graph, particles, nullptr,
        bBlendsRender ? ELiberaGpuTopologyStage::Step : ELiberaGpuTopologyStage::All); // #277
    AddSourcePasses(graph, particles);
    ++GLiberaGpuGraphs;
    graph.Execute();
    resourceOwner->bStepped = true;
    ++StepsRecorded;
    return true; // Command recording only, NOT GPU completion.
}

void FLiberaGpuState::PrepareSimulationInputs(const FLiberaGpuStep& step, FRHITexture** textures)
{
    for (auto slot = 0; slot < kLbLiberaGpuFlowMapTextureCount; ++slot)
    {
        auto* texture = slot < Textures.Num() ? Textures[slot].GetTexture() : nullptr;
        // W7c: the last captured scene depth; without one the rows stay zero and nothing collides.
        if (slot < Textures.Num() && Textures[slot].bSceneDepth)
        {
            texture = SceneDepth.IsValid() ? SceneDepth.Texture->GetRHI() : nullptr;
            auto picture = LiberaGpuFrameDepth{};
            for (auto lane = 0; lane < 16; ++lane) picture.worldToView[lane] = SceneDepth.WorldToView.M[lane / 4][lane % 4];
            picture.projection[0] = SceneDepth.P00;
            picture.projection[1] = SceneDepth.P11;
            picture.orthographic = SceneDepth.P00 < 0 ? 1 : 0;
            picture.width = texture ? uint32(SceneDepth.Texture->GetDesc().Extent.X) : 0u;
            (void)liberafx::gpu::frameDepth(RenderBasis, &EffectOrigin.X, &Draw.M[0][0], picture, step.Mappings() + slot * 16);
        }
        textures[slot] = texture ? texture : GWhiteTexture ? GWhiteTexture->TextureRHI.GetReference() : nullptr;
    }
}
