#include "LiberaSharedEffectWorld.h"
#include "Transport/LiberaTaskScheduler.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaSpawnableComponent.h"
#include "Tasks/Task.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "CollisionQueryParams.h"
#include "WorldCollision.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "Transport/LiberaSceneDepthForCpu.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "Render/LiberaGraphics.h"
#include "Render/LiberaSpawnableRenderState.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Level.h"
#include <atomic>
#include <array>

namespace LiberaSharedEffects
{
// #256: off reads and packs every component's render data on the game thread while it completes the component (the
// reference the thread provider test compares the prepared render data against).
static TAutoConsoleVariable<int32> CVarLiberaPrepareRender(TEXT("libera.Threads.PrepareRender"), 1,
    TEXT("#256: 1 (default) reads and packs the render data of every effect of a shared frame on the game's threads before ")
    TEXT("the game thread completes them; 0 does it on the game thread, one effect after another."));
// #256 async advance: in a game world's tick the effect world advances on a task while the game goes on, and the game
// thread waits for it only where the frame is handed to the renderer (or where the game touches an effect).
static TAutoConsoleVariable<int32> CVarLiberaAsyncAdvance(TEXT("libera.Threads.AsyncAdvance"), 1,
    TEXT("#256: 1 (default) advances a game world's shared effects on a task: started once every effect has queued its ")
    TEXT("frame (at the start of TG_PostUpdateWork, or after the actors' tick when one queues later) and waited for before the ")
    TEXT("frame goes to the renderer, in the same frame. 0 advances on the game thread after the actors' tick."));
// Advances in flight (all worlds): JoinAdvance costs one atomic load while none is.
static std::atomic<int32> GInFlight{0};
static FAdvanceCounts GAdvanceCounts; // game thread
struct FState;
// A tick function per game world at the start of TG_PostUpdateWork. An effect ticks in TG_DuringPhysics, the engine's group for
// components; Libera Point Sources and Field Sources tick in TG_PostPhysics, and the advance reads what they publish.
constexpr ETickingGroup kLbKickGroup = TG_PostUpdateWork;
struct FKickTick : FTickFunction
{
    TWeakObjectPtr<UWorld> World;
    virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override;
    virtual FString DiagnosticMessage() override { return TEXT("LiberaSharedEffects::FKickTick"); }
};
struct FPending
{
    TWeakObjectPtr<ULiberaSpawnableComponent> Component;
    liberafx::SpawnableHost *Host = nullptr;
    uint64 Generation = 0;
    double Time = 0, Delta = 0;
};
struct FState
{
    liberafx::host::PreparedPlaybackCache Prepared;
    std::unique_ptr<liberafx::EffectWorld> Executor;
    TArray<FPending> Pending, Ready;
    // #256 / #394: the draws of every component and instance whose render data the game's threads prepare after the
    // advance. Kept, so no frame allocates them.
    FLiberaPrepareDraws Prepares;
    liberafx::CpuSpritePreparer Preparer;
    std::array<liberafx::EffectFrame, 1024> Frames{};
    std::array<std::size_t, 1024> Indices{};
    // World Field glue: the effects' host coordinates (taken from the hosts that advance).
    liberafx::CoordinateBasis Basis = liberafx::CoordinateBasis::unreal();
    bool bMixedBasisWarned = false; // #162: one world = one basis
    TArray<liberafx::FieldPhysicsEvent> LastPhysics;
    bool bEnabledOutsideGame = false; // #179 EnableSharedWorld
    // #175: the scene depth Collide Scene Depth reads, read back from the world's views while an effect needs it.
    TUniquePtr<FLiberaSceneDepthReadback> SceneDepth;
    FLiberaSceneDepthImage SceneDepthImage;
    bool bSceneDepthSet = false;
    bool bSceneDepthReading = false;
    bool bSceneDepthTestImage = false; // SetImageForTest: SceneDepthImage is the tests' and stays
    // #203 stage C: shared names effects read with nothing publishing them, by the advance they were first seen.
    int64 Advances = 0;
    uint64 BudgetSerial = MAX_uint64; // #233: the profile serial the budget was last read at
    LiberaSharedEffects::FFrameTimings Timings; // #251
    // #256 async advance: the task, the frames it advances (Ready, Frames, Indices stay untouched until it is done).
    UE::Tasks::TTask<liberafx::Result> Task;
    bool bInFlight = false;
    std::size_t InFlightCount = 0;
    double GatherStart = 0, AdvanceStart = 0, WaitSeconds = 0;
    std::atomic<double> AdvanceEnd{0};
    uint64 LateFrame = 0; // GFrameCounter of the last frame in which an effect queued too late for the early start
    bool bQueuedLate = false; // since the last Tick
    TUniquePtr<FKickTick> Kick;
    TWeakObjectPtr<ULiberaGlobals> Globals; // #290: what the effects sent goes to it after each advance
    std::shared_ptr<liberafx::GlobalGameIo> GlobalStore;
    bool bAdvanced = false; // since the end of the last frame
    TMap<FString, int64> DanglingSince;
    TSet<FString> DanglingWarned;
    FState()
    {
        Pending.Reserve(1024);
        Ready.Reserve(1024);
        auto options = liberafx::EffectWorldOptions{};
        options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
            static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
        options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
        if (liberafx::EffectWorld::create(options, Executor) == liberafx::Result::Ok) ApplyLiberaRuntimeProfileBudget(*Executor); // #233
    }
};
void UpdateSceneDepth(UWorld *world, FState &state, std::size_t count);
void PrepareRender(FState &state, std::size_t count);
// #233 (quality-lod.md §8.3): the players' camera locations (host coordinates) the budget measures distances from.
static void SetBudgetViews(UWorld *world, liberafx::EffectWorld &executor)
{
    double positions[liberafx::kLbMaxBudgetViews * 3];
    auto count = std::size_t{};
    if (world)
        for (auto it = world->GetPlayerControllerIterator(); it && count < liberafx::kLbMaxBudgetViews; ++it)
            if (const auto *controller = it->Get(); controller && controller->PlayerCameraManager)
            {
                const auto location = controller->PlayerCameraManager->GetCameraLocation();
                positions[count * 3] = location.X;
                positions[count * 3 + 1] = location.Y;
                positions[count * 3 + 2] = location.Z;
                ++count;
            }
    (void)executor.setViews(positions, count);
}
void ReportDanglingReads(UWorld *world, FState &state);
class FWorlds
{
    TMap<TWeakObjectPtr<UWorld>, TSharedPtr<FState>> States;
    FDelegateHandle TickHandle, CleanupHandle, EndOfFrameHandle, TickStartHandle, TickEndHandle;

