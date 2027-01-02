#include "LiberaSharedEffectWorld.h"
#include "Transport/LiberaTaskScheduler.h"
#include "Transport/LiberaQualityContext.h"
#include "Transport/LiberaNativeState.h"
#include "liberafx/Numbers.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "Components/SceneComponent.h"
#include "GameDelegates.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaEffectComponent.h"
#include "Tasks/Task.h"
#include "Transport/LiberaStage.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "CollisionQueryParams.h"
#include "WorldCollision.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "Transport/LiberaSceneDepthForCpu.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "Render/LiberaDrawViews.h"
#include "Render/LiberaGraphics.h"
#include "Render/LiberaProjectDraws.h"
#include "Render/LiberaSpawnableRenderState.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Level.h"
#include <atomic>
#include <array>
#include <utility>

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
    TEXT("#256: 1 (default) advances a game world's shared effects on a task: started once every effect has asked for its ")
    TEXT("frame (at the start of TG_PostUpdateWork, or after the actors' tick when one asks later) and waited for before the ")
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
struct FState
{
    std::unique_ptr<liberafx::EffectWorld> Executor;
    TSharedPtr<FLiberaStage> Stage; // the game's; or its own, when there is no game
    bool bAlone = false; // the world of a single component that nobody else shares: no camera and no scene depth
    // The frame that is open, and who asked for the next one.
    liberafx::StageItem *Items = nullptr;
    std::size_t Count = 0;
    double AddedDelta = -1; // the largest; negative: nobody
    bool bFramed = false; // since the end of the last tick of the world
    bool bSteppedByCaller = false; // AdvanceNow, since the last Tick
    bool bCompleting = false;
    // #256 / #394: the draws of every component and instance whose render data the game's threads prepare after the
    // advance. Kept, so no frame allocates them.
    FLiberaPrepareDraws Prepares;
    liberafx::CpuSpritePreparer Preparer;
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
    bool bBudgeted = false; // else nothing is ranked, and nobody asks for a distance
    LiberaSharedEffects::FFrameTimings Timings; // #251
    // #256 async advance: the task. Until it is done, every call of the stage is refused, so whoever makes one waits (JoinAdvance).
    UE::Tasks::TTask<liberafx::Result> Task;
    bool bInFlight = false;
    double GatherStart = 0, AdvanceStart = 0, WaitSeconds = 0;
    std::atomic<double> AdvanceEnd{0};
    uint64 LateFrame = 0; // GFrameCounter of the last frame in which an effect asked too late for the early start
    bool bQueuedLate = false; // since the last Tick
    TUniquePtr<FKickTick> Kick;
    std::shared_ptr<liberafx::GlobalGameIo> GlobalStore;
    TMap<FString, int64> DanglingSince;
    TSet<FString> DanglingWarned;
    TSet<TWeakObjectPtr<ULiberaEffectComponent>> PictureDue; // DrawLater
    ~FState() { Forget(); }
    void Forget()
    {
        if (Stage && Executor) (void)Stage->Native()->forgetWorld(*Executor);
        Items = nullptr;
        Count = 0;
        AddedDelta = -1;
    }
    void ReadBudget()
    {
        BudgetSerial = LiberaRuntimeProfileSerial();
        bBudgeted = ApplyLiberaRuntimeProfileBudget(*Executor);
    }
    bool HasExecutor()
    {
        if (Executor) return true;
        auto options = liberafx::EffectWorldOptions{};
        if (bAlone) options.maximumEffects = 1;
        options.threads = FLiberaTaskScheduler::GetGameThreads(); // #251
        if (liberafx::EffectWorld::create(options, Executor) != liberafx::Result::Ok) return false;
        if (!bAlone) ReadBudget();
        if (GlobalStore) (void)Executor->setGlobalGameIo(GlobalStore);
        return true;
    }
};
void UpdateSceneDepth(UWorld *world, FState &state, std::size_t count);
void PrepareRender(FState &state, std::size_t count);
// #233 (quality-lod.md §8.3): the camera locations (host coordinates) the budget measures distances from: of the players, and of the scene
// captures that have drawn lately, as a monitor or a map (#647).
static void SetBudgetViews(UWorld *world, liberafx::EffectWorld &executor)
{
    double positions[liberafx::kLbMaxBudgetViews * 3];
    auto count = std::size_t{};
    const auto add = [&](const FVector &location)
    {
        if (count == liberafx::kLbMaxBudgetViews) return;
        positions[count * 3] = location.X;
        positions[count * 3 + 1] = location.Y;
        positions[count * 3 + 2] = location.Z;
        ++count;
    };
    if (world)
        for (auto it = world->GetPlayerControllerIterator(); it; ++it)
            if (const auto *controller = it->Get(); controller && controller->PlayerCameraManager) add(controller->PlayerCameraManager->GetCameraLocation());
    for (const auto &location : LiberaDrawViews::Captures(world)) add(location);
    (void)executor.setViews(positions, count);
}
void ReportDanglingReads(UWorld *world, FState &state);
class FWorlds
{
    TMap<TWeakObjectPtr<UWorld>, TSharedPtr<FState>> States;
    FDelegateHandle TickHandle, CleanupHandle, EndOfFrameHandle, TickStartHandle, TickEndHandle, EndPlayHandle;

