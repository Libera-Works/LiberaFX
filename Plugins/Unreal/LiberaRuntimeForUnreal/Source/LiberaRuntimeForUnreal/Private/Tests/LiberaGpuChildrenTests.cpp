#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
// #274 (docs/design/gpu-children.md): many instances of one Spawnable template that holds a GPU Particle. gpu-children.lfxp
// (-LiberaDrawOrderFixtures=<dir>, `CommentImageSmokeTests --draw-order-fixtures <dir>`) starts one more instance of
// "Child" at the position of every firing of the valued signal "Child" (gpu-children-sparse.lfxp: 16,384 particles a child,
// about 100 alive). 1 / 4 / 16 / 64 children: the render graphs,
// simulation passes and uploads per frame, batched (one pass per kernel for the template) and unbatched; with -LiberaTimings
// (run-ue-tests.py --timings, measure lock) also the milliseconds per frame (steady state) of the game thread, the render
// thread and the GPU after it. Libera.Runtime.GpuChildren.Batched: the particles of 16 children
// are the same bytes batched and unbatched.
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "HAL/PlatformTime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "Engine/Engine.h"
#include "MaterialDomain.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuChildrenTest, "Libera.Runtime.GpuChildren.Timings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuChildrenTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    // Tools/Benchmarks/measure-gpu-live.py (measure lock only): LIBERAFX_GPU_LIVE_CASES="<absolute package path>=<children>;..." times
    // only these cases (0 children: the package as it plays), rounds of every mode in turn, every second round backwards
    // ("GPU-LIVE|" lines: ms per frame (median), thread groups of the simulation, ms without the last wait for the GPU): the
    // simulation alone, then, with LIBERAFX_GPU_LIVE_DRAWN=1, ("-drawn" after the package's name) with one 512 x 512 view of the
    // effect a frame. LIBERAFX_GPU_LIVE_MODES: spawn = the shipped way (Spawn over its range), full = every slot,
    // apart = the shipped way but one system after the other, without shared stages (#336).
    // A line "GPU-LIVE-THREADS|" has the mean ms of game thread, render thread and wait for the GPU, and per frame the graph
    // passes of the shared stages, their dispatches, groups and systems, the lone passes, and the ms that the GPU worked.
    // LIBERAFX_GPU_LIVE_WARMUP: frames until the population is steady.
    const auto liveCases = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_GPU_LIVE_CASES"));
    const auto run = [&](const FString& file, bool batched, int32 liveChildren = INDEX_NONE) -> bool
    {
        ULiberaGpuEffectRuntime::SetGpuBatching(batched);
        ON_SCOPE_EXIT { ULiberaGpuEffectRuntime::SetGpuBatching(true); };
        const auto timed = liveChildren != INDEX_NONE;
        TArray<uint8> bytes;
        if (!TestTrue(*(TEXT("Read ") + file), FFileHelper::LoadFileToArray(bytes, timed ? *file : *FPaths::Combine(directory, *file))))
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
            LiberaTestWorld::Destroy(world);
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
        // gpu-live-256-100-parameters.lfxp names a material that only the parameter tests make.
        effect->AssetBindings.Add({TEXT("/Game/LiberaTests/M_Parameters"), UMaterial::GetDefaultMaterial(MD_Surface)});
        effect->MaxActivePerTemplate = FMath::Max(64, liveChildren); // 64 children of one template
        effect->MemoryBudgetBytesPerTemplate = FMath::Max(1, liveChildren / 64) * 256ll * 1024 * 1024;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;

        USceneCaptureComponent2D* view = nullptr; // drawn every frame when set
        struct FTimes { double Game = 0, Render = 0, Gpu = 0, GpuBusy = 0; FLiberaGpuDispatchCounts Counts; TArray<double> Total, Cpu; };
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
                if (view)
                {
                    ++GFrameCounter;
                    world->SendAllEndOfFrameUpdates();
                    view->CaptureScene();
                }
                const auto ticked = FPlatformTime::Seconds();
                FlushRenderingCommands();
                const auto recorded = FPlatformTime::Seconds();
                ENQUEUE_RENDER_COMMAND(LiberaGpuChildrenFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
                FlushRenderingCommands();
                const auto done = FPlatformTime::Seconds();
                times.Game += ticked - start;
                times.Render += recorded - ticked;
                times.Gpu += done - recorded;
                times.Total.Add((done - start) * 1000);
                times.Cpu.Add((recorded - start) * 1000);
                LiberaTestFrame::End(); // not in the times
                times.GpuBusy += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)) / frames;
            }
            const auto after = LiberaGpuReadDispatchCounts();
            times.Counts = {after.Graphs - before.Graphs, after.Passes - before.Passes, after.Uploads - before.Uploads};
            times.Total.Sort();
            times.Cpu.Sort();
            times.Game *= 1000.0 / frames;
            times.Render *= 1000.0 / frames;
            times.Gpu *= 1000.0 / frames;
            return times;
        };
        auto children = 0;
        const auto childCounts = timed ? TArray<int32>{liveChildren} : TArray<int32>{1, 4, 16, 64};
        for (const auto count : childCounts)
        {
            while (children < count)
            {
                // At most 8 new instances a frame (the game's hits arrive over frames, too).
                for (auto burst = 0; burst < 8 && children < count; ++burst, ++children)
                    if (!TestEqual(*FString::Printf(TEXT("Fire child %d: %s"), children, *effect->LastError),
                            effect->SendSignalLocation(TEXT("Child"), FVector(children % 8 * 200.0, children / 8 * 200.0, 0)),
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
            const auto fullTimings = timed || LiberaTestFrame::FullTimings();
            tick(!fullTimings ? 4 : FMath::Max(150, timed ? FCString::Atoi(*FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_GPU_LIVE_WARMUP"))) : 0)); // past the 2 s particle life: the steady state
            const auto Frames = fullTimings ? 120 : 4;
            if (timed)
            {
                auto modes = TArray<FString>{};
                FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_GPU_LIVE_MODES")).ParseIntoArray(modes, TEXT(","));
                if (modes.IsEmpty()) modes = {TEXT("full"), TEXT("spawn")};
                const auto withView = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_GPU_LIVE_DRAWN")) == TEXT("1");
                for (const auto drawn : {false, true})
                {
                    if (drawn && !withView) break;
                    if (drawn)
                    {
                        const auto from = FVector(700, 350, 0) + FVector(-1600, -1200, 900);
                        view = world->SpawnActor<ASceneCapture2D>(from, (FVector(700, 350, 0) - from).Rotation())->GetCaptureComponent2D();
                        auto* target = NewObject<UTextureRenderTarget2D>(view->GetOwner());
                        target->InitCustomFormat(512, 512, PF_FloatRGBA, true);
                        target->UpdateResourceImmediate();
                        view->TextureTarget = target;
                        view->bCaptureEveryFrame = false;
                        view->bCaptureOnMovement = false;
                        view->bAlwaysPersistRenderingState = true;
                        tick(5);
                        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) GShaderCompilingManager->FinishAllCompilation();
                        tick(60);
                    }
                    for (auto turnIndex = 0; turnIndex < 5 * modes.Num(); ++turnIndex)
                    {
                        const auto round = turnIndex / modes.Num(), at = turnIndex % modes.Num();
                        const auto& mode = modes[round % 2 == 0 ? at : modes.Num() - 1 - at];
                        ULiberaGpuEffectRuntime::SetGpuLiveOnly(mode != TEXT("full"));
                        ULiberaGpuEffectRuntime::SetGpuStaged(mode != TEXT("apart"));
                        tick(10);
                        const auto countsBefore = LiberaGpuReadDispatchCounts();
                        const auto groupsBefore = countsBefore.SimulationGroups;
                        const auto turn = tick(Frames * 2);
                        const auto groups = LiberaGpuReadDispatchCounts().SimulationGroups - groupsBefore;
                        TestTrue(*(file + TEXT(" simulates on the GPU")), groups > 0);
                        UE_LOG(LogTemp, Display, TEXT("GPU-LIVE|%s%s|%d|%s|%d|%.4f|%.1f|%.4f"), *FPaths::GetBaseFilename(file), drawn ? TEXT("-drawn") : TEXT(""),
                            count, *mode, round, turn.Total[Frames], double(groups) / (Frames * 2), turn.Cpu[Frames]);
                        const auto countsAfter = LiberaGpuReadDispatchCounts();
                        const auto each = [&](uint64 before, uint64 after) { return double(after - before) / (Frames * 2); };
                        UE_LOG(LogTemp, Display, TEXT("GPU-LIVE-THREADS|%s%s|%d|%s|%d|%.4f|%.4f|%.4f|%.2f|%.2f|%.2f|%.2f|%.2f|%.4f"), *FPaths::GetBaseFilename(file),
                            drawn ? TEXT("-drawn") : TEXT(""), count, *mode, round, turn.Game, turn.Render, turn.Gpu,
                            each(countsBefore.StagePasses, countsAfter.StagePasses), each(countsBefore.StageDispatches, countsAfter.StageDispatches),
                            each(countsBefore.StageGroups, countsAfter.StageGroups), each(countsBefore.StagedSystems, countsAfter.StagedSystems),
                            each(countsBefore.LonePasses, countsAfter.LonePasses), turn.GpuBusy);
                    }
                }
                ULiberaGpuEffectRuntime::SetGpuLiveOnly(true);
                ULiberaGpuEffectRuntime::SetGpuStaged(true);
                return true;
            }
            const auto times = tick(Frames);
            const auto milliseconds = !fullTimings ? FString(TEXT("not timed")) : FString::Printf(
                TEXT("ms per frame: game %.3f, render thread %.3f, GPU wait %.3f, total %.3f"), times.Game, times.Render, times.Gpu,
                times.Game + times.Render + times.Gpu);
            AddInfo(FString::Printf(TEXT("%s, %s, GPU children %d: per frame %.1f render graphs, %.1f simulation passes, %.1f uploads; %s"),
                *file, batched ? TEXT("batched") : TEXT("unbatched"), count, double(times.Counts.Graphs) / Frames, double(times.Counts.Passes) / Frames, double(times.Counts.Uploads) / Frames,
                *milliseconds));
            TestTrue(TEXT("The children simulate on the GPU"), times.Counts.Passes > 0);
        }
        return true;
    };
    if (!liveCases.IsEmpty())
    {
        auto cases = TArray<FString>{};
        liveCases.ParseIntoArray(cases, TEXT(";"));
        for (const auto& item : cases)
        {
            FString file, children;
            if (!item.Split(TEXT("="), &file, &children) || !run(file, true, FCString::Atoi(*children))) return false;
        }
        return !HasAnyErrors();
    }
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
    auto playFrames = 90;
    auto groups = uint64(0);
    // 16 children fired 8 a frame, then `playFrames` on: every child's particle buffer, sorted (the children differ by position).
    const auto run = [&](bool batched, TArray<TArray<uint8>>& particles, uint64& passes, bool liveOnly = true) -> bool
    {
        ULiberaGpuEffectRuntime::SetGpuBatching(batched);
        ULiberaGpuEffectRuntime::SetGpuLiveOnly(liveOnly);
        ON_SCOPE_EXIT
        {
            ULiberaGpuEffectRuntime::SetGpuBatching(true);
            ULiberaGpuEffectRuntime::SetGpuLiveOnly(true);
        };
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
            LiberaTestWorld::Destroy(world);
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
        effect->MaxActivePerTemplate = 64; // 64 children of one template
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
                if (!TestEqual(TEXT("Fire Child"), effect->SendSignalLocation(TEXT("Child"),
                        FVector(child % 8 * 200.0, child / 8 * 200.0, 0)), ELiberaRuntimeResult::Ok))
                    return false;
            tick(1);
        }
        const auto before = LiberaGpuReadDispatchCounts();
        tick(playFrames);
        passes = LiberaGpuReadDispatchCounts().Passes - before.Passes;
        groups = LiberaGpuReadDispatchCounts().SimulationGroups - before.SimulationGroups;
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
    // #309 (docs/design/gpu-live-particles.md): Spawn over the spawn ranges only gives the same bytes as over every slot,
    // in fewer thread groups. 130 frames of 4,096 particles, 33 or 34 a frame: one range crosses the end of the ring.
    for (const auto dense : {false, true})
    {
        const auto* file = dense ? TEXT("gpu-children-dense.lfxp") : TEXT("gpu-children.lfxp");
        playFrames = dense ? 130 : 90;
        bytes.Reset();
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file)))) return false;
        for (const auto together : {false, true})
        {
            auto live = TArray<TArray<uint8>>{}, full = TArray<TArray<uint8>>{};
            auto passes = uint64(0);
            if (!run(together, live, passes)) return false;
            const auto liveGroups = groups;
            if (!run(together, full, passes, false)) return false;
            const auto name = FString::Printf(TEXT("%s, %s"), file, together ? TEXT("batched") : TEXT("unbatched"));
            AddInfo(FString::Printf(TEXT("%s, %d frames: %llu thread groups over every slot, %llu over the spawn ranges"), *name, playFrames, groups, liveGroups));
            TestEqual(*(name + TEXT(": children read")), live.Num(), 16);
            TestTrue(*(name + TEXT(": the same particle bytes as over every slot")), live == full);
            TestTrue(*(name + TEXT(": fewer thread groups")), liveGroups > 0 && liveGroups * 10 <= groups * 7);
        }
    }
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
        LiberaTestWorld::Destroy(world);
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
            if (!TestEqual(TEXT("Fire Child"), effect->SendSignalLocation(TEXT("Child"),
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
    world->DestroyWorld(false);   // on purpose: no EndPlay, as LiberaTestWorld::Destroy would send it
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
