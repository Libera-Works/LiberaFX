// What the GPU systems of an effect do in a frame (docs/design/foundation-2.md section 2.2, step F2; LbGpuFrame.h). Core makes the frame on the game
// thread; here it goes to the render thread, which reads it where it is, runs its steps and gives it back. Nothing of it goes back into Core.
//
// Who owns what on which thread:
//   game thread     GpuSystem and the GpuFrames of a component; GOpenBatches, GFramesWait and GStepApart
//   render thread   a frame from its command to its give, with the states of its systems; GWaiting
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "RenderGraphUtils.h"

using FLbStates = TLiberaGpuReturnedLists<TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>>; // #388

struct FLiberaGpuTakenFrame
{
    std::shared_ptr<liberafx::gpu::GpuFrames> Home; // also of a component that is gone
    const LiberaGpuFrame* Frame = nullptr;
    uint64 Picture = 0; // GFrameCounter of the game thread; 0: a step apart
    TArray<TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>> States; // by LiberaGpuFrame::systems
};

static int32 GOpenBatches = 0;
static bool GFramesWait = false;
static bool GStepApart = false;

// #274, #278: the steps of systems that share pools, of all frames since BeginGpuBatch, and those frames.
struct FLiberaGpuWaitingSteps
{
    TArray<FLiberaGpuTakenFrame> Frames;
    TArray<FLiberaGpuBatchEntry> Entries;
    TArray<TUniqueFunction<void(FRHICommandListImmediate&)>> After; // what reads their particles
};
static auto& GWaiting = *new FLiberaGpuWaitingSteps; // never destroyed: the render thread may still have one at exit

static void RunWaitingSteps(FRHICommandListImmediate& commandList)
{
    if (!GWaiting.Entries.IsEmpty()) LiberaGpuDispatchBatches(commandList, GWaiting.Entries);
    GWaiting.Entries.Reset();
    for (auto& taken : GWaiting.Frames)
    {
        taken.Home->give(taken.Frame, taken.Frame->number);
        FLbStates::Get().GiveBack(MoveTemp(taken.States));
    }
    GWaiting.Frames.Reset();
    for (const auto& work : GWaiting.After) work(commandList);
    GWaiting.After.Reset();
}

void LiberaGpuAfterSteps(TUniqueFunction<void(FRHICommandListImmediate&)>&& work)
{
    ENQUEUE_RENDER_COMMAND(LiberaGpuAfterSteps)([work = MoveTemp(work)](FRHICommandListImmediate& commandList) mutable
    {
        if (GWaiting.Frames.IsEmpty()) work(commandList);
        else GWaiting.After.Add(MoveTemp(work));
    });
}

// #140: every set of a round is recorded before its first step, so a reader sees its sources as the round before left them. CPU readers get
// that of the last step (#562).
static void RecordSnapshots(FRHICommandListImmediate& commandList, const FLiberaGpuTakenFrame& taken, uint32 first, uint32 end)
{
    const auto* steps = taken.Frame->steps;
    if (std::none_of(steps + first, steps + end, [](const auto& step) { return (step.flags & LIBERA_GPU_FRAME_SNAPSHOT) != 0; })) return;
    static auto leases = TArray<FLiberaGpuParticleConsumerLease>{}; // empty between frames, keeps its memory (#388)
    FRDGBuilder graph(commandList);
    for (auto index = first; index < end; ++index)
        if ((steps[index].flags & LIBERA_GPU_FRAME_SNAPSHOT) != 0)
            taken.States[steps[index].system]->AddPointSetSnapshotPasses(graph, (steps[index].flags & LIBERA_GPU_FRAME_LAST) != 0, leases);
    graph.Execute();
    leases.Reset();
}

