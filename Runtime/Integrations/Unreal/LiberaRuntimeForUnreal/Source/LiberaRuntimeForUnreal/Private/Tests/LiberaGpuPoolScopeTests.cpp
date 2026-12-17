#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
// #278 (docs/design/gpu-children.md §8.3): the GPU children pool scope, measured before stage 2 is built. Many placed effects
// of one package (gpu-children-small.lfxp: 256 particles a child; gpu-children.lfxp: 4,096) each start 1 / 4 / 16 children:
// - unbatched: every system on its own dispatches;
// - A: one pool per (effect, template, system), today's #274 stage 1;
// - B (prototype): one pool per (package content, template, system) across the effects, one batch scope around every
//   effect's frame (ULiberaGpuEffectRuntime::SetGpuBatchAcrossEffects).
// Libera.Runtime.GpuPoolScope.Timings: render graphs, simulation passes, uploads and ms per frame (measure lock only).
// Libera.Runtime.GpuPoolScope.Equal: 16 effects x 4 children hold the same particle bytes in all three.
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "HAL/PlatformTime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"

namespace
{
enum class ELbPoolMode : uint8 { Unbatched, WithinEffect, AcrossEffects };

const TCHAR* PoolModeName(ELbPoolMode mode)
{
    return mode == ELbPoolMode::Unbatched ? TEXT("unbatched") : mode == ELbPoolMode::WithinEffect ? TEXT("A within effect")
        : TEXT("B across effects");
}

// One isolated game world with `effects` placed effects of one package.
struct FLbPoolScopeScene
{
    UWorld* World = nullptr;
    TArray<ULiberaSpawnableComponent*> Effects;
    TArray<AActor*> Actors;
    ELbPoolMode Mode = ELbPoolMode::WithinEffect;