  public:
    liberafx::host::PreparedPlaybackCache Prepared; // of all worlds: a pool belongs to its effect, which outlives them

    FWorlds()
    {
        TickHandle = FWorldDelegates::OnWorldPostActorTick.AddRaw(this, &FWorlds::Tick);
        CleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FWorlds::Cleanup);
        // #256: the frame goes to the renderer (end-of-frame updates) or the next frame starts: the advance is done.
        EndOfFrameHandle = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddRaw(this, &FWorlds::EndOfFrame);
        TickStartHandle = FWorldDelegates::OnWorldTickStart.AddLambda([this](UWorld *world, ELevelTick, float)
        {
            FinishWorld(world);
        });
        TickEndHandle = FWorldDelegates::OnWorldTickEnd.AddRaw(this, &FWorlds::FrameOfRest);
        // Play in the editor has ended, and its worlds are gone: the next Play starts like a new game, though the editor keeps the assets.
        EndPlayHandle = FGameDelegates::Get().GetEndPlayMapDelegate().AddLambda([this] { Prepared.clear(); });
    }
    ~FWorlds()
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(TickHandle);
        FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
        FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(EndOfFrameHandle);
        FWorldDelegates::OnWorldTickStart.Remove(TickStartHandle);
        FWorldDelegates::OnWorldTickEnd.Remove(TickEndHandle);
        FGameDelegates::Get().GetEndPlayMapDelegate().Remove(EndPlayHandle);
    }
    // The frame that Tick did not make, because this level had no effect yet (the end of the level before it is still to tell), or
    // because the game is paused: the engine calls Tick only while actors tick. No time passes.
    void FrameOfRest(UWorld *world, ELevelTick, float)
    {
        if (!world || !world->IsGameWorld()) return;
        if (const auto *globals = ULiberaGlobals::Get(world); !Find(world) && !(globals && globals->HasStage())) return;
        (void)Get(world);
        const auto lifetime = Share(world);
        if (!lifetime->bFramed) Advance(world, lifetime, 0);
        lifetime->bFramed = false;
    }
    void FinishWorld(UWorld *world)
    {
        if (GInFlight.load(std::memory_order_relaxed) == 0) return;
        if (const auto lifetime = States.FindRef(world)) Finish(world, lifetime);
    }
    void EndOfFrame(UWorld *world)
    {
        FinishWorld(world);
        DrawDue(world, false);
    }
    // onlySteps: before an advance, what the GPU has not seen of the last one; the picture of the frame comes later. The batch is
    // closed here: before the next advance, and before the engine draws (docs/design/playback-object.md §4 a2).
    void DrawDue(UWorld *world, bool onlySteps)
    {
        const auto lifetime = States.FindRef(world);
        if (!lifetime || lifetime->PictureDue.IsEmpty() || lifetime->bCompleting) return;
        auto due = TArray<TWeakObjectPtr<ULiberaEffectComponent>>{};
        for (const auto &effect : lifetime->PictureDue)
        {
            const auto *play = effect.IsValid() ? FLiberaStage::Play(FLiberaStage::User(*effect)) : nullptr;
            if (play && (!onlySteps || play->IsStepDue())) due.Add(effect);
        }
        if (!onlySteps) lifetime->PictureDue.Reset();
        if (due.IsEmpty()) return;
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_DrawLater);
        const LiberaCpuSpriteBatches::FCollect batches(world);
        FLiberaGpuEffectRuntime::BeginGpuBatch();
        ON_SCOPE_EXIT { FLiberaGpuEffectRuntime::EndGpuBatch(); };
        for (const auto &effect : due)
            if (auto *play = effect.IsValid() ? FLiberaStage::Play(FLiberaStage::User(*effect)) : nullptr)
                onlySteps ? play->DrawStepIfDue() : play->DrawIfDue();
    }
    // The advances in flight that the effects of this world take part in: a game has one stage for all its worlds.
    void JoinWorld(UWorld *world)
    {
        if (GInFlight.load(std::memory_order_relaxed) == 0) return;
        const auto *state = world ? Find(world) : nullptr; // no world: a component that lost it (garbage collection)
        for (auto &entry : States)
            if (entry.Value && entry.Value->bInFlight && (!state || entry.Value->Stage == state->Stage)) Wait(*entry.Value);
    }
    bool IsAdvancing(UWorld *world)
    {
        const auto *state = world ? Find(world) : nullptr;
        for (auto &entry : States)
            if (entry.Value && entry.Value->bInFlight && !entry.Value->Task.IsCompleted() && (!state || entry.Value->Stage == state->Stage)) return true;
        return false;
    }
    // One frame of a stage ends before the next one begins, also when that is of another world of the same game.
    void FinishStage(const TSharedPtr<FLiberaStage> &stage)
    {
        if (GInFlight.load(std::memory_order_relaxed) == 0) return;
        auto found = TArray<TPair<TWeakObjectPtr<UWorld>, TSharedPtr<FState>>, TInlineAllocator<2>>{};
        for (auto &entry : States)
            if (entry.Value && entry.Value->bInFlight && entry.Value->Stage == stage) found.Emplace(entry.Key, entry.Value);
        for (auto &item : found) Finish(item.Key.Get(), item.Value);
    }
    static bool AsyncWorld(UWorld *world)
    {
        return world && world->bInTick && world->IsGameWorld() && CVarLiberaAsyncAdvance.GetValueOnGameThread() != 0;
    }
    // #256: the start of TG_PostUpdateWork: starts the advance early unless an effect of this world asked later than that lately.
    void KickEarly(UWorld *world)
    {
        auto lifetime = States.FindRef(world);
        if (!lifetime || !AsyncWorld(world) || GFrameCounter - lifetime->LateFrame <= 2) return;
        if (!lifetime->bInFlight && lifetime->AddedDelta >= 0) Start(world, lifetime, world->IsPaused() ? 0 : world->GetDeltaSeconds());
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
            value->Stage = StageOf(world);
        }
        return *value;
    }
    // A world that no game runs in keeps the stage of its first effect.
    TSharedPtr<FLiberaStage> StageOf(UWorld *world)
    {
        if (auto *globals = ULiberaGlobals::Get(world)) return globals->Stage();
        if (const auto *state = Find(world); state && state->Stage) return state->Stage;
        return FLiberaStage::Create(nullptr);
    }
    void Cleanup(UWorld *world, bool, bool)
    {
        if (auto lifetime = States.FindRef(world))
        {
            Abandon(*lifetime);
            if (lifetime->Kick && lifetime->Kick->IsTickFunctionRegistered()) lifetime->Kick->UnRegisterTickFunction();
            lifetime->Forget(); // what is not told yet comes with the next frame of the game
        }
        States.Remove(world);
    }
    void Tick(UWorld *world, ELevelTick, float deltaSeconds)
    {
        const auto lifetime = States.FindRef(world);
        if (!lifetime) return;
        auto &state = *lifetime;
        // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
        (void)Prepared.update();
        const auto stepped = std::exchange(state.bSteppedByCaller, false);
        const auto late = std::exchange(state.bQueuedLate, false);
        if (late) state.LateFrame = GFrameCounter;
        if (AsyncWorld(world)) EnsureKick(world, state);
        const auto added = state.AddedDelta >= 0;
        if (state.bInFlight)
        {
            // #256: effects that asked after the early start: the early advance completes, these advance now, and the next frames
            // start once every effect has asked. The time of the world has passed already.
            if (added) Advance(world, lifetime, 0);
            return;
        }
        if (!added && stepped) return; // AdvanceNow made the frame
        // #562: also without effects, for the wind that they left and for what is still to tell.
        const auto delta = stepped || world->IsPaused() ? 0.0 : static_cast<double>(deltaSeconds);
        if (added && AsyncWorld(world)) Start(world, lifetime, delta);
        else Advance(world, lifetime, delta);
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
    // Opens the frame (game thread): who advances, what the effects read of the engine, the scene depth, the budget.
    bool Begin(UWorld *world, FState &state, double delta)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_World_Gather);
        if (!state.Stage || !state.HasExecutor()) return false;
        DrawDue(world, true);
        state.GatherStart = FPlatformTime::Seconds();
        state.AddedDelta = -1;
        state.bFramed = true;
        state.Stage->Listen();
        if (state.Stage->Native()->beginFrame(*state.Executor, delta, state.Items, state.Count) != liberafx::Result::Ok) return false;
        Gather(world, state);
        return true;
    }
    void Gather(UWorld *world, FState &state)
    {
        const auto count = state.Count;
        auto first = true;
        for (auto index = std::size_t{}; index < count; ++index)
        {
            const auto &item = state.Items[index];
            if (item.host->stopped()) continue; // over since the last frame (a Force, a tag): it takes no inputs, and the advance ends the play
            auto *play = FLiberaStage::Play(item.user);
            if (!play || !play->WriteInputs(*item.host)) continue; // it has failed: the stage leaves it out
            // World Field (#92): effect world is host world under the basis; each system is placed by
            // its Draw Matrix (an effect that follows its actor wires Owner Matrix into it).
            const auto basis = item.host->coordinateBasis();
            if (first) state.Basis = basis;
            else if (!state.bMixedBasisWarned && !liberafx::sameCoordinateBasis(state.Basis, basis))
            {
                // #162: Fields, queries and physics events of the world use the first host's basis.
                state.bMixedBasisWarned = true;
                UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: effects with different Effect Axes or Host Units Per Metre "
                    "share one world; its Fields and physics use the first effect's. Give them the same basis."));
            }
            first = false;
        }
        if (state.bAlone)
        {
            state.AdvanceStart = FPlatformTime::Seconds();
            return;
        }
        UpdateSceneDepth(world, state, count);
        // #233: the profile's budget (again when the game sets another profile) and the players' cameras.
        if (LiberaRuntimeProfileSerial() != state.BudgetSerial) state.ReadBudget();
        if (state.bBudgeted) SetBudgetViews(world, *state.Executor);
        state.AdvanceStart = FPlatformTime::Seconds();
    }
    void Advance(UWorld *world, const TSharedPtr<FState> &lifetime, double delta)
    {
        FinishStage(lifetime->Stage);
        if (Begin(world, *lifetime, delta)) Step(world, lifetime);
    }
    void Step(UWorld *world, const TSharedPtr<FState> &lifetime)
    {
        auto &state = *lifetime;
        const auto status = state.Stage->Native()->advance();
        state.AdvanceEnd = FPlatformTime::Seconds();
        state.WaitSeconds = 0;
        Complete(world, lifetime, status);
    }
    // #256: starts the advance on a task; Finish waits for it, draws and tells.
    void Start(UWorld *world, const TSharedPtr<FState> &lifetime, double delta)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_World_Start);
        auto &state = *lifetime;
        FinishStage(state.Stage);
        if (!Begin(world, state, delta)) return;
        // An effect whose callbacks must run on the owner thread (not worker safe) keeps the frame on the game thread.
        for (auto index = std::size_t{}; index < state.Count; ++index)
            if (!state.Items[index].host->supportsWorkerExecution())
            {
                Step(world, lifetime);
                return;
            }
        state.bInFlight = true;
        ++GInFlight;
        ++GAdvanceCounts.Started;
        state.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [lifetime]
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(LiberaSharedEffects_AsyncAdvance);
            auto status = lifetime->Executor->claimOwnerThread();
            if (status == liberafx::Result::Ok) status = lifetime->Stage->Native()->advance();
            lifetime->AdvanceEnd = FPlatformTime::Seconds();
            return status;
        });
    }
    // Steps by hand: this component alone, at once.
    liberafx::Result StepAlone(UWorld *world, const TSharedPtr<FState> &lifetime, liberafx::Player &player, double delta)
    {
        auto &state = *lifetime;
        FinishStage(state.Stage);
        if (!state.HasExecutor()) return liberafx::Result::InsufficientWork;
        DrawDue(world, true);
        state.Stage->Listen();
        auto *one = &player;
        if (const auto begun = state.Stage->Native()->beginStep(*state.Executor, &one, 1, delta, 0, state.Items, state.Count);
            begun != liberafx::Result::Ok) return begun;
        Gather(world, state);
        Step(world, lifetime);
        return liberafx::Result::Ok;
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
    static liberafx::Result Land(FState &state)
    {
        Wait(state);
        const auto status = state.Task.GetResult();
        state.Task = {};
        (void)state.Executor->claimOwnerThread(); // the game thread owns the world again
        state.bInFlight = false;
        --GInFlight;
        return status;
    }
    // The world goes while its frame is on the task: nothing of it is drawn, and its effects take their Signals with them.
    static void Abandon(FState &state)
    {
        if (state.bInFlight) (void)Land(state);
    }
    void Finish(UWorld *world, const TSharedPtr<FState> &lifetime)
    {
        auto &state = *lifetime;
        if (!state.bInFlight) return;
        const auto status = Land(state);
        const auto keep = lifetime; // a handler may end this world
        Complete(world, keep, status);
        keep->WaitSeconds = 0;
    }
    // Draws all that has advanced, then tells the game.
    void Complete(UWorld *world, const TSharedPtr<FState> &lifetime, liberafx::Result status)
    {
        auto *state = lifetime.Get();
        const auto stage = state->Stage;
        TGuardValue<bool> completing(state->bCompleting, true);
        const auto completeStart = FPlatformTime::Seconds();
        LiberaHandoffTimings::Reset();
        state->LastPhysics.Reset();
        if (status != liberafx::Result::Ok)
        {
            UE_LOG(LogTemp, Error, TEXT("LIBERA FX: the effects of %s did not advance in this frame (%s)."), world ? *world->GetName() : TEXT("a world"),
                *UEnum::GetValueAsString(ToLiberaResult(status)));
        }
        else if (state->Count != 0)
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
            PrepareRender(*state, state->Count);
        }
        {
            // #265: the CPU sprites these completions draw join the world's draw batches, built once after them.
            const LiberaCpuSpriteBatches::FCollect batches(world);
            // #278: the GPU systems these completions step share their pools across effects: one batch scope for the
            // world's advance records them together (one pass per kernel and pool), when the scope closes.
            FLiberaGpuEffectRuntime::BeginGpuBatch();
            ON_SCOPE_EXIT { FLiberaGpuEffectRuntime::EndGpuBatch(); };
            {
                TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Effect_Events);
                const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Events);
                stage->ApplyScopes();
            }
            for (auto index = std::size_t{}; index < state->Count; ++index)
            {
                // What the drawing registers in the engine may call the game, so an effect further on may be gone by now, or play anew.
                // A step by hand is refused until the events are told: the items stay.
                const auto &item = state->Items[index];
                if (auto *play = FLiberaStage::Play(item.user)) play->DrawFrame(item, static_cast<int32>(state->Count));
            }
        }
        const auto end = FPlatformTime::Seconds();
        state->Timings = {state->AdvanceStart - state->GatherStart, state->AdvanceEnd - state->AdvanceStart,
                          end - completeStart, state->Executor->stats()};
        for (auto part = 0; part < static_cast<int32>(LiberaHandoffTimings::EStage::Count); ++part)
            state->Timings.Stages[part] = LiberaHandoffTimings::Seconds(static_cast<LiberaHandoffTimings::EStage>(part));
        state->Timings.Wait = state->WaitSeconds;
        FLiberaProjectDraw::CallWaiting(); // #302: the project's code may destroy an effect, or this world
        stage->Tell(); // last: a handler may end this world
        (void)stage->Native()->endFrame();
        stage->FrameIsTold();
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
        for (auto index = std::size_t{}; index < count; ++index)
            if (auto* play = FLiberaStage::Play(state.Items[index].user)) play->CollectSharedRender(state.Items[index], state.Prepares);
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
    if (++state.Advances % LIBERA_SHARED_POINTS_ASK_FRAMES != 0) return;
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
        if (state.Advances - since >= LIBERA_SHARED_POINTS_WAIT_FRAMES && !state.DanglingWarned.Contains(name))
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
        uses = state.Items[i].host->usesSceneDepth();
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
    const auto lifetime = Worlds().Share(world);
    if (!lifetime || lifetime->bInFlight || lifetime->bCompleting) return;
    lifetime->Forget();
    lifetime->Executor.reset(); // the next frame makes a new one
}
void UseGlobals(UWorld *world, const std::shared_ptr<liberafx::GlobalGameIo> &store)
{
    if (!IsInGameThread() || !IsSharedWorld(world)) return;
    auto &state = Worlds().Get(world);
    if (state.GlobalStore == store || !state.HasExecutor()) return;
    FWorlds::Wait(state);
    if (state.Executor->claimOwnerThread() != liberafx::Result::Ok || state.Executor->setGlobalGameIo(store) != liberafx::Result::Ok) return;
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
bool IsAdvancing(UWorld *world)
{
    if (GInFlight.load(std::memory_order_relaxed) == 0) return false;
    return Worlds().IsAdvancing(world);
}
void AdvanceNow(UWorld *world)
{
    if (!IsInGameThread() || !world) return;
    auto &worlds = Worlds();
    const auto lifetime = worlds.Share(world);
    if (!lifetime || !lifetime->Stage || lifetime->bCompleting || lifetime->Stage->IsTelling()) return; // a handler: the frame goes on after it
    const auto delta = FMath::Max(lifetime->AddedDelta, 0.0);
    lifetime->bSteppedByCaller = true;
    worlds.Advance(world, lifetime, delta);
}
void DrawLater(ULiberaEffectComponent &component)
{
    if (auto *world = component.GetWorld()) Worlds().Get(world).PictureDue.Add(&component);
}
TSharedPtr<FLiberaStage> StageOf(UWorld *world)
{
    if (!IsInGameThread() || !world) return nullptr;
    if (auto *globals = ULiberaGlobals::Get(world)) return globals->Stage();
    return Worlds().Get(world).Stage;
}
liberafx::Result Add(ULiberaEffectComponent &component, liberafx::Player &player, const FLiberaStage &stage, double delta, double timeScale,
                     TSharedPtr<FState> &alone)
{
    auto *world = component.GetWorld();
    if (!world || !stage.Native()) return liberafx::Result::NotReady;
    if (!IsSharedWorld(world))
    {
        if (!alone)
        {
            alone = MakeShared<FState>();
            alone->bAlone = true;
        }
        if (!alone->Stage || alone->Stage.Get() != &stage)
        {
            alone->Forget();
            alone->Stage = const_cast<FLiberaStage &>(stage).AsShared();
        }
        if (auto *host = player.host(); host && host->timeSnapshot().timeScale != timeScale)
            if (const auto set = host->setTimeScale(timeScale); set != liberafx::Result::Ok) return player.fail(set, nullptr);
        const auto keep = alone; // a handler may destroy the component
        return Worlds().StepAlone(world, keep, player, delta);
    }
    auto &state = Worlds().Get(world);
    if (!state.HasExecutor()) return liberafx::Result::InsufficientWork;
    const auto result = stage.Native()->add(*state.Executor, player, {delta, timeScale, 0, 0});
    if (result != liberafx::Result::Ok) return result;
    state.AddedDelta = FMath::Max(state.AddedDelta, delta);
    // The group that runs now, not the one of the component: the game may call it from another tick.
    state.bQueuedLate |= world->bInTick && world->TickGroup >= kLbKickGroup;
    return result;
}
liberafx::Result Prepare(UWorld *world, const std::shared_ptr<const liberafx::host::EffectPlan> &plan,
                         const liberafx::SpawnableHostPoolOptions &options, const char *&refusal)
{
    refusal = nullptr;
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    auto &prepared = Worlds().Prepared;
    // #153: the platform profile caps how far pools grow (preparedHostPool) and what they hold (preparedPoolMemoryMiB).
    const auto maximum = LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedHostPool), 0);
    const auto mebibytes =
        LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedPoolMemoryMiB), 0);
    prepared.setLimits(static_cast<std::size_t>(FMath::Min<uint64>(maximum, liberafx::kLbMaxPreparedHosts)), 0,
                       mebibytes > MAX_uint64 / (1024 * 1024) ? MAX_uint64 : mebibytes * 1024 * 1024);
    prepared.setThreads(FLiberaTaskScheduler::GetGameThreads()); // #259: preparation, growth and freeing on UE tasks
    prepared.setIdleTrimSeconds(static_cast<double>(
        LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::PreparedPoolIdleTrimSeconds), 0)));
    const auto result = prepared.prepare(liberafx::host::PreparedPools::of(plan), options);
    refusal = prepared.takeRefusal();
    return result;
}
liberafx::Result TrimPrepared(UWorld *world, std::size_t keep)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    return Worlds().Prepared.trim(keep);
}
liberafx::Result Acquire(UWorld *world, const std::shared_ptr<const liberafx::host::EffectPlan> &plan,
                         const liberafx::SpawnableHostPoolOptions &options, liberafx::host::PlaybackHost &out)
{
    if (!IsInGameThread() || !world || !world->IsGameWorld())
    {
        return liberafx::Result::NotReady;
    }
    return Worlds().Prepared.acquire(liberafx::host::PreparedPools::of(plan), options, out);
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
    return Worlds().Prepared.stats();
}
bool SetExternalShape(UWorld *world, uint64 id, liberafx::SharedNames tags, const liberafx::ExternalFieldShape &shape)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world || !world->IsGameWorld()) return false;
    auto &state = Worlds().Get(world);
    if (!state.HasExecutor()) return false;
    return state.Executor->setExternalShape(id, tags, shape, state.Basis) == liberafx::Result::Ok;
}
void RemoveExternalShape(UWorld *world, uint64 id)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !world) return;
    if (auto *state = Worlds().Find(world); state && state->Executor) state->Executor->removeExternalShape(id);
}
bool SetSharedPoints(UWorld *world, uint64 publisher, liberafx::NameId name, const TArray<FVector> &points,
                     const TArray<uint64> &ids, liberafx::SharedNames attributes, const TArray<float> &values)
{
    JoinAdvance(world); // #256
    if (!IsInGameThread() || !IsSharedWorld(world) || ids.Num() != points.Num() ||
        values.Num() != points.Num() * static_cast<int32>(attributes.count) * 4)
        return false;
    auto &state = Worlds().Get(world);
    if (!state.HasExecutor()) return false;
    TArray<double> positions;
    positions.SetNumUninitialized(points.Num() * 3);
    for (auto index = 0; index < points.Num(); ++index)
        for (auto k = 0; k < 3; ++k) positions[index * 3 + k] = points[index][k];
    return state.Executor->setSharedPoints(publisher, name, positions.GetData(), ids.GetData(),
                                           static_cast<std::size_t>(points.Num()), attributes, values.GetData(),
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
bool QueryFields(UWorld *world, liberafx::SharedNames tags, uint8 mode, uint8 combine, const FVector &location,
                 liberafx::FieldQueryResult &out)
{
    JoinAdvance(world); // #256
    out = {};
    if (!IsInGameThread() || !world) return false;
    auto *state = Worlds().Find(world);
    if (!state || !state->Executor) return false;
    const double position[3] = {location.X, location.Y, location.Z};
    return state->Executor->queryFields(tags, mode, combine, position, state->Basis, out) == liberafx::Result::Ok;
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
        if (!(event.radius > 0) || event.speed == 0) continue;
        TArray<FOverlapResult> overlaps;
        world->OverlapMultiByObjectType(overlaps, center, FQuat::Identity, FCollisionObjectQueryParams::AllDynamicObjects,
                                        FCollisionShape::MakeSphere(static_cast<float>(event.radius)));
        TSet<UPrimitiveComponent *> pushed;
        for (const auto &overlap : overlaps)
        {
            auto *body = overlap.GetComponent();
            if (!body || !body->IsSimulatingPhysics() || pushed.Contains(body)) continue;
            pushed.Add(body);
            // Core says by how much in this frame.
            const auto middle = body->GetCenterOfMass();
            const double at[3]{middle.X, middle.Y, middle.Z};
            double velocity[3]{};
            liberafx::fieldPush(event, at, velocity);
            body->AddImpulse(FVector(velocity[0], velocity[1], velocity[2]), NAME_None, true);
        }
    }
}
} // namespace LiberaSharedEffects