  public:
    FWorlds()
    {
        TickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWorlds::Tick);
        CleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FWorlds::Cleanup);
        // #256: the frame goes to the renderer (end-of-frame updates) or the next frame starts: the advance is done.
        EndOfFrameHandle = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddRaw(this, &FWorlds::FinishWorld);
        TickStartHandle = FWorldDelegates::OnWorldTickStart.AddLambda([this](UWorld *world, ELevelTick, float)
        {
            FinishWorld(world);
        });
        TickEndHandle = FWorldDelegates::OnWorldTickEnd.AddRaw(this, &FWorlds::DeliverRest);
    }
    ~FWorlds()
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
        FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
        FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(EndOfFrameHandle);
        FWorldDelegates::OnWorldTickStart.Remove(TickStartHandle);
        FWorldDelegates::OnWorldTickEnd.Remove(TickEndHandle);
    }
    // #352: what Tick did not hand over, because this level has no effect with a global (what the level before it sent), or
    // because the game is paused: the engine calls Tick only while actors tick.
    void DeliverRest(UWorld *world, ELevelTick, float)
    {
        if (!world || !world->IsGameWorld()) return;
        if (const auto *state = Find(world); state && state->bInFlight) return; // it delivers when it is done
        if (auto *globals = ULiberaGlobals::Get(world)) globals->EndFrame();
    }
    void FinishWorld(UWorld *world)
    {
        if (GInFlight.load(std::memory_order_relaxed) == 0) return;
        auto lifetime = States.FindRef(world);
        if (lifetime) Finish(world, *lifetime);
    }
    void JoinWorld(UWorld *world)
    {
        if (GInFlight.load(std::memory_order_relaxed) == 0) return;
        if (!world) // a component that lost its world (garbage collection): every world's advance
        {
            for (auto &entry : States)
                if (entry.Value) Wait(*entry.Value);
            return;
        }
        if (auto *state = Find(world)) Wait(*state);
    }
    static bool AsyncWorld(UWorld *world)
    {
        return world && world->bInTick && world->IsGameWorld() && CVarLiberaAsyncAdvance.GetValueOnGameThread() != 0;
    }
    // #256: the start of TG_PostUpdateWork: starts the advance early unless an effect of this world queued later than that lately.
    void KickEarly(UWorld *world)
    {
        auto lifetime = States.FindRef(world);
        if (!lifetime || !AsyncWorld(world) || GFrameCounter - lifetime->LateFrame <= 2) return;
        Start(world, lifetime);
    }
    TSharedPtr<FState> Share(UWorld *world)
    {
        return States.FindRef(world);
    }
    FState *Find(UWorld *world)
    {
        auto *found = States.Find(world);
        return found ? found->Get() : nullptr;
    }
    FState &Get(UWorld *world)
    {
        auto &value = States.FindOrAdd(world);
        if (!value)
        {
            value = MakeShared<FState>();
        }
        return *value;
    }
    void Cleanup(UWorld *world, bool, bool)
    {
        if (auto lifetime = States.FindRef(world))
        {
            Finish(world, *lifetime);
            if (lifetime->Kick && lifetime->Kick->IsTickFunctionRegistered()) lifetime->Kick->UnRegisterTickFunction();
        }
        States.Remove(world);
    }
    void Tick(UWorld *world, ELevelTick, float deltaSeconds)
    {
        auto lifetime = States.FindRef(world);
        auto *state = lifetime.Get();
        if (!state)
        {
            return;
        }
        // #290: also what effects sent that advanced on their own, or that are gone. An advance in flight delivers when it is done.
        ON_SCOPE_EXIT
        {
            const auto advanced = lifetime->bAdvanced;
            lifetime->bAdvanced = false;
            if (lifetime->bInFlight) return;
            // An effect that starts later does not hear what the game sent in a frame without effects.
            if (!advanced && lifetime->Executor && lifetime->Executor->claimOwnerThread() == liberafx::Result::Ok)
            {
                if (lifetime->GlobalStore) lifetime->Executor->skipGlobalSignals();
                if (!world->IsPaused()) (void)lifetime->Executor->passTime(deltaSeconds); // #562: the wind that effects left ages without them
            }
            if (auto *globals = lifetime->Globals.Get()) globals->Deliver();
        };
        // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
        (void)state->Prepared.update();
        if (!AsyncWorld(world))
        {
            Advance(world, *state);
            return;
        }
        // #256: effects that queued after the early start: the early advance completes, these advance now, and the next
        // frames start once every effect has queued.
        if (state->bQueuedLate) state->LateFrame = GFrameCounter;
        state->bQueuedLate = false;
        if (state->bInFlight && !state->Pending.IsEmpty())
        {
            Finish(world, *state);
            Advance(world, *state);
            return;
        }
        Start(world, lifetime);
        EnsureKick(world, *state);
    }
    void EnsureKick(UWorld *world, FState &state)
    {
        if (state.Kick || !world->PersistentLevel) return;
        state.Kick = MakeUnique<FKickTick>();
        state.Kick->World = world;
        state.Kick->TickGroup = kLbKickGroup;
        state.Kick->EndTickGroup = kLbKickGroup;
        state.Kick->SetPriorityIncludingPrerequisites(true); // first in its group
        state.Kick->bCanEverTick = true;
        state.Kick->bStartWithTickEnabled = true;
        state.Kick->bTickEvenWhenPaused = true; // #289: effects that tick while paused still advance together
        state.Kick->RegisterTickFunction(world->PersistentLevel);
    }
    // Gathers the queued frames into Frames (game thread): the effects still current, the scene depth, the budget.
    std::size_t Gather(UWorld *world, FState &state)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_World_Gather);
        state.GatherStart = FPlatformTime::Seconds();
        Swap(state.Pending, state.Ready);
        auto count = std::size_t{};
        for (auto i = 0; i < state.Ready.Num(); ++i)
        {
            const auto &next = state.Ready[i];
            state.Indices[i] = SIZE_MAX;
            auto *component = next.Component.Get();
            // Paused after it was queued: this frame has not run, so the pause drops it.
            if (component && !component->IsPaused() && component->SharedFrameIsCurrent(next.Host, next.Generation))
            {
                // World Field (#92): effect world is host world under the basis; each system is placed by
                // its Draw Matrix (an effect that follows its actor wires Owner Matrix into it).
                if (count == 0) state.Basis = next.Host->coordinateBasis();
                else if (!state.bMixedBasisWarned &&
                    !liberafx::sameCoordinateBasis(state.Basis, next.Host->coordinateBasis()))
                {
                    // #162: Fields, queries and physics events of the world use the first host's basis.
                    state.bMixedBasisWarned = true;
                    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: effects with different Effect Axes or Host Units Per Metre "
                        "share one world; its Fields and physics use the first effect's. Give them the same basis."));
                }
                state.Indices[i] = count;
                state.Frames[count++] = {next.Host, next.Time, next.Delta};
            }
        }
        UpdateSceneDepth(world, state, count);
        // #233: the profile's budget (again when the game sets another profile) and the players' cameras.
        if (const auto serial = LiberaRuntimeProfileSerial(); serial != state.BudgetSerial)
        {
            ApplyLiberaRuntimeProfileBudget(*state.Executor);
            state.BudgetSerial = serial;
        }
        SetBudgetViews(world, *state.Executor);
        state.AdvanceStart = FPlatformTime::Seconds();
        return count;
    }
    // #290: the largest delta, until the engine's own frame delta is passed here.
    static double WorldDelta(const FState &state, std::size_t count)
    {
        auto delta = 0.0;
        for (auto index = std::size_t{}; index < count; ++index) delta = FMath::Max(delta, state.Frames[index].delta);
        return delta;
    }
    void Advance(UWorld *world, FState &stateRef)
    {
        Finish(world, stateRef);
        if (stateRef.Pending.IsEmpty() || !stateRef.Executor) return;
        const auto count = Gather(world, stateRef);
        stateRef.bAdvanced = true;
        const auto status = stateRef.Executor->advance(stateRef.Frames.data(), count, WorldDelta(stateRef, count));
        stateRef.AdvanceEnd = FPlatformTime::Seconds();
        stateRef.WaitSeconds = 0;
        Complete(world, stateRef, count, status);
    }
    // #256: starts the advance of the queued frames on a task; Finish waits for it and completes the components.
    void Start(UWorld *world, const TSharedPtr<FState> &lifetime)
    {
        auto &state = *lifetime;
        if (state.bInFlight || state.Pending.IsEmpty() || !state.Executor) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_World_Start);
        // An effect whose callbacks must run on the owner thread (not worker safe) keeps the frame on the game thread.
        for (const auto &next : state.Pending)
            if (auto *component = next.Component.Get(); component &&
                component->SharedFrameIsCurrent(next.Host, next.Generation) && !next.Host->supportsWorkerExecution())
            {
                Advance(world, state);
                return;
            }
        state.InFlightCount = Gather(world, state);
        state.bInFlight = state.bAdvanced = true;
        ++GInFlight;
        ++GAdvanceCounts.Started;
        state.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [lifetime]
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(LiberaSharedEffects_AsyncAdvance);
            auto status = lifetime->Executor->claimOwnerThread();
            if (status == liberafx::Result::Ok)
                status = lifetime->Executor->advance(lifetime->Frames.data(), lifetime->InFlightCount,
                                                     WorldDelta(*lifetime, lifetime->InFlightCount));
            lifetime->AdvanceEnd = FPlatformTime::Seconds();
            return status;
        });
    }
    // Waits for the advance in flight (game thread); the components complete later, at Finish.
    static void Wait(FState &state)
    {
        if (!state.bInFlight || state.Task.IsCompleted()) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(LiberaSharedEffects_WaitAdvance);
        const auto start = FPlatformTime::Seconds();
        state.Task.Wait();
        state.WaitSeconds += FPlatformTime::Seconds() - start;
    }
    void Finish(UWorld *world, FState &state)
    {
        if (!state.bInFlight) return;
        Wait(state);
        const auto status = state.Task.GetResult();
        state.Task = {};
        (void)state.Executor->claimOwnerThread(); // the game thread owns the world again
        state.bInFlight = false;
        --GInFlight;
        Complete(world, state, state.InFlightCount, status);
        state.WaitSeconds = 0;
    }
    void Complete(UWorld *world, FState &stateRef, std::size_t count, liberafx::Result status)
    {
        auto *state = &stateRef;
        const auto completeStart = FPlatformTime::Seconds();
        LiberaHandoffTimings::Reset();
        state->LastPhysics.Reset();
        if (status == liberafx::Result::Ok)
        {
            ReportDanglingReads(world, *state);
            // Published Fields with "Also push engine physics" (world-layers.md §8 part 3).
            const auto events = state->Executor->physicsEvents(nullptr, 0, state->Basis);
            if (events != 0)
            {
                state->LastPhysics.SetNum(static_cast<int32>(FMath::Min<std::size_t>(events, 256)));
                state->Executor->physicsEvents(state->LastPhysics.GetData(), state->LastPhysics.Num(), state->Basis);
                ApplyPhysicsEvents(world, state->LastPhysics.GetData(), state->LastPhysics.Num());
            }
            PrepareRender(*state, count);
        }
        {
            // #265: the CPU sprites these completions draw join the world's draw batches, built once after them.
            const LiberaCpuSpriteBatches::FCollect batches(world);
            // #278: the GPU systems these completions step share their pools across effects: one batch scope for the
            // world's advance records them together (one pass per kernel and pool), when the scope closes.
            ULiberaGpuEffectRuntime::BeginGpuBatch();
            ON_SCOPE_EXIT { ULiberaGpuEffectRuntime::EndGpuBatch(); };
            for (auto i = 0; i < state->Ready.Num(); ++i)
            {
                const auto next = state->Ready[i];
                const auto index = state->Indices[i];
                auto *component = next.Component.Get();
                if (index < count && component && component->SharedFrameIsCurrent(next.Host, next.Generation))
                {
                    const auto result = status == liberafx::Result::Ok ? state->Frames[index].result
                                                                       : next.Host->advance(next.Time, next.Delta);
                    component->CompleteSharedFrame(next.Host, next.Generation, next.Delta, static_cast<uint8>(result),
                                                   static_cast<int32>(count));
                }
            }
        }
        state->Ready.Reset();
        const auto end = FPlatformTime::Seconds();
        state->Timings = {state->AdvanceStart - state->GatherStart, state->AdvanceEnd - state->AdvanceStart,
                          end - completeStart, state->Executor->stats()};
        for (auto stage = 0; stage < static_cast<int32>(LiberaHandoffTimings::EStage::Count); ++stage)
            state->Timings.Stages[stage] = LiberaHandoffTimings::Seconds(static_cast<LiberaHandoffTimings::EStage>(stage));
        state->Timings.Wait = state->WaitSeconds;
        if (auto *globals = state->Globals.Get()) globals->Deliver(); // last: a handler may end this world
    }
};
// #256: the render data of every advanced component that needs no engine object (its CPU sprites' particles, read and
// packed by Core), on the game's threads (#251) at once; then the game thread completes the components one by one.
void PrepareRender(FState& state, std::size_t count)
{
    const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Prepare);
    state.Prepares.Reset();
    if (CVarLiberaPrepareRender.GetValueOnGameThread() == 0) return;
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Prepare_Collect);
        for (auto i = 0; i < state.Ready.Num(); ++i)
        {
            const auto& next = state.Ready[i];
            auto* component = next.Component.Get();
            if (state.Indices[i] < count && component && component->SharedFrameIsCurrent(next.Host, next.Generation))
                component->CollectSharedRender(next.Host, next.Generation, state.Prepares);
        }
    }
    state.Preparer.prepare(FLiberaTaskScheduler::GetGameThreads(), state.Prepares.Draws.GetData(),
        static_cast<std::size_t>(state.Prepares.Draws.Num()));
    FLiberaSpawnableRenderState::FinishPrepared(state.Prepares);
    state.Prepares.Reset();
}
// #203 stage C (dependency-graph.md §6): a shared Point Set name an effect reads that nothing has published for a
// second is a dangling read: warned once (again after it was published and dangles anew). Checked twice a second.
void ReportDanglingReads(UWorld *world, FState &state)
{
    constexpr int64 Patience = 60, Every = 30;
    if (++state.Advances % Every != 0) return;
    auto count = std::size_t{};
    if (state.Executor->danglingSharedReads(count) != liberafx::Result::Ok) return;
    TSet<FString> now;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        char text[516]{};
        auto length = std::size_t{};
        if (state.Executor->danglingSharedRead(index, text, sizeof(text), length) != liberafx::Result::Ok) continue;
        const auto name = FString(UTF8_TO_TCHAR(text));
        now.Add(name);
        const auto since = state.DanglingSince.FindOrAdd(name, state.Advances);
        if (state.Advances - since >= Patience && !state.DanglingWarned.Contains(name))
        {
            state.DanglingWarned.Add(name);
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: effects in %s read the shared Point Set name '%s', but nothing publishes it. "
                "Put a Libera Point Source with that Shared Name on the actor that owns the points."),
                world ? *world->GetName() : TEXT("a world"), *name);
        }
    }
    for (auto item = state.DanglingSince.CreateIterator(); item; ++item)
        if (!now.Contains(item.Key()))
        {
            state.DanglingWarned.Remove(item.Key());
            item.RemoveCurrent();
        }
}
// #175: hands the newest scene depth to the effect world while one of this frame's effects collides with it.
void UpdateSceneDepth(UWorld *world, FState &state, std::size_t count)
{
    auto uses = false;
    for (auto i = std::size_t{}; i < count && !uses; ++i)
        uses = static_cast<const liberafx::SpawnableHost *>(state.Frames[i].host)->usesSceneDepth();
    if (LiberaWithoutGraphics() && !state.bSceneDepthTestImage) return; // #390: no camera has a depth
    if (uses && !state.SceneDepth && world && world->Scene) state.SceneDepth = MakeUnique<FLiberaSceneDepthReadback>(world->Scene);
    if (state.SceneDepth) state.SceneDepth->SetEnabled(uses && !state.bSceneDepthTestImage);
    state.bSceneDepthReading = uses && state.SceneDepth && !state.bSceneDepthTestImage;
    if (!uses)
    {
        if (state.bSceneDepthSet) (void)state.Executor->setSceneDepth({}, state.Basis);
        state.bSceneDepthSet = false;
        return;
    }
    auto &image = state.SceneDepthImage;
    if (!state.bSceneDepthTestImage && (!state.SceneDepth || !state.SceneDepth->Consume(image))) return;
    auto native = liberafx::SceneDepthImage{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) native.cameraTransform[row * 4 + column] = image.CameraToWorld.M[row][column];
    native.p00 = image.P00;
    native.p11 = image.P11;
    native.width = static_cast<std::uint32_t>(image.Width);
    native.height = static_cast<std::uint32_t>(image.Height);
    native.depth = image.Depth.GetData();
    state.bSceneDepthSet = state.Executor->setSceneDepth(native, state.Basis) == liberafx::Result::Ok;
}
static FWorlds &Worlds()
{
    static FWorlds value;
    return value;
}
void FKickTick::ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&)
{
    if (auto *world = World.Get()) Worlds().KickEarly(world);
}
} // namespace LiberaSharedEffects

