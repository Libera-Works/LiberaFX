#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
// #274 (docs/design/gpu-children.md): many instances of one Spawnable template that holds a GPU Particle. gpu-children.lfxp
// (-LiberaDrawOrderFixtures=<dir>, `CommentImageSmokeTests --draw-order-fixtures <dir>`) starts one more instance of
// "Child" at the position of every firing of the valued signal "Child" (gpu-children-sparse.lfxp: 16,384 particles a child,
// about 100 alive). 1 / 4 / 16 / 64 children: the render graphs,
// simulation passes and uploads per frame, and the milliseconds per frame (steady state) of the game thread, the render
// thread and the GPU after it, batched (one pass per kernel for the template) and unbatched. The milliseconds count only from
// a run under the measure lock (engine_lock.py). Libera.Runtime.GpuChildren.Batched: the particles of 16 children
// are the same bytes batched and unbatched.
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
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
#include "RenderingThread.h"
#include "ShaderCompiler.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuChildrenTest, "Libera.Runtime.GpuChildren.Timings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuChildrenTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    const auto run = [&](const FString& file, bool batched) -> bool
    {
        ULiberaGpuEffectRuntime::SetGpuBatching(batched);
        ON_SCOPE_EXIT { ULiberaGpuEffectRuntime::SetGpuBatching(true); };
        TArray<uint8> bytes;
        if (!TestTrue(*(TEXT("Read ") + file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, *file))))
            return false;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(*(TEXT("Accept ") + file), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        ULiberaSpawnableComponent* effect = nullptr;
        ON_SCOPE_EXIT
        {
            if (effect) effect->Stop();
            FlushRenderingCommands();
            world->DestroyWorld(false);
            GEngine->DestroyWorldContext(world);
        };
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        effect->MaxActivePerTemplate = 64; // 64 children of one template (the default holds 32)
        effect->MemoryBudgetBytesPerTemplate = 256ll * 1024 * 1024;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;

        struct FTimes { double Game = 0, Render = 0, Gpu = 0; FLiberaGpuDispatchCounts Counts; };
        const auto tick = [&](int32 frames)
        {
            auto times = FTimes{};
            const auto before = LiberaGpuReadDispatchCounts();
            for (auto frame = 0; frame < frames; ++frame)
            {
                world->TimeSeconds += 1.0 / 60;
                const auto start = FPlatformTime::Seconds();
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
                effect->UpdateOwnerPresentation();
                const auto ticked = FPlatformTime::Seconds();
                FlushRenderingCommands();
                const auto recorded = FPlatformTime::Seconds();
                ENQUEUE_RENDER_COMMAND(LiberaGpuChildrenFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
                FlushRenderingCommands();
                const auto done = FPlatformTime::Seconds();
                times.Game += ticked - start;
                times.Render += recorded - ticked;
                times.Gpu += done - recorded;
                LiberaTestFrame::End(); // not in the times
            }
            const auto after = LiberaGpuReadDispatchCounts();
            times.Counts = {after.Graphs - before.Graphs, after.Passes - before.Passes, after.Uploads - before.Uploads};
            times.Game *= 1000.0 / frames;
            times.Render *= 1000.0 / frames;
            times.Gpu *= 1000.0 / frames;
            return times;
        };
        auto children = 0;
        for (const auto count : {1, 4, 16, 64})
        {
            while (children < count)
            {
                // At most 8 new instances a frame (the game's hits arrive over frames, too).
                for (auto burst = 0; burst < 8 && children < count; ++burst, ++children)
                    if (!TestEqual(*FString::Printf(TEXT("Fire child %d: %s"), children, *effect->LastError),
                            effect->FireGameSignalAtLocation(TEXT("Child"), FVector(children % 8 * 200.0, children / 8 * 200.0, 0)),
                            ELiberaRuntimeResult::Ok))
                        return false;
                tick(1);
            }
            tick(5);
            const auto deadline = FPlatformTime::Seconds() + 300;
            while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
            {
                GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
                FPlatformProcess::Sleep(0.01f);
            }
            tick(150); // past the 2 s particle life: the steady state
            constexpr auto Frames = 120;
            const auto times = tick(Frames);
            AddInfo(FString::Printf(TEXT("%s, %s, GPU children %d: per frame %.1f render graphs, %.1f simulation passes, %.1f uploads; ms per frame ")
                TEXT("(quiet-machine numbers only under the measure lock): game %.3f, render thread %.3f, GPU wait %.3f, total %.3f"),
                *file, batched ? TEXT("batched") : TEXT("unbatched"), count, double(times.Counts.Graphs) / Frames, double(times.Counts.Passes) / Frames, double(times.Counts.Uploads) / Frames,
                times.Game, times.Render, times.Gpu, times.Game + times.Render + times.Gpu));
            TestTrue(TEXT("The children simulate on the GPU"), times.Counts.Passes > 0);
        }
        return true;
    };
    for (const auto* file : {TEXT("gpu-children.lfxp"), TEXT("gpu-children-sparse.lfxp")})
        for (const auto batched : {false, true})
            if (!run(file, batched)) return false;
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuChildrenBatchedTest, "Libera.Runtime.GpuChildren.Batched",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuChildrenBatchedTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children.lfxp")))))
        return false;
    // 16 children fired 8 a frame, 90 frames on: every child's particle buffer, sorted (the children differ by position).
    const auto run = [&](bool batched, TArray<TArray<uint8>>& particles, uint64& passes) -> bool
    {
        ULiberaGpuEffectRuntime::SetGpuBatching(batched);
        ON_SCOPE_EXIT { ULiberaGpuEffectRuntime::SetGpuBatching(true); };
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept gpu-children.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        ULiberaSpawnableComponent* effect = nullptr;
        ON_SCOPE_EXIT
        {
            if (effect) effect->Stop();
            FlushRenderingCommands();
            world->DestroyWorld(false);
            GEngine->DestroyWorldContext(world);
        };
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        effect->MaxActivePerTemplate = 64; // 64 children of one template (the default holds 32)
        effect->MemoryBudgetBytesPerTemplate = 256ll * 1024 * 1024;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        const auto tick = [&](int32 frames)
        {
            for (auto frame = 0; frame < frames; ++frame)
            {
                world->TimeSeconds += 1.0 / 60;
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
                effect->UpdateOwnerPresentation();
                LiberaTestFrame::End();
            }
        };
        for (auto child = 0; child < 16;)
        {
            for (auto burst = 0; burst < 8; ++burst, ++child)
                if (!TestEqual(TEXT("Fire Child"), effect->FireGameSignalAtLocation(TEXT("Child"),
                        FVector(child % 8 * 200.0, child / 8 * 200.0, 0)), ELiberaRuntimeResult::Ok))
                    return false;
            tick(1);
        }
        const auto before = LiberaGpuReadDispatchCounts();
        tick(90);
        passes = LiberaGpuReadDispatchCounts().Passes - before.Passes;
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
        particles.Sort([](const TArray<uint8>& a, const TArray<uint8>& b)
        {
            const auto common = FMath::Min(a.Num(), b.Num());
            const auto order = FMemory::Memcmp(a.GetData(), b.GetData(), common);
            return order != 0 ? order < 0 : a.Num() < b.Num();
        });
        return true;
    };
    auto unbatched = TArray<TArray<uint8>>{}, batched = TArray<TArray<uint8>>{};
    auto unbatchedPasses = uint64(0), batchedPasses = uint64(0);
    if (!run(false, unbatched, unbatchedPasses) || !run(true, batched, batchedPasses)) return false;
    AddInfo(FString::Printf(TEXT("16 children, 90 frames: %llu simulation passes unbatched, %llu batched"), unbatchedPasses, batchedPasses));
    TestEqual(TEXT("Children read"), batched.Num(), 16);
    TestEqual(TEXT("Children read unbatched"), unbatched.Num(), 16);
    TestTrue(TEXT("Batching takes fewer passes"), batchedPasses < unbatchedPasses);
    if (batched.Num() == unbatched.Num())
        for (auto index = 0; index < batched.Num(); ++index)
            if (!TestTrue(*FString::Printf(TEXT("Child %d: the same particle bytes batched and unbatched"), index), batched[index] == unbatched[index]))
                break;
    return !HasAnyErrors();
}