// A step, or what stands beside it: now, or with the others of its pool.
static void RunOrWait(FRHICommandListImmediate& commandList, FLiberaGpuBatchEntry&& entry)
{
    using EKind = FLiberaGpuBatchEntry::EKind;
    auto& state = *entry.State;
    if (state.bPooled) GWaiting.Entries.Add(MoveTemp(entry));
    else if (entry.Kind == EKind::CapturePrevious) state.CaptureRenderPrevious(commandList);
    else if (entry.Kind == EKind::Blend) state.BlendRender(commandList, entry.Alpha);
    else state.Dispatch(commandList, entry.Step);
}

static void RunFrame(FRHICommandListImmediate& commandList, FLiberaGpuTakenFrame&& given)
{
    using EKind = FLiberaGpuBatchEntry::EKind;
    const auto& frame = *given.Frame;
    for (auto index = 0u; index < frame.systemCount; ++index)
    {
        auto& state = *given.States[index];
        if ((frame.systems[index].flags & LIBERA_GPU_FRAME_CLEAR) != 0)
        {
            if (state.bPooled) RunWaitingSteps(commandList); // its own of an earlier frame come first
            state.Clear(commandList);
        }
        state.TakeFrame(frame, frame.systems[index]);
    }
    const auto& taken = GWaiting.Frames.Add_GetRef(MoveTemp(given)); // the steps point into States, whose memory moves with it
    for (auto first = 0u; first < frame.stepCount;)
    {
        auto end = first;
        while (end < frame.stepCount && frame.steps[end].round == frame.steps[first].round) ++end;
        RecordSnapshots(commandList, taken, first, end);
        for (; first < end; ++first)
        {
            const auto& step = frame.steps[first];
            auto* state = taken.States[step.system].Get();
            if ((step.flags & LIBERA_GPU_FRAME_COPY) != 0) RunOrWait(commandList, {state, {}, EKind::CapturePrevious}); // #250
            RunOrWait(commandList, {state, {&frame, &step, taken.States.GetData(), taken.Picture}});
        }
    }
    for (auto index = 0u; index < frame.systemCount; ++index)
    {
        auto* state = taken.States[index].Get();
        const auto blend = frame.scopes[frame.systems[index].scope].blend;
        if (frame.systems[index].kind != LIBERA_GPU_SYSTEM_PARTICLES || (blend < 0 && !state->bBlendsRender)) continue;
        RunOrWait(commandList, {state, {}, EKind::Blend, blend}); // #250: also in a frame without a step, and once more after the last one that blends
        state->bBlendsRender = blend >= 0;
    }
}

void FLiberaGpuState::TakeFrame(const LiberaGpuFrame& frame, const LiberaGpuFrameSystem& system)
{
    const auto& scope = frame.scopes[system.scope];
    if (scope.over != 0) return; // it goes as it was
    QualityTier = scope.qualityTier;
    Finish = FVector2f(scope.finishTime, scope.finishProgress);
    std::copy(std::begin(scope.clock), std::end(scope.clock), Clock.begin());
    ScopeTime = scope.time;
    std::copy(std::begin(system.draw), std::end(system.draw), &Draw.M[0][0]);
    for (auto index = 0; index < Topologies.Num() && index < int32(system.topologyCount); ++index)
    {
        const auto& from = frame.topologies[system.topologies + index];
        auto& topology = Topologies[index];
        std::copy(std::begin(from.pointsToEffect), std::end(from.pointsToEffect), &topology.PointsToEffect.M[0][0]);
        topology.Width = from.width;
        topology.Tint = FLinearColor(from.tint[0], from.tint[1], from.tint[2], from.tint[3]);
    }
}

void FLiberaGpuState::Clear(FRHICommandListImmediate& commandList)
{
    if (bFluid2D || Volume)
    {
        RestartFluid(commandList);
        return;
    }
    auto& resources = ParticleResources.Get();
    if (!resources.ParticleBuffer()) return; // never dispatched: already empty
    resources.PreviousParticles = nullptr; // #250: nothing to mix with any more
    resources.bBlended = false;
    FRDGBuilder graph(commandList);
    if (resources.PoolSlot) LiberaGpuClearPoolSlot(graph, *resources.PoolSlot); // #278: its slot only
    else AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(resources.Particles)), 0u);
    // #549: its Point Sets are empty, and so is what the last step left for their next snapshot.
    for (const auto& publish : PointSetPublishes)
    {
        publish->Clear(graph);
        if (publish->FromTopology() && Topologies.IsValidIndex(int32(publish->Desc->topology)))
            Topologies[int32(publish->Desc->topology)].bBuilt = false;
    }
    if (resources.Events) AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(resources.Events)), 0u);
    graph.Execute();
}

