#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaFluidPool.h"
#include "LiberaGpuFluidPool.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// #123 (docs/design/fluid-prealloc.md): PrewarmFluids allocates a package's fluid grids ahead of time,
// so the first play reuses them (no allocation) and Stop returns them to the pool. Then the cap:
// a play over fluidMemoryMiB is dropped and counted. Samples: FluidSmoke (Fluid 2D, -LiberaFluidSamples)
// and Fluid3DSmoke (Fluid 3D, -LiberaFluid3DSamples), as written by ParticleSamplesTests.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluidPoolPrewarmTest,
    "Libera.Runtime.Spawnable.FluidPoolPrewarm",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluidPoolPrewarmTest::RunTest(const FString&)
{
    auto directory2D = FString{};
    auto directory3D = FString{};
    FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidSamples="), directory2D);
    FParse::Value(FCommandLine::Get(), TEXT("LiberaFluid3DSamples="), directory3D);
    if (directory2D.IsEmpty() && directory3D.IsEmpty())
    {
        return LiberaTestSkip::Skip(*this, TEXT("argument:LiberaFluidSamples+LiberaFluid3DSamples"),
            TEXT("needs -LiberaFluidSamples=<dir> and/or -LiberaFluid3DSamples=<dir>"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid playback requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaFluidPoolWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated fluid pool world"), world)) return false;

    auto runSample = [this, world](const FString& directory, const TCHAR* name)
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(FString::Printf(TEXT("%s sample reads"), name),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return;
        auto asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString::Printf(TEXT("%s package validates"), name), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return;
        auto actor = world->SpawnActor<AActor>();
        auto root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        const auto step = [world, component](float delta)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            FlushRenderingCommands();
        };
        const auto read = []()
        {
            FlushRenderingCommands();
            return ULiberaFluidPoolLibrary::GetFluidPoolStatistics();
        };

        // Prewarm: one grid set per fluid of the package, allocated before any play.
        FlushRenderingCommands();
        LiberaTrimFluidPool();
        const auto start = read();
        const auto requested = ULiberaFluidPoolLibrary::PrewarmFluids(asset, 1);
        TestEqual(FString::Printf(TEXT("%s requests one grid set"), name), requested, 1);
        const auto warmed = read();
        TestEqual(FString::Printf(TEXT("%s prewarm allocates once"), name), warmed.Allocations, start.Allocations + 1);
        TestEqual(FString::Printf(TEXT("%s prewarmed set is idle"), name), warmed.Idle, start.Idle + 1);
        TestEqual(FString::Printf(TEXT("%s prewarm again allocates nothing"), name), ULiberaFluidPoolLibrary::PrewarmFluids(asset, 1), 1);
        TestEqual(FString::Printf(TEXT("%s second prewarm is a no-op"), name), read().Allocations, warmed.Allocations);

        // Play: the fluid takes the idle set; nothing is allocated.
        if (!TestEqual(FString::Printf(TEXT("%s plays"), name), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(component->LastError);
            component->DestroyComponent();
            return;
        }
        for (auto frame = 0; frame < 4; ++frame) step(frame == 0 ? 0.f : 1.f / 30.f);
        const auto playing = read();
        TestTrue(FString::Printf(TEXT("%s keeps running"), name), component->GetGpuInstanceCount() > 0);
        AddInfo(FString::Printf(TEXT("%s: allocations %lld, reuses %lld, live %d, idle %d"), name,
            playing.Allocations, playing.Reuses, playing.Live, playing.Idle));
        TestEqual(FString::Printf(TEXT("%s first play allocates nothing"), name), playing.Allocations, warmed.Allocations);
        TestEqual(FString::Printf(TEXT("%s first play reuses the prewarmed set"), name), playing.Reuses, warmed.Reuses + 1);
        TestEqual(FString::Printf(TEXT("%s grid is live"), name), playing.Live, warmed.Live + 1);

        // Stop returns the set; the next play reuses it again.
        component->Stop();
        const auto stopped = read();
        TestEqual(FString::Printf(TEXT("%s Stop returns the grid"), name), stopped.Live, warmed.Live);
        TestEqual(FString::Printf(TEXT("%s returned grid is idle"), name), stopped.Idle, warmed.Idle);
        TestEqual(FString::Printf(TEXT("%s replays"), name), component->Play(), ELiberaRuntimeResult::Ok);
        for (auto frame = 0; frame < 3; ++frame) step(frame == 0 ? 0.f : 1.f / 30.f);
        TestEqual(FString::Printf(TEXT("%s replay allocates nothing"), name), read().Allocations, warmed.Allocations);
        component->Stop();

        // The cap (fluidMemoryMiB): with no room and no idle set, the play is dropped and counted.
        FlushRenderingCommands(); // Stop returns the grid on the render thread
        LiberaTrimFluidPool();
        LiberaSetFluidPoolCapacity(1); // no profile key: Play keeps the game's capacity
        const auto beforeDrop = read();
        TestEqual(FString::Printf(TEXT("%s plays under a cap"), name), component->Play(), ELiberaRuntimeResult::Ok);
        for (auto frame = 0; frame < 3; ++frame) step(frame == 0 ? 0.f : 1.f / 30.f);
        const auto dropped = read();
        const auto log = [this, name](const TCHAR* phase, const FLiberaFluidPoolStatistics& value)
        {
            AddInfo(FString::Printf(TEXT("%s %s: allocations %lld, reuses %lld, drops %lld, evictions %lld, live %d, idle %d"), name, phase,
                value.Allocations, value.Reuses, value.Drops, value.Evictions, value.Live, value.Idle));
        };
        log(TEXT("before the cap"), beforeDrop);
        log(TEXT("under the cap"), dropped);
        TestEqual(FString::Printf(TEXT("%s over the cap is dropped once"), name), dropped.Drops, beforeDrop.Drops + 1);
        auto counters = TMap<FString, uint64>{};
        auto values = uint32{};
        step(1.f / 30.f); // read() waited for the render thread; the next step tells Core
        TestTrue(FString::Printf(TEXT("%s has statistics"), name), component->ReadStatisticsCounters(counters, values));
        TestEqual(FString::Printf(TEXT("%s: the effect's statistics count the fluid"), name), counters.FindRef(TEXT("fluidDrops")), uint64(1));
        TestEqual(FString::Printf(TEXT("%s dropped fluid allocates nothing"), name), dropped.Allocations, beforeDrop.Allocations);
        component->Stop();
        LiberaSetFluidPoolCapacity(0);
        component->DestroyComponent();
    };

    if (!directory2D.IsEmpty()) runSample(directory2D, TEXT("FluidSmoke"));
    if (!directory3D.IsEmpty()) runSample(directory3D, TEXT("Fluid3DSmoke"));
    LiberaTrimFluidPool();
    LiberaTestWorld::Destroy(world);
    return !HasAnyErrors();
}

#endif
