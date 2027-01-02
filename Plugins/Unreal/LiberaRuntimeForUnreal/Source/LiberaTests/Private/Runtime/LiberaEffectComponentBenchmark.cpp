#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformTime.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Stats/ThreadIdleStats.h"
#include "UObject/StrongObjectPtr.h"

// docs/design/unreal-one-component.md: the ms of the game thread and of the render thread in the life of many effects: the very first one after
// loading, many placed and started in one frame, settled, started again in one frame, and the frame in which they go, with the memory before and after. A view
// draws the world after the measured part of each frame: the scene lets go of its updates only then (#553), and a game draws too. It uses the public component only, so the same file runs on a build from before. Reports only; needs a
// quiet machine (the measure lock). -LiberaTimings: the full counts (run-ue-tests.py --timings); without it a few effects, once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEffectComponentBenchmark, "Libera.Runtime.Benchmark.EffectComponents",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)

bool FLiberaEffectComponentBenchmark::RunTest(const FString&)
{
    auto folder = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), folder))
    {
        AddWarning(TEXT("Needs -LiberaThreadFixture=<dir>."));
        return true;
    }
    TArray<uint8> bytes;
    const TStrongObjectPtr<ULiberaSpawnableAsset> package(NewObject<ULiberaSpawnableAsset>()); // the collection after each round must not take it
    if (!TestTrue(TEXT("Read CpuFountain-100.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, TEXT("CpuFountain-100.lfxp")))) ||
        !TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    const auto full = LiberaTestFrame::FullTimings();
    const auto count = full ? 500 : 8, frames = full ? 200 : 4, repeats = full ? 9 : 1;

    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();

    USceneCaptureComponent2D* view = nullptr;
    if (!GUsingNullRHI)
    {
        auto* camera = world->SpawnActor<ASceneCapture2D>(FVector(0, -600, 0), FRotator(0, 90, 0));
        auto* target = NewObject<UTextureRenderTarget2D>(camera);
        target->InitCustomFormat(128, 128, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view = camera->GetCaptureComponent2D();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
    }

    const auto timed = [](TFunctionRef<void()> work)
    {
        const auto start = FPlatformTime::Seconds();
        work();
        return (FPlatformTime::Seconds() - start) * 1000;
    };
    struct FFrame { double Game = 0, Render = 0; };
    const auto frame = [&]
    {
        ++GFrameCounter; // a tick function runs once per engine frame
        static uint32 began = 0, waits = 0; // the render thread's; without its waits, as stat unit counts it
        auto ms = FFrame{};
        ENQUEUE_RENDER_COMMAND(LiberaBenchmarkBegin)([](FRHICommandListImmediate&)
        {
            waits = UE::Stats::FThreadIdleStats::Get().Waits;
            began = FPlatformTime::Cycles();
        });
        ms.Game = timed([&] { world->Tick(LEVELTICK_All, 1.0f / 60); world->SendAllEndOfFrameUpdates(); });
        ENQUEUE_RENDER_COMMAND(LiberaBenchmarkEnd)([busy = &ms.Render](FRHICommandListImmediate&)
        {
            *busy = FPlatformTime::ToMilliseconds(FPlatformTime::Cycles() - began - (UE::Stats::FThreadIdleStats::Get().Waits - waits));
        });
        FlushRenderingCommands();
        if (view) view->CaptureScene(); // not measured
        LiberaTestFrame::End();
        return ms;
    };
    const auto say = [&](const TCHAR* what, TArray<double>& ms)
    {
        ms.Sort();
        AddInfo(FString::Printf(TEXT("%d effects, %s: median %.3f ms, fastest %.3f, slowest %.3f (%d times)"), count, what, ms[ms.Num() / 2], ms[0],
            ms.Last(), ms.Num()));
    };
    struct FPhase
    {
        TArray<double> Game, Render;
        void Add(const FFrame& ms) { Game.Add(ms.Game); Render.Add(ms.Render); }
    };
    const auto sayFrame = [&](const TCHAR* what, FPhase& phase)
    {
        say(*FString::Printf(TEXT("%s, game thread"), what), phase.Game);
        say(*FString::Printf(TEXT("%s, render thread"), what), phase.Render);
    };
    const auto used = [] { return FPlatformMemory::GetStats().UsedPhysical / 1048576.0; };

    auto first = TArray<double>{}, placed = TArray<double>{}, again = TArray<double>{}, ends = TArray<double>{};
    auto firstFrame = FPhase{}, startedFrame = FPhase{}, plays = FPhase{}, restarted = FPhase{}, gone = FPhase{};
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        first.Add(timed([&]
        {
            auto* effect = NewObject<ULiberaEffectComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package.Get();
            effect->RegisterComponent();
            effect->Play();
        }));
        firstFrame.Add(frame());
        actor->Destroy();
        frame();
    }
    auto memoryPlaying = TArray<double>{}, memoryAfter = TArray<double>{};
    for (auto repeat = 0; repeat < repeats; ++repeat)
    {
        const auto before = used();
        auto actors = TArray<AActor*>{};
        for (auto index = 0; index < count; ++index)
        {
            auto* actor = world->SpawnActor<AActor>();
            auto* root = NewObject<USceneComponent>(actor);
            actor->SetRootComponent(root);
            root->RegisterComponent();
            actors.Add(actor);
        }
        auto effects = TArray<ULiberaEffectComponent*>{};
        auto started = 0;
        placed.Add(timed([&]
        {
            for (auto* actor : actors)
            {
                auto* effect = NewObject<ULiberaEffectComponent>(actor);
                effect->bAutoPlay = false;
                effect->Package = package.Get();
                actor->AddInstanceComponent(effect);
                effect->RegisterComponent();
                started += effect->Play() == ELiberaRuntimeResult::Ok;
                effects.Add(effect);
            }
        }));
        TestEqual(TEXT("Every effect starts"), started, count);
        startedFrame.Add(frame());
        for (auto index = 0; index < 20; ++index) frame(); // they have their particles and their primitives
        for (auto index = 0; index < frames / repeats + 1; ++index) plays.Add(frame());
        started = 0;
        again.Add(timed([&] { for (auto* effect : effects) started += effect->Restart() == ELiberaRuntimeResult::Ok; }));
        TestEqual(TEXT("Every effect starts again"), started, count);
        restarted.Add(frame());
        memoryPlaying.Add(used() - before);
        ends.Add(timed([&] { for (auto* actor : actors) actor->Destroy(); }));
        gone.Add(frame());
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        frame();
        memoryAfter.Add(used() - before);
    }
    AddInfo(FString::Printf(TEXT("1 effects, the very first after loading: placed and started %.3f ms, its first frame %.3f ms game thread, %.3f ms render thread (1 times)"),
        first[0], firstFrame.Game[0], firstFrame.Render[0]));
    say(TEXT("placed and started in one frame"), placed);
    sayFrame(TEXT("the first frame after it"), startedFrame);
    sayFrame(TEXT("a frame while they play"), plays);
    say(TEXT("started again in one frame"), again);
    sayFrame(TEXT("the first frame after that"), restarted);
    say(TEXT("destroyed in one frame"), ends);
    sayFrame(TEXT("the first frame without them"), gone);
    memoryPlaying.Sort();
    memoryAfter.Sort();
    AddInfo(FString::Printf(TEXT("%d effects, memory of the process: %+.1f MB while they play, %+.1f MB after they went (medians, %d times)"), count,
        memoryPlaying[memoryPlaying.Num() / 2], memoryAfter[memoryAfter.Num() / 2], memoryAfter.Num()));
    return true;
}
#endif