bool LiberaSceneDepthForCpu::IsReading(UWorld *world)
{
    const auto *state = world ? LiberaSharedEffects::Worlds().Find(world) : nullptr;
    return state && state->bSceneDepthReading;
}

void LiberaSceneDepthForCpu::SetImageForTest(UWorld *world, const FLiberaSceneDepthImage &image)
{
    if (!world) return;
    auto &state = LiberaSharedEffects::Worlds().Get(world);
    state.SceneDepthImage = image;
    state.bSceneDepthTestImage = image.Width > 0 && image.Height > 0;
}

namespace LiberaSharedEffects
{
void EnableSharedWorld(UWorld *world)
{
    if (IsInGameThread() && world) Worlds().Get(world).bEnabledOutsideGame = true;
}
bool IsSharedWorld(UWorld *world)
{
    if (!world) return false;
    if (world->IsGameWorld()) return true;
    auto *state = Worlds().Find(world);
    return state && state->bEnabledOutsideGame;
}
void ResetSharedWorld(UWorld *world)
{
    if (!IsInGameThread() || !world || world->IsGameWorld()) return;
    auto *state = Worlds().Find(world);
    if (!state || !state->bEnabledOutsideGame) return;
    AdvanceNow(world);
    auto options = liberafx::EffectWorldOptions{};
    options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
        static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
    options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
    auto fresh = std::unique_ptr<liberafx::EffectWorld>{};
    if (liberafx::EffectWorld::create(options, fresh) == liberafx::Result::Ok)
    {
        ApplyLiberaRuntimeProfileBudget(*fresh); // #233
        state->Executor = MoveTemp(fresh);
    }
}
void UseGlobals(UWorld *world, ULiberaGlobals &globals, const std::shared_ptr<liberafx::GlobalGameIo> &store)
{
    if (!IsInGameThread() || !IsSharedWorld(world)) return;
    auto &state = Worlds().Get(world);
    if (!state.Executor || state.GlobalStore == store) return;
    FWorlds::Wait(state);
    if (state.Executor->claimOwnerThread() != liberafx::Result::Ok || state.Executor->setGlobalGameIo(store) != liberafx::Result::Ok) return;
    state.Globals = &globals;
    state.GlobalStore = store;
}
void JoinAdvance(UWorld *world)
{
    if (GInFlight.load(std::memory_order_relaxed) == 0 || !IsInGameThread()) return;
    ++GAdvanceCounts.Joined;
    Worlds().JoinWorld(world);
}
const FAdvanceCounts &AdvanceCounts()
{
    return GAdvanceCounts;
}
int32 QueuedFrames(UWorld *world, const liberafx::SpawnableHost *host)
{
    auto count = 0;
    if (const auto *state = Worlds().Find(world))
        for (const auto &entry : state->Pending) count += entry.Host == host;
    return count;
}
void AdvanceNow(UWorld *world)
{
    if (!IsInGameThread() || !world) return;
    // The state stays alive through the advance even if an event handler tears the world's state down.
    auto &worlds = Worlds();
    auto lifetime = worlds.Share(world);
    if (lifetime) worlds.Advance(world, *lifetime);
}
liberafx::Result Prepare(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto &prepared = Worlds().Get(world).Prepared;
    // #153: the platform profile caps how far pools grow (preparedHostPool) and what they hold (preparedPoolMemoryMiB).
    const auto maximum = LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedHostPool), 0);
    const auto mebibytes =
        LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedPoolMemoryMiB), 0);
    prepared.setLimits(static_cast<std::size_t>(FMath::Min<uint64>(maximum, liberafx::kLbMaxPreparedHosts)), 0,
                       mebibytes > MAX_uint64 / (1024 * 1024) ? MAX_uint64 : mebibytes * 1024 * 1024);
    prepared.setThreads(FLiberaTaskScheduler::GetGameThreads()); // #259: preparation, growth and freeing on UE tasks
    prepared.setIdleTrimSeconds(static_cast<double>(
        LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedPoolIdleTrimSeconds), 0)));
    return prepared.prepare(bytes, size, options);
}
liberafx::Result TrimPrepared(UWorld *world, std::size_t keep)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto *state = Worlds().Find(world);
    return state ? state->Prepared.trim(keep) : liberafx::Result::Ok;
}
liberafx::Result Acquire(UWorld *world, const uint8 *bytes, std::size_t size,
                         const liberafx::SpawnableHostPoolOptions &options, liberafx::host::PlaybackHost &out)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto *state = Worlds().Find(world);
    return state ? state->Prepared.acquire(bytes, size, options, out) : liberafx::Result::NotReady;
}
bool LastFrameTimings(UWorld *world, FFrameTimings &out)
{
    JoinAdvance(world); // #256
    auto *state = IsInGameThread() ? Worlds().Find(world) : nullptr;
    if (!state) return false;
    out = state->Timings;
    return true;
}

