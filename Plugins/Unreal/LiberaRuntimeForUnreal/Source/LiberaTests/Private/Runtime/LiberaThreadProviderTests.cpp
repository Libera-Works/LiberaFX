#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
// #251 (docs/design/thread-provider.md): LIBERA FX runs on Unreal's task graph through ParallelFor, with the number of
// threads from libera.Threads.Lanes. 120 CPU Particle effects of four sizes advance 120 frames in one shared effect world
// on 1, 2 and 8 threads: every particle of every effect is equal bit for bit. Then 100 Fountain effects are timed on one
// thread and on the automatic number of threads.
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaHandoffTimings.h"
#include "Transport/LiberaTaskScheduler.h"
#include "Async/TaskGraphInterfaces.h"
#include "Async/Fundamental/Scheduler.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include <atomic>
#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaThreadProviderTest, "Libera.Runtime.ThreadProvider",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaThreadProviderTest
{
struct FEffect
{
    ULiberaSpawnableAsset* Package = nullptr;
    FGuid System;
};

struct FRun
{
    TArray<uint64> Digests;
    double AdvanceSeconds = 0; // the whole post-actor-tick broadcast
    // #251 breakdown (seconds over all frames): TickComponent of every component, then inside the broadcast the
    // gather, the effect world's advance (and its parallel / big / owner phases) and the per-component completion.
    double TickSeconds = 0, Gather = 0, Advance = 0, Complete = 0, Parallel = 0, Big = 0, Owner = 0;
    std::size_t ParallelEffects = 0, BigEffects = 0, OwnerEffects = 0;
    double Stages[9]{}; // #256: the completion broken down (LiberaHandoffTimings::EStage)
    double KickSeconds = 0, Wait = 0; // #256 async: the post-actor-tick broadcast alone; the game thread's wait
    bool Ok = true;
};

static UMaterial* MakeMaterial(EBlendMode blend)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = blend;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto* texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->GetEditorOnlyData()->Opacity.Connect(4, texture);
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();
    return material;
}

static void Mix(uint64& hash, const void* data, SIZE_T size)
{
    const auto* bytes = static_cast<const uint8*>(data);
    for (SIZE_T index = 0; index < size; ++index) hash = (hash ^ bytes[index]) * 1099511628211ull;
}

// One shared effect world (a new game world, so the effect world is created with the current lane setting).
static FRun Run(FAutomationTestBase& test, const TArray<FEffect>& effects, const TArray<int32>& kinds, int32 frames,
                UMaterial* additive, UMaterial* alpha, bool digest, int32 warmup = 0, bool async = false)
{
    auto run = FRun{};
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .RequiresHitProxies(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world))
    {
        run.Ok = false;
        return run;
    }
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };
    TArray<ULiberaEffectComponent*> components;
    for (auto index = 0; index < kinds.Num(); ++index)
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(FVector(100.0 * (index % 12), 100.0 * (index / 12), 0));
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = effects[kinds[index]].Package;
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), additive});
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), alpha});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!test.TestEqual(TEXT("Prepare"), effect->Prewarm(), ELiberaRuntimeResult::Ok) ||
            !test.TestEqual(TEXT("Play"), effect->Play(), ELiberaRuntimeResult::Ok))
        {
            run.Ok = false;
            return run;
        }
        components.Add(effect);
    }
    for (auto frame = 0; frame < warmup + frames; ++frame)
    {
        // #256: the first `warmup` frames fill the effects (steady state) and are not timed.
        const auto timed = frame >= warmup;
        const auto tickStart = FPlatformTime::Seconds();
        for (auto* effect : components) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        const auto start = FPlatformTime::Seconds();
        if (timed) run.TickSeconds += start - tickStart;
        // #256 async: inside the world's tick the advance starts on a task at the post-actor-tick broadcast and the
        // components complete at the end-of-frame updates (an engine frame's order; this world ticks no actors itself).
        world->bInTick = async;
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        world->bInTick = false;
        const auto kicked = FPlatformTime::Seconds();
        if (async) FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Broadcast(world);
        if (timed)
        {
            run.AdvanceSeconds += FPlatformTime::Seconds() - start;
            run.KickSeconds += kicked - start;
        }
        LiberaTestFrame::End(); // not in the times
        auto timings = LiberaSharedEffects::FFrameTimings{};
        if (timed && LiberaSharedEffects::LastFrameTimings(world, timings))
        {
            run.Gather += timings.Gather;
            run.Advance += timings.Advance;
            run.Complete += timings.Complete;
            run.Parallel += timings.World.lastParallelSeconds;
            run.Big += timings.World.lastBigSeconds;
            run.Owner += timings.World.lastOwnerSeconds;
            run.ParallelEffects = timings.World.lastParallelEffects;
            run.BigEffects = timings.World.lastBigEffects;
            run.OwnerEffects = timings.World.lastOwnerEffects;
            for (auto stage = 0; stage < 9; ++stage) run.Stages[stage] += timings.Stages[stage];
            run.Wait += timings.Wait;
        }
    }
    for (auto index = 0; index < components.Num(); ++index)
    {
        auto* effect = components[index];
        run.Ok &= effect->LastResult == ELiberaRuntimeResult::Ok && effect->GetPlay()->LastSimulationBatchSize == components.Num();
        if (!digest) continue;
        auto hash = uint64{1469598103934665603ull};
        auto count = uint32{};
        run.Ok &= effect->GetPlay()->ReadCpuParticleCount(effects[kinds[index]].System, count) == ELiberaRuntimeResult::Ok;
        Mix(hash, &count, sizeof(count));
        TArray<liberafx::CpuParticleSnapshot> snapshots;
        TArray<liberafx::CpuParticleTiming> timings;
        snapshots.SetNumZeroed(static_cast<int32>(count));
        timings.SetNumZeroed(static_cast<int32>(count));
        auto written = SIZE_T{};
        if (count) run.Ok &= effect->GetPlay()->ReadCpuParticleBatch(FGuid{}, 0, effects[kinds[index]].System, 0, snapshots.GetData(),
                                                         timings.GetData(), count, written) == ELiberaRuntimeResult::Ok;
        Mix(hash, snapshots.GetData(), sizeof(liberafx::CpuParticleSnapshot) * written);
        for (SIZE_T particle = 0; particle < written; ++particle)
        {
            Mix(hash, &timings[particle].age, sizeof(double));
            Mix(hash, &timings[particle].life, sizeof(double));
        }
        run.Digests.Add(hash);
    }
    for (auto* effect : components) effect->Stop();
    return run;
}
} // namespace LiberaThreadProviderTest