liberafx::Result FLiberaGpuEffectRuntime::JoinHost(liberafx::SpawnableHost& host, const liberafx::SpawnableScope& scope,
    std::shared_ptr<const liberafx::gpu_payload::ScopePayload> payload, uint32 index, const FString& effect, FString& why)
{
    using liberafx::gpu::GpuSystemKind;
    check(IsInGameThread() && State);
    const auto kind = State->bFluid2D ? GpuSystemKind::Fluid2D : State->Volume ? GpuSystemKind::Fluid3D : GpuSystemKind::Particles;
    System = liberafx::gpu::GpuSystem::create(MoveTemp(payload), kind, index, uint64(reinterpret_cast<UPTRINT>(this)));
    auto text = std::string{};
    const auto result = host.addGpuSystem(System, scope, TCHAR_TO_UTF8(*effect), &text);
    if (result == liberafx::Result::Ok) return result;
    System.reset();
    why = UTF8_TO_TCHAR(text.c_str());
    return result;
}

void FLiberaGpuEffectRuntime::SubmitFrame(const std::shared_ptr<liberafx::gpu::GpuFrames>& frames)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(LiberaGpu_SubmitFrame);
    check(IsInGameThread());
    const auto* frame = frames->take();
    if (!frame) return;
    auto taken = FLiberaGpuTakenFrame{frames, frame, GStepApart ? 0 : GFrameCounter, FLbStates::Get().Take()};
    for (auto index = 0u; index < frame->systemCount; ++index)
    {
        const auto& system = frame->systems[index];
        auto& runtime = *reinterpret_cast<FLiberaGpuEffectRuntime*>(UPTRINT(system.user)); // alive: it holds the system (JoinHost)
        runtime.Elapsed = system.time;
        runtime.StepsGiven += system.stepCount;
        runtime.bQualityStopped = (system.flags & LIBERA_GPU_FRAME_STOPPED) != 0;
        taken.States.Add(runtime.State);
    }
    const auto waits = GOpenBatches > 0;
    GFramesWait |= waits;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFrame)([taken = MoveTemp(taken), waits](FRHICommandListImmediate& commandList) mutable
    {
        RunFrame(commandList, MoveTemp(taken));
        if (!waits) RunWaitingSteps(commandList);
    });
}

void FLiberaGpuEffectRuntime::BeginStepApart()
{
    check(IsInGameThread() && !GStepApart);
    GStepApart = true;
}

void FLiberaGpuEffectRuntime::EndStepApart()
{
    check(IsInGameThread() && GStepApart);
    GStepApart = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuStepApart)([](FRHICommandListImmediate& commandList) { commandList.SubmitAndBlockUntilGPUIdle(); });
}

void FLiberaGpuEffectRuntime::BeginGpuBatch()
{
    check(IsInGameThread());
    ++GOpenBatches;
}

void FLiberaGpuEffectRuntime::EndGpuBatch()
{
    check(IsInGameThread() && GOpenBatches > 0);
    if (--GOpenBatches > 0 || !GFramesWait) return;
    GFramesWait = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuWaitingSteps)([](FRHICommandListImmediate& commandList) { RunWaitingSteps(commandList); });
}

void FLiberaGpuEffectRuntime::FinishFrames()
{
    check(IsInGameThread());
    GFramesWait = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuWaitingSteps)([](FRHICommandListImmediate& commandList) { RunWaitingSteps(commandList); });
    FlushRenderingCommands();
}
