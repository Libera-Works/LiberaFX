#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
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

// docs/design/unreal-one-component.md: the game thread's ms for many effects that play, for many that are placed and started in one frame, and for
// many that are started again in one frame. It uses the public component only, so the same file runs on a build from before. Reports only; needs a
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
    auto* package = NewObject<ULiberaSpawnableAsset>();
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

    const auto timed = [](TFunctionRef<void()> work)
    {
        const auto start = FPlatformTime::Seconds();
        work();
        return (FPlatformTime::Seconds() - start) * 1000;
    };
    const auto frame = [&]
    {
        ++GFrameCounter; // a tick function runs once per engine frame
        const auto ms = timed([&] { world->Tick(LEVELTICK_All, 1.0f / 60); });
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        return ms;
    };
    const auto say = [&](const TCHAR* what, TArray<double>& ms)
    {
        ms.Sort();
        AddInfo(FString::Printf(TEXT("%d effects, %s: median %.3f ms, fastest %.3f, slowest %.3f (%d times)"), count, what, ms[ms.Num() / 2], ms[0],
            ms.Last(), ms.Num()));
    };

    auto placed = TArray<double>{}, again = TArray<double>{}, plays = TArray<double>{};
    for (auto repeat = 0; repeat < repeats; ++repeat)
    {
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
                effect->Package = package;
                actor->AddInstanceComponent(effect);
                effect->RegisterComponent();
                started += effect->Play() == ELiberaRuntimeResult::Ok;
                effects.Add(effect);
            }
        }));
        TestEqual(TEXT("Every effect starts"), started, count);
        for (auto index = 0; index < 20; ++index) frame(); // they have their particles and their primitives
        for (auto index = 0; index < frames / repeats + 1; ++index) plays.Add(frame());
        started = 0;
        again.Add(timed([&] { for (auto* effect : effects) started += effect->Restart() == ELiberaRuntimeResult::Ok; }));
        TestEqual(TEXT("Every effect starts again"), started, count);
        frame();
        for (auto* actor : actors) actor->Destroy();
        frame();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    }
    say(TEXT("a frame while they play"), plays);
    say(TEXT("placed and started in one frame"), placed);
    say(TEXT("started again in one frame"), again);
    return true;
}
#endif