bool FLiberaThreadProviderTest::RunTest(const FString&)
{
    using namespace LiberaThreadProviderTest;
    FString folder;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), folder))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    }
    TArray<FEffect> effects;
    for (const auto* name : {TEXT("CpuFountain-100"), TEXT("CpuFountain-512"), TEXT("CpuFountain-1000"), TEXT("CpuFountain-10000")})
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read fixture"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, FString(name) + TEXT(".lfxp")))))
            return false;
        auto native = liberafx::SpawnablePackage{};
        if (!TestTrue(TEXT("Load fixture"), liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), native) == liberafx::Result::Ok &&
                                                native.cpuPrograms.size() > 24))
            return false;
        const auto* id = native.cpuPrograms.data() + 8;
        const auto word = [id](int32 at) { return (uint32(id[at]) << 24) | (uint32(id[at + 1]) << 16) | (uint32(id[at + 2]) << 8) | uint32(id[at + 3]); };
        auto effect = FEffect{NewObject<ULiberaSpawnableAsset>(), FGuid(word(0), word(4), word(8), word(12))};
        if (!TestEqual(TEXT("Accept fixture"), effect.Package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        effects.Add(effect);
    }
    auto* additive = MakeMaterial(BLEND_Additive);
    auto* alpha = MakeMaterial(BLEND_Translucent);
    auto* lanes = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Threads.Lanes"));
    if (!TestNotNull(TEXT("libera.Threads.Lanes"), lanes)) return false;
    const auto previous = lanes->GetInt();
    ON_SCOPE_EXIT { lanes->Set(previous, ECVF_SetByCode); };

    TArray<int32> mixed;
    for (auto index = 0; index < 120; ++index)
        mixed.Add(index % 60 == 7 ? 3 : index % 15 == 3 ? 2 : index % 4 == 1 ? 1 : 0);
    auto* prepare = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Threads.PrepareRender"));
    if (!TestNotNull(TEXT("libera.Threads.PrepareRender"), prepare)) return false;
    ON_SCOPE_EXIT
    {
        prepare->Set(1, ECVF_SetByCode);
        LiberaHandoffTimings::GDigestEnabled = false;
    };
    // #256: the render data handed to the GPU sprite chain (a digest over every frame and effect): one thread with the
    // render data read on the game thread (the reference), then prepared on 1, 2 and 8 threads.
    TArray<uint64> renderDigests;
    TArray<uint64> taken;
    TArray<FRun> runs;
    for (const auto count : {0, 1, 2, 8})
    {
        lanes->Set(FMath::Max(count, 1), ECVF_SetByCode);
        prepare->Set(count == 0 ? 0 : 1, ECVF_SetByCode);
        LiberaHandoffTimings::GDigest = 1469598103934665603ull;
        LiberaHandoffTimings::GPreparedTaken = 0;
        LiberaHandoffTimings::GDigestEnabled = true;
        const auto run = Run(*this, effects, mixed, 120, additive, alpha, true);
        LiberaHandoffTimings::GDigestEnabled = false;
        renderDigests.Add(LiberaHandoffTimings::GDigest.load());
        taken.Add(LiberaHandoffTimings::GPreparedTaken.load());
        if (count == 0)
        {
            TestTrue(TEXT("Reference run ran every effect"), run.Ok);
            TestEqual(TEXT("Nothing prepared with libera.Threads.PrepareRender 0"), taken.Last(), uint64{0});
            continue;
        }
        runs.Add(run);
        if (!TestTrue(FString::Printf(TEXT("%d thread(s) ran every effect"), count), runs.Last().Ok)) return false;
        AddInfo(FString::Printf(TEXT("120 mixed effects on %d thread(s): %.3f ms per frame advancing (120 frames from the start)"),
                                count, runs.Last().AdvanceSeconds * 1000 / 120));
    }
    for (auto index = 1; index < renderDigests.Num(); ++index)
    {
        TestTrue(FString::Printf(TEXT("Run %d took prepared render data"), index), taken[index] > 0);
        TestEqual(FString::Printf(TEXT("Run %d: the render data equals the game thread's"), index), renderDigests[index], renderDigests[0]);
    }
    AddInfo(FString::Printf(TEXT("Render data digest %llx; prepared CPU sprite draws taken: %llu, %llu, %llu"), renderDigests[0],
                            taken[1], taken[2], taken[3]));
    // #256: the advance on a task (libera.Threads.AsyncAdvance), completed at the end-of-frame updates: the same
    // particles and the same render data as on the game thread.
    {
        LiberaHandoffTimings::GDigest = 1469598103934665603ull;
        LiberaHandoffTimings::GDigestEnabled = true;
        runs.Add(Run(*this, effects, mixed, 120, additive, alpha, true, 0, true));
        LiberaHandoffTimings::GDigestEnabled = false;
        TestTrue(TEXT("Async advance ran every effect"), runs.Last().Ok);
        TestEqual(TEXT("Async advance: the render data equals the game thread's"), LiberaHandoffTimings::GDigest.load(), renderDigests[0]);
        if (runs.Last().Digests.Num() == mixed.Num())
            for (auto index = 0; index < mixed.Num(); ++index)
                TestEqual(FString::Printf(TEXT("Effect %d: async equals one thread"), index), runs.Last().Digests[index], runs[0].Digests[index]);
    }
    for (auto index = 0; index < mixed.Num(); ++index)
    {
        TestEqual(FString::Printf(TEXT("Effect %d: 2 threads equal one"), index), runs[1].Digests[index], runs[0].Digests[index]);
        TestEqual(FString::Printf(TEXT("Effect %d: 8 threads equal one"), index), runs[2].Digests[index], runs[0].Digests[index]);
    }

    // Timing: 100 Fountain effects (1000 particles each), steady state: a 30-frame run to warm up the process, then a
    // run whose first 180 frames (3 s, the fountain's lifetime) fill the effects and the next 150 are timed.
    TArray<int32> fountains;
    fountains.Init(2, 100);
    for (const auto count : {1, 0})
    {
        lanes->Set(count, ECVF_SetByCode);
        const auto warm = Run(*this, effects, fountains, 30, additive, alpha, false);
        const auto timed = Run(*this, effects, fountains, 150, additive, alpha, false, 180);
        TestTrue(TEXT("Timing run"), warm.Ok && timed.Ok);
        const auto ms = [](double value) { return value * 1000 / 150; };
        AddInfo(FString::Printf(TEXT("Timing: 100 Fountain effects, %s, ms per frame: TickComponent %.3f, post-tick %.3f = ")
                                TEXT("gather %.3f + advance %.3f (parallel %.3f [%d effects], big %.3f [%d], owner %.3f [%d]) + complete %.3f"),
                                count == 1 ? TEXT("one thread") : TEXT("automatic threads"), ms(timed.TickSeconds), ms(timed.AdvanceSeconds),
                                ms(timed.Gather), ms(timed.Advance), ms(timed.Parallel), static_cast<int32>(timed.ParallelEffects),
                                ms(timed.Big), static_cast<int32>(timed.BigEffects), ms(timed.Owner), static_cast<int32>(timed.OwnerEffects),
                                ms(timed.Complete)));
        AddInfo(FString::Printf(TEXT("Timing: complete, ms per frame: events %.3f, statistics %.3f, stage %.3f (sprite read %.3f, pack %.3f, ")
                                TEXT("submit %.3f), issue %.3f, broadcast %.3f, prepare %.3f"), ms(timed.Stages[0]), ms(timed.Stages[1]),
                                ms(timed.Stages[2]), ms(timed.Stages[3]), ms(timed.Stages[4]), ms(timed.Stages[5]), ms(timed.Stages[6]),
                                ms(timed.Stages[7]), ms(timed.Stages[8])));
    }
    // #256 async advance, automatic threads: the post-actor-tick broadcast only gathers and starts the task; the game
    // thread waits at the end-of-frame updates (here right after: no game work in between, so the wait is the advance).
    {
        const auto timed = Run(*this, effects, fountains, 150, additive, alpha, false, 180, true);
        TestTrue(TEXT("Async timing run"), timed.Ok);
        const auto ms = [](double value) { return value * 1000 / 150; };
        AddInfo(FString::Printf(TEXT("Timing: 100 Fountain effects, async, automatic threads, ms per frame: post-tick %.3f (gather and ")
                                TEXT("start), end of frame %.3f = wait %.3f + complete %.3f"), ms(timed.KickSeconds),
                                ms(timed.AdvanceSeconds - timed.KickSeconds), ms(timed.Wait), ms(timed.Complete)));
        AddInfo(FString::Printf(TEXT("Timing: async: advance on the task %.3f; complete: events %.3f, statistics %.3f, stage %.3f (sprite read %.3f, ")
                                TEXT("pack %.3f, submit %.3f), issue %.3f, broadcast %.3f, prepare %.3f"), ms(timed.Advance), ms(timed.Stages[0]),
                                ms(timed.Stages[1]), ms(timed.Stages[2]), ms(timed.Stages[3]), ms(timed.Stages[4]), ms(timed.Stages[5]),
                                ms(timed.Stages[6]), ms(timed.Stages[7]), ms(timed.Stages[8])));
    }
    return !HasAnyErrors();
}