    bool Create(FAutomationTestBase& test, const TArray<uint8>& bytes, int32 effects, ELbPoolMode mode)
    {
        Mode = mode;
        ULiberaGpuEffectRuntime::SetGpuBatching(mode != ELbPoolMode::Unbatched);
        ULiberaGpuEffectRuntime::SetGpuBatchAcrossEffects(mode == ELbPoolMode::AcrossEffects);
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!test.TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!test.TestNotNull(TEXT("Isolated game world"), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        for (auto index = 0; index < effects; ++index)
        {
            auto* actor = World->SpawnActor<AActor>();
            auto* root = NewObject<USceneComponent>(actor);
            actor->SetRootComponent(root);
            root->RegisterComponent();
            root->SetWorldLocation(FVector(index % 25 * 2000.0, index / 25 * 2000.0, 0));
            auto* camera = NewObject<UCameraComponent>(actor);
            camera->RegisterComponent();
            auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package;
            effect->EffectCameraOverride = camera;
            effect->MemoryBudgetBytesPerTemplate = 64ll * 1024 * 1024; // 16 children of 4,096 particles (the default holds 4 MiB)
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            if (!test.TestEqual(*FString::Printf(TEXT("Play effect %d: %s"), index, *effect->LastError), effect->Play(),
                    ELiberaRuntimeResult::Ok))
                return false;
            Effects.Add(effect);
            Actors.Add(actor);
        }
        return true;
    }
    void Destroy()
    {
        for (auto* effect : Effects) effect->Stop();
        FlushRenderingCommands();
        if (World)
        {
            World->DestroyWorld(false);
            GEngine->DestroyWorldContext(World);
        }
        World = nullptr;
        // The next case starts clean: a destroyed world's effects linger until collected, and their render-thread work
        // made every later case slower (A measured after unbatched looked slower than it is).
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        FlushRenderingCommands();
        Effects.Reset();
        Actors.Reset();
        ULiberaGpuEffectRuntime::SetGpuBatching(true);
        ULiberaGpuEffectRuntime::SetGpuBatchAcrossEffects(false);
    }
    // One frame of every effect; B wraps them in one batch scope (where the shared effect world would put it).
    void Frame()
    {
        World->TimeSeconds += 1.0 / 60;
        const auto across = Mode == ELbPoolMode::AcrossEffects;
        if (across) ULiberaGpuEffectRuntime::BeginGpuBatch();
        for (auto* effect : Effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
        for (auto* effect : Effects) effect->UpdateOwnerPresentation();
        if (across) ULiberaGpuEffectRuntime::EndGpuBatch();
    }
    bool Fire(FAutomationTestBase& test, int32 from, int32 to)
    {
        for (auto child = from; child < to;)
        {
            for (auto burst = 0; burst < 8 && child < to; ++burst, ++child)
                for (auto* effect : Effects)
                    if (!test.TestEqual(*FString::Printf(TEXT("Fire child %d: %s"), child, *effect->LastError),
                            effect->FireGameSignalAtLocation(TEXT("Child"), effect->GetOwner()->GetActorLocation() +
                                FVector(child % 8 * 200.0, child / 8 * 200.0, 0)), ELiberaRuntimeResult::Ok))
                        return false;
            Frame();
            FlushRenderingCommands();
        }
        return true;
    }
};

void WaitForShaders()
{
    const auto deadline = FPlatformTime::Seconds() + 300;
    while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
    {
        GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
        FPlatformProcess::Sleep(0.01f);
    }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeTimingsTest, "Libera.Runtime.GpuPoolScope.Timings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeTimingsTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU pool scope timings."));
        return true;
    }
    struct FCase { const TCHAR* File; int32 Effects; };
    auto cases = TArray<FCase>{{TEXT("gpu-children.lfxp"), 1}, {TEXT("gpu-children.lfxp"), 16}, {TEXT("gpu-children-small.lfxp"), 1},
        {TEXT("gpu-children-small.lfxp"), 16}, {TEXT("gpu-children-small.lfxp"), 100}, {TEXT("gpu-children-small.lfxp"), 500}};
    // A narrower run: -LiberaPoolScopeEffects=1,100,500 (small fixture), -LiberaPoolScopeChildren=1,
    // -LiberaPoolScopeModes=1,0,1,0 (0 unbatched, 1 A, 2 B; repeats in this order).
    auto modes = TArray<ELbPoolMode>{ELbPoolMode::Unbatched, ELbPoolMode::WithinEffect, ELbPoolMode::AcrossEffects};
    auto childCounts = TArray<int32>{1, 4, 16};
    auto option = FString{};
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeEffects="), option, false))
    {
        auto parts = TArray<FString>{};
        option.ParseIntoArray(parts, TEXT(","));
        cases.Reset();
        for (const auto& part : parts) cases.Add({TEXT("gpu-children-small.lfxp"), FCString::Atoi(*part)});
    }
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeChildren="), option))
        childCounts = {FCString::Atoi(*option)};
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaPoolScopeModes="), option, false))
    {
        auto parts = TArray<FString>{};
        option.ParseIntoArray(parts, TEXT(","));
        modes.Reset();
        for (const auto& part : parts) modes.Add(static_cast<ELbPoolMode>(FMath::Clamp(FCString::Atoi(*part), 0, 2)));
    }
    for (const auto& item : cases)
    {
        TArray<uint8> bytes;
        if (!TestTrue(*(FString(TEXT("Read ")) + item.File), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, item.File))))
            return false;
        for (const auto mode : modes)
        {
            auto scene = FLbPoolScopeScene{};
            ON_SCOPE_EXIT { scene.Destroy(); };
            if (!scene.Create(*this, bytes, item.Effects, mode)) return false;
            auto children = 0;
            for (const auto count : childCounts)
            {
                if (!scene.Fire(*this, children, count)) return false;
                children = count;
                WaitForShaders();
                for (auto frame = 0; frame < 130; ++frame) // past the 2 s particle life: the steady state
                {
                    scene.Frame();
                    FlushRenderingCommands();
                }
                constexpr auto Frames = 60;
                auto game = 0.0, render = 0.0, gpu = 0.0;
                const auto before = LiberaGpuReadDispatchCounts();
                for (auto frame = 0; frame < Frames; ++frame)
                {
                    const auto start = FPlatformTime::Seconds();
                    scene.Frame();
                    const auto ticked = FPlatformTime::Seconds();
                    FlushRenderingCommands();
                    const auto recorded = FPlatformTime::Seconds();
                    ENQUEUE_RENDER_COMMAND(LiberaGpuPoolScopeFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
                    FlushRenderingCommands();
                    const auto done = FPlatformTime::Seconds();
                    game += ticked - start;
                    render += recorded - ticked;
                    gpu += done - recorded;
                }
                const auto after = LiberaGpuReadDispatchCounts();
                AddInfo(FString::Printf(TEXT("pool scope: %s, %d effects x %d children, %s: per frame %.1f render graphs, %.1f simulation passes, ")
                    TEXT("%.1f uploads, %.1f pools, %.1f pool slots, %.3f MiB pool storage; ms per frame: game %.3f, render thread %.3f, ")
                    TEXT("GPU wait %.3f, total %.3f"), item.File, item.Effects, count,
                    PoolModeName(mode), double(after.Graphs - before.Graphs) / Frames, double(after.Passes - before.Passes) / Frames,
                    double(after.Uploads - before.Uploads) / Frames, double(after.Pools - before.Pools) / Frames,
                    double(after.PoolSlots - before.PoolSlots) / Frames, double(after.PoolBytes - before.PoolBytes) / Frames / (1024.0 * 1024.0),
                    game * 1000 / Frames, render * 1000 / Frames, gpu * 1000 / Frames, (game + render + gpu) * 1000 / Frames));
                TestTrue(TEXT("The children simulate on the GPU"), after.Passes > before.Passes);
            }
        }
    }
    return !HasAnyErrors();
}