// #274: GPU particle buffers go with the effect, not with garbage collection. 8 placed effects of gpu-children.lfxp with 4
// children each: 4 effects stop (the game's Stop, as EndPlay does), then the world is destroyed as a level unload does;
// no garbage collection runs in between. A scene that is not drawn keeps its pending GPU Scene writes, which held the
// stopped systems alive; a destroyed world never stopped its effects.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuChildrenReleaseTest, "Libera.Runtime.GpuChildren.ReleaseOnStop",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuChildrenReleaseTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to run the GPU release test."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-children.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-children.lfxp")))))
        return false;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FlushRenderingCommands();
    const auto before = LiberaGpuReadDispatchCounts().LiveParticleResources;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto destroyed = false;
    ON_SCOPE_EXIT
    {
        if (destroyed) return;
        FlushRenderingCommands();
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    auto effects = TArray<ULiberaSpawnableComponent*>{};
    for (auto index = 0; index < 8; ++index)
    {
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept gpu-children.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        root->SetWorldLocation(FVector(index * 2000.0, 0, 0));
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        effect->MemoryBudgetBytesPerTemplate = 64ll * 1024 * 1024;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        for (auto child = 0; child < 4; ++child)
            if (!TestEqual(TEXT("Fire Child"), effect->FireGameSignalAtLocation(TEXT("Child"),
                    actor->GetActorLocation() + FVector(child * 200.0, 0, 0)), ELiberaRuntimeResult::Ok))
                return false;
        effects.Add(effect);
    }
    for (auto frame = 0; frame < 10; ++frame)
    {
        world->TimeSeconds += 1.0 / 60;
        for (auto* effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        for (auto* effect : effects) effect->UpdateOwnerPresentation();
        LiberaTestFrame::End();
    }
    const auto playing = LiberaGpuReadDispatchCounts().LiveParticleResources;
    TestEqual(TEXT("8 effects x 4 children hold their GPU particle resources while they play"), playing, before + 32);
    for (auto index = 0; index < 4; ++index) effects[index]->Stop();
    FlushRenderingCommands();
    const auto stopped = LiberaGpuReadDispatchCounts().LiveParticleResources;
    destroyed = true;
    world->DestroyWorld(false);
    GEngine->DestroyWorldContext(world);
    FlushRenderingCommands();
    const auto after = LiberaGpuReadDispatchCounts().LiveParticleResources;
    AddInfo(FString::Printf(TEXT("GPU particle resource sets: %llu before, %llu playing, %llu after 4 of 8 effects stop, %llu after the ")
        TEXT("world is destroyed (no garbage collection)"), before, playing, stopped, after));
    TestEqual(TEXT("Stopped effects release their GPU particle resources at once"), stopped, before + 16);
    TestEqual(TEXT("A destroyed world releases its effects' GPU particle resources at once"), after, before);
    return !HasAnyErrors();
}
#endif