// #394: the shared effect world advances on a worker and asks for one lane more than there are workers. The lanes have to
// run side by side: each waits here until more than half of them are running, which no time of a frame decides. When the
// engine puts two lanes into one task, that many never run at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaThreadLanesTest, "Libera.Runtime.ThreadLanes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLiberaThreadLanesTest::RunTest(const FString&)
{
    const auto workers = FTaskGraphInterface::Get().GetNumWorkerThreads();
    const auto threads = FLiberaTaskScheduler::GetGameThreads();
    if (workers < 4 || !threads.parallel())
    {
        LiberaTestSkip::Skip(*this, TEXT("workers:4"), TEXT("Fewer than four workers: the lanes cannot show that they run side by side."));
        return true;
    }
    struct FLanes
    {
        std::atomic<int32> Running{0};
        std::atomic<bool> LateOne{false};
        std::vector<std::atomic<int32>> Runs;
        int32 Needed = 0;
        double Until = 0;
    };
    const auto run = [this, &threads](const TCHAR* where, int32 count, int32 needed, bool onWorker)
    {
        FLanes lanes; // on this stack: run() returns when all lanes have
        lanes.Runs = std::vector<std::atomic<int32>>(static_cast<std::size_t>(count));
        lanes.Needed = needed;
        lanes.Until = FPlatformTime::Seconds() + 20; // only a failure waits as long
        const auto body = [&lanes, &threads, count]
        {
            liberafx::parallelFor(threads, static_cast<uint32>(count), [](void* context, uint32 index) noexcept
            {
                auto& all = *static_cast<FLanes*>(context);
                ++all.Runs[index];
                ++all.Running;
                while (all.Running < all.Needed && !all.LateOne)
                {
                    if (FPlatformTime::Seconds() > all.Until) all.LateOne = true;
                    FPlatformProcess::YieldThread();
                }
            }, &lanes);
        };
        if (onWorker)
        {
            // Not Wait(): that would run a task that no worker has taken yet here, on the game thread.
            auto onOne = false;
            const auto task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&body, &onOne]
            {
                onOne = LowLevelTasks::FScheduler::Get().IsWorkerThread();
                body();
            });
            while (!task.IsCompleted()) FPlatformProcess::Sleep(0.001f);
            TestTrue(TEXT("The call comes from a worker"), onOne);
        }
        else body();
        TestFalse(FString::Printf(TEXT("%s: %d of %d lanes run at once"), where, needed, count), lanes.LateOne.load());
        auto once = true;
        for (const auto& runs : lanes.Runs) once &= runs == 1;
        TestTrue(FString::Printf(TEXT("%s: every lane runs once"), where), once);
    };
    // Two lanes in a task: (workers + 1) / 2 tasks at most.
    const auto count = workers + 1;
    run(TEXT("From a worker"), count, count / 2 + 2, true);
    run(TEXT("From the game thread"), count, count / 2 + 2, false);
    return !HasAnyErrors();
}
#endif