liberafx::host::PreparedPlaybackStats PreparedStats(UWorld *world)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return {};
    }
    auto *state = Worlds().Find(world);
    return state ? state->Prepared.stats() : liberafx::host::PreparedPlaybackStats{};
}
namespace
{
// Tags as UTF-8 C strings for the core (at most 64).
struct FTagList
{
    TArray<FTCHARToUTF8> Storage;
    TArray<const char *> Pointers;
    explicit FTagList(const TArray<FString> &tags)
    {
        for (const auto &tag : tags)
            if (!tag.IsEmpty() && Pointers.Num() < 64) Storage.Emplace(*tag);
        for (const auto &item : Storage) Pointers.Add(item.Get());
    }
};
} // namespace
bool SetExternalShape(UWorld *world, uint64 id, const TArray<FString> &tags, const liberafx::ExternalFieldShape &shape)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world || !world->IsGameWorld()) return false;
    auto &state = Worlds().Get(world);
    if (!state.Executor) return false;
    const auto list = FTagList(tags);
    return state.Executor->setExternalShape(id, list.Pointers.GetData(), list.Pointers.Num(), shape, state.Basis) ==
           liberafx::Result::Ok;
}
void RemoveExternalShape(UWorld *world, uint64 id)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world) return;
    if (auto *state = Worlds().Find(world); state && state->Executor) state->Executor->removeExternalShape(id);
}
bool SetSharedPoints(UWorld *world, uint64 publisher, const FString &name, const TArray<FVector> &points,
                     const TArray<uint64> &ids, const TArray<FString> &attributes, const TArray<float> &values)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !IsSharedWorld(world) || ids.Num() != points.Num() ||
        values.Num() != points.Num() * attributes.Num() * 4)
        return false;
    auto &state = Worlds().Get(world);
    if (!state.Executor) return false;
    TArray<double> positions;
    positions.SetNumUninitialized(points.Num() * 3);
    for (auto index = 0; index < points.Num(); ++index)
        for (auto k = 0; k < 3; ++k) positions[index * 3 + k] = points[index][k];
    const auto list = FTagList(attributes);
    const auto utf8 = FTCHARToUTF8(*name);
    return state.Executor->setSharedPoints(publisher, utf8.Get(), positions.GetData(), ids.GetData(),
                                           static_cast<std::size_t>(points.Num()), list.Pointers.GetData(),
                                           static_cast<std::size_t>(list.Pointers.Num()), values.GetData(),
                                           state.Basis) == liberafx::Result::Ok;
}
void RemoveSharedPointPublisher(UWorld *world, uint64 publisher)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world) return;
    if (auto *state = Worlds().Find(world); state && state->Executor) state->Executor->removeSharedPointPublisher(publisher);
}
bool SharedPointStats(UWorld *world, const FString &name, liberafx::shared_points::NameStats &out)
{
    JoinAdvance(world); // #256
    out = {};
    if (!IsInGameThread() || !world) return false;
    auto *state = Worlds().Find(world);
    if (!state || !state->Executor) return false;
    const auto utf8 = FTCHARToUTF8(*name);
    return state->Executor->sharedPointStats(utf8.Get(), out) == liberafx::Result::Ok;
}
int32 DanglingSharedReads(UWorld *world, TArray<FString> &out)
{
    JoinAdvance(world); // #256
    out.Reset();
    if (!IsInGameThread() || !world) return 0;
    auto *state = Worlds().Find(world);
    auto count = std::size_t{};
    if (!state || !state->Executor || state->Executor->danglingSharedReads(count) != liberafx::Result::Ok) return 0;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        char text[516]{};
        auto length = std::size_t{};
        if (state->Executor->danglingSharedRead(index, text, sizeof(text), length) == liberafx::Result::Ok)
            out.Add(FString(UTF8_TO_TCHAR(text)));
    }
    return out.Num();
}
bool QueryFields(UWorld *world, const TArray<FString> &tags, uint8 mode, uint8 combine, const FVector &location,
                 liberafx::FieldQueryResult &out)
{
    JoinAdvance(world); // #256
    out = {};
    if (!IsInGameThread() || !world) return false;
    auto *state = Worlds().Find(world);
    if (!state || !state->Executor) return false;
    const auto list = FTagList(tags);
    const double position[3] = {location.X, location.Y, location.Z};
    return state->Executor->queryFields(list.Pointers.GetData(), list.Pointers.Num(), mode, combine, position, state->Basis,
                                        out) == liberafx::Result::Ok;
}
int32 LastPhysicsEvents(UWorld *world, TArray<liberafx::FieldPhysicsEvent> &out)
{
    out.Reset();
    if (auto *state = world ? Worlds().Find(world) : nullptr) out = state->LastPhysics;
    return out.Num();
}
void ApplyPhysicsEvents(UWorld *world, const liberafx::FieldPhysicsEvent *events, int32 count)
{
    if (!world || !events) return;
    for (auto index = 0; index < count; ++index)
    {
        const auto &event = events[index];
        const auto center = FVector(event.position[0], event.position[1], event.position[2]);
        const auto axis = FVector(event.direction[0], event.direction[1], event.direction[2]);
        if (!(event.radius > 0) || event.strength == 0) continue;
        TArray<FOverlapResult> overlaps;
        world->OverlapMultiByObjectType(overlaps, center, FQuat::Identity, FCollisionObjectQueryParams::AllDynamicObjects,
                                        FCollisionShape::MakeSphere(static_cast<float>(event.radius)));
        TSet<UPrimitiveComponent *> pushed;
        for (const auto &overlap : overlaps)
        {
            auto *body = overlap.GetComponent();
            if (!body || !body->IsSimulatingPhysics() || pushed.Contains(body)) continue;
            pushed.Add(body);
            const auto offset = body->GetComponentLocation() - center;
            const auto distance = offset.Size();
            const auto weight = FMath::Clamp(1.0 - distance / event.radius, 0.0, 1.0);
            // Libera's push: 0 toward the center (Strength > 0 pulls), 1 along the direction, 2 around it.
            auto direction = FVector::ZeroVector;
            if (event.forceMode == 1) direction = axis;
            else if (event.forceMode == 2) direction = FVector::CrossProduct(axis, offset).GetSafeNormal();
            else direction = -offset.GetSafeNormal();
            const auto push = direction * event.strength * weight;
            if (event.impulse) body->AddImpulse(push, NAME_None, true);
            else body->AddForce(push, NAME_None, true);
        }
    }
}
bool Queue(ULiberaSpawnableComponent &component, liberafx::SpawnableHost &host, uint64 generation, double time,
           double delta)
{
    auto *world = component.GetWorld();
    if (!IsSharedWorld(world) || !host.supportsSharedExecution())
    {
        return false;
    }
    auto &state = Worlds().Get(world);
    if (state.Pending.Num() == 1024)
    {
        return false;
    }
    for (const auto &entry : state.Pending)
    {
        // #592: a play that stopped before the world advanced it is still here, and the next one may get its host, or another
        // host at the same place in memory. Only the same play has its frame already.
        if (entry.Host == &host && entry.Generation == generation && entry.Component.Get() == &component)
        {
            return false;
        }
    }
    if (!state.Executor)
    {
        auto options = liberafx::EffectWorldOptions{};
        options.maximumEffects = static_cast<std::size_t>(LiberaRuntimeProfileLimit(
            static_cast<int32>(liberafx::profile::Limit::MaxEffects), options.maximumEffects)); // #109
        options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
        if (liberafx::EffectWorld::create(options, state.Executor) != liberafx::Result::Ok)
        {
            return false;
        }
        ApplyLiberaRuntimeProfileBudget(*state.Executor); // #233
        if (state.GlobalStore) (void)state.Executor->setGlobalGameIo(state.GlobalStore);
    }
    state.Pending.Add({&component, &host, generation, time, delta});
    // The group that runs now, not the one of a component: the playback inside a Libera Effect component does not tick itself.
    state.bQueuedLate |= world->bInTick && world->TickGroup >= kLbKickGroup;
    return true;
}
} // namespace LiberaSharedEffects