// #274: destroying a world with playing GPU effects releases their GPU particle resources at once, without garbage
// collection (a level unload must not leave the effects' buffers and render work behind until GC runs).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeReleaseTest, "Libera.Runtime.GpuPoolScope.ReleaseOnDestroy",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeReleaseTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU release test."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children-small.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children-small.lfxp")))))
        return false;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FlushRenderingCommands();
    const auto before = LiberaGpuReadDispatchCounts().LiveParticleResources;
    auto scene = FLbPoolScopeScene{};
    if (!scene.Create(*this, bytes, 8, ELbPoolMode::WithinEffect) || !scene.Fire(*this, 0, 4))
    {
        scene.Destroy();
        return false;
    }
    for (auto frame = 0; frame < 10; ++frame)
    {
        scene.Frame();
        FlushRenderingCommands();
    }
    const auto playing = LiberaGpuReadDispatchCounts().LiveParticleResources;
    TestTrue(TEXT("The effects hold GPU particle resources while they play"), playing >= before + 32);
    // Half the effects stop (the game's Stop, as EndPlay does); then the world goes away as a level unload does. No
    // garbage collection in between.
    for (auto index = 0; index < 4; ++index) scene.Effects[index]->Stop();
    FlushRenderingCommands();
    const auto stopped = LiberaGpuReadDispatchCounts().LiveParticleResources;
    {
        auto withState = 0, runtimes = 0;
        for (TObjectIterator<ULiberaGpuEffectRuntime> it; it; ++it)
        {
            if (it->GetWorld() != scene.World) continue;
            ++runtimes;
            withState += it->HasRuntimeState() ? 1 : 0;
        }
        AddInfo(FString::Printf(TEXT("after 4 stops: %d GPU runtimes in the world, %d hold a state"), runtimes, withState));
    }
    scene.Effects.Reset();
    scene.World->DestroyWorld(false);
    GEngine->DestroyWorldContext(scene.World);
    scene.World = nullptr;
    FlushRenderingCommands();
    const auto after = LiberaGpuReadDispatchCounts().LiveParticleResources;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FlushRenderingCommands();
    const auto collected = LiberaGpuReadDispatchCounts().LiveParticleResources;
    AddInfo(FString::Printf(TEXT("GPU particle resource sets: %llu before, %llu playing, %llu after 4 of 8 effects stop, %llu after ")
        TEXT("the world is destroyed (no GC), %llu after GC"), before, playing, stopped, after, collected));
    TestEqual(TEXT("Stopped effects release their GPU particle resources without garbage collection"), stopped, before + (playing - before) / 2);
    TestEqual(TEXT("A destroyed world's GPU particle resources are released without garbage collection"), after, before);
    scene.Destroy();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuPoolScopeEqualTest, "Libera.Runtime.GpuPoolScope.Equal",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuPoolScopeEqualTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU pool scope comparison."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children.lfxp")))))
        return false;
    // 16 effects x 4 children, 90 frames on: every system's particle buffer, sorted (the systems differ by position).
    const auto run = [&](ELbPoolMode mode, TArray<TArray<uint8>>& particles, uint64& passes) -> bool
    {
        auto scene = FLbPoolScopeScene{};
        ON_SCOPE_EXIT { scene.Destroy(); };
        if (!scene.Create(*this, bytes, 16, mode) || !scene.Fire(*this, 0, 4)) return false;
        const auto before = LiberaGpuReadDispatchCounts();
        for (auto frame = 0; frame < 90; ++frame)
        {
            scene.Frame();
            FlushRenderingCommands();
        }
        passes = LiberaGpuReadDispatchCounts().Passes - before.Passes;
        for (auto* actor : scene.Actors)
        {
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && !runtime->IsFluid3D())
                {
                    auto& read = particles.AddDefaulted_GetRef();
                    auto report = FString{};
                    if (!TestTrue(*(TEXT("Read particles: ") + report), runtime->ReadParticlesForTest(runtime->GetParticleCapacity(), read, report)))
                        return false;
                }
        }
        particles.Sort([](const TArray<uint8>& a, const TArray<uint8>& b)
        {
            const auto common = FMath::Min(a.Num(), b.Num());
            const auto order = FMemory::Memcmp(a.GetData(), b.GetData(), common);
            return order != 0 ? order < 0 : a.Num() < b.Num();
        });
        return true;
    };
    TArray<TArray<uint8>> results[3];
    uint64 passes[3] = {};
    const ELbPoolMode modes[] = {ELbPoolMode::Unbatched, ELbPoolMode::WithinEffect, ELbPoolMode::AcrossEffects};
    for (auto index = 0; index < 3; ++index)
        if (!run(modes[index], results[index], passes[index])) return false;
    AddInfo(FString::Printf(TEXT("16 effects x 4 children, 90 frames: %llu simulation passes unbatched, %llu A within effect, %llu B across effects"),
        passes[0], passes[1], passes[2]));
    for (auto index = 0; index < 3; ++index)
        TestEqual(*FString::Printf(TEXT("%s: 64 systems read"), PoolModeName(modes[index])), results[index].Num(), 64);
    TestTrue(TEXT("A takes fewer passes than unbatched"), passes[1] < passes[0]);
    TestTrue(TEXT("B takes fewer passes than A"), passes[2] < passes[1]);
    for (auto mode = 1; mode < 3; ++mode)
        if (results[mode].Num() == results[0].Num())
            for (auto index = 0; index < results[0].Num(); ++index)
                if (!TestTrue(*FString::Printf(TEXT("%s, system %d: the same particle bytes as unbatched"), PoolModeName(modes[mode]), index),
                        results[mode][index] == results[0][index]))
                    break;
    return !HasAnyErrors();
}
#endif
