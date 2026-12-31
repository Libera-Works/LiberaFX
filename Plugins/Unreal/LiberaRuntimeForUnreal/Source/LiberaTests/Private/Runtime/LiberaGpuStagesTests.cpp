#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaRenderTargets.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

// #336 (docs/design/gpu-small-systems.md): drawn GPU systems share their stages (every Render Graph, then every sort pass, then
// every instance dispatch). One scene of overlapping systems, played once with the stages and once one system after the other,
// must look the same in two cameras, bit for bit: 60 small systems, sorted ones, models, a LOD Fade, large ones that need more
// than one group, an effect that stops and one that starts again. Needs -LiberaDrawOrderFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuStagesTest, "Libera.Runtime.GpuStages.Scene",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuStagesTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU systems need a real RHI."));
    struct FEffect { const TCHAR* File; int32 Children; };
    const auto files = TArray<FEffect>{{TEXT("gpu-children-small.lfxp"), 60}, {TEXT("gpu-children-sorted.lfxp"), 4},
        {TEXT("per-view-gpu-model.lfxp"), 0}, {TEXT("quality-lod-fade-gpu.lfxp"), 0}, {TEXT("gpu-children-sparse.lfxp"), 5}};
    auto packages = TArray<ULiberaSpawnableAsset*>{};
    for (const auto& file : files)
    {
        TArray<uint8> bytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), file.File), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file.File))))
            return false;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        package->AddToRoot();
        packages.Add(package);
        if (!TestEqual(*FString::Printf(TEXT("Accept %s"), file.File), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) break;
    }
    ON_SCOPE_EXIT
    {
        for (auto* package : packages) package->RemoveFromRoot();
        ULiberaGpuEffectRuntime::SetGpuStaged(true);
    };
    if (HasAnyErrors()) return false;

    auto many = uint64(0), few = uint64(0), again = uint64(0); // #388: instance writes kept after the large scene, after a small one, and made while the large one went on
    const auto play = [&](bool staged, TArray<TArray<FFloat16Color>>& pictures, bool calm = false) -> bool
    {
        ULiberaGpuEffectRuntime::SetGpuStaged(staged);
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        auto effects = TArray<ULiberaSpawnableComponent*>{};
        ON_SCOPE_EXIT
        {
            for (auto* effect : effects) effect->Stop();
            FlushRenderingCommands();
            LiberaTestWorld::Destroy(world);
            GEngine->DestroyWorldContext(world);
        };
        auto views = TArray<USceneCaptureComponent2D*>{};
        for (const auto& from : {FVector(-900, 300, 250), FVector(500, -800, 400)})
        {
            auto* actor = world->SpawnActor<ASceneCapture2D>(from, (FVector(0, 0, 80) - from).Rotation());
            auto* view = actor->GetCaptureComponent2D();
            auto* target = NewObject<UTextureRenderTarget2D>(actor);
            target->ClearColor = FLinearColor::Black;
            target->InitCustomFormat(256, 256, PF_FloatRGBA, true);
            target->UpdateResourceImmediate();
            view->TextureTarget = target;
            view->bCaptureEveryFrame = false;
            view->bCaptureOnMovement = false;
            view->ShowFlags.SetTemporalAA(false);
            view->ShowFlags.SetAntiAliasing(false);
            view->ShowFlags.SetEyeAdaptation(false);
            views.Add(view);
        }
        const auto fire = [&](int32 index) -> bool
        {
            // Half of them in one place, so that systems overlap and their draw order shows.
            for (auto child = 0; child < files[index].Children; ++child)
                if (!TestEqual(*FString::Printf(TEXT("Fire %s: %s"), files[index].File, *effects[index]->LastError),
                        effects[index]->SendSignalLocation(TEXT("Child"), FVector(child % 2 * (child % 10) * 40.0, child % 2 * (child / 10) * 40.0, 0)),
                        ELiberaRuntimeResult::Ok))
                    return false;
            return true;
        };
        for (auto index = 0; index < files.Num(); ++index)
        {
            auto* actor = world->SpawnActor<AActor>();
            auto* root = NewObject<USceneComponent>(actor);
            actor->SetRootComponent(root);
            root->RegisterComponent();
            actor->SetActorLocation(FVector(index * 30.0, index * -20.0, 0));
            auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = packages[index];
            effect->MaxActivePerTemplate = 64;
            effect->MemoryBudgetBytesPerTemplate = 256ll * 1024 * 1024;
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            effects.Add(effect);
            if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), files[index].File, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok) ||
                !fire(index))
                return false;
        }
        const auto run = [&](int32 frames)
        {
            for (auto frame = 0; frame < frames; ++frame)
            {
                world->TimeSeconds += 1.0 / 60;
                for (auto* effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
                for (auto* effect : effects) effect->UpdateOwnerPresentation();
                ++GFrameCounter;
                world->SendAllEndOfFrameUpdates();
                for (auto* view : views)
                {
                    view->CaptureScene();
                    // The calm run counts the writes, so there the ones of a view are back before anything takes the next ones. The render
                    // graph that ran them holds them until the engine's delete task, on another thread, is done with it.
                    if (!calm) continue;
                    ENQUEUE_RENDER_COMMAND(LiberaTestWritesBack)([](FRHICommandListImmediate&) { FRDGBuilder::WaitForAsyncDeleteTask(); });
                    FlushRenderingCommands();
                }
                LiberaTestFrame::End();
                if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
                {
                    GShaderCompilingManager->FinishAllCompilation();
                    GShaderCompilingManager->ProcessAsyncResults(false, true);
                }
            }
            for (auto* view : views)
                view->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pictures.AddDefaulted_GetRef());
        };
        run(45);
        effects[0]->Stop(); // 60 systems go while others play
        effects[2]->Stop();
        run(1);
        run(5);
        if (!TestEqual(TEXT("Play again"), effects[0]->Play(), ELiberaRuntimeResult::Ok) || !fire(0)) return false;
        run(1);
        run(45);
        if (!calm) return true;
        const auto before = LiberaGpuReadDispatchCounts();
        many = before.KeptInstanceWorks;
        run(150); // more than liberafx::kLbSpareFrames
        again = LiberaGpuReadDispatchCounts().InstanceWorks - before.InstanceWorks;
        for (auto index = 0; index < effects.Num(); ++index)
            if (index != 3) effects[index]->Stop();
        run(150);
        few = LiberaGpuReadDispatchCounts().KeptInstanceWorks;
        return true;
    };
    // The first run only compiles the materials' shaders.
    TArray<TArray<FFloat16Color>> warm, apart, together;
    if (!play(true, warm)) return false;
    const auto start = LiberaGpuReadDispatchCounts();
    if (!play(false, apart)) return false;
    FlushRenderingCommands();
    const auto middle = LiberaGpuReadDispatchCounts();
    if (!play(true, together)) return false;
    FlushRenderingCommands();
    const auto end = LiberaGpuReadDispatchCounts();
    TestEqual(TEXT("One system after the other: no shared stages"), middle.StageGroups, start.StageGroups);
    const auto groups = end.StageGroups - middle.StageGroups, systems = end.StagedSystems - middle.StagedSystems;
    AddInfo(FString::Printf(TEXT("%llu systems in %llu groups"), systems, groups));
    TestTrue(TEXT("The small systems share their stages"), groups > 0 && systems > groups * 10);
    // #388: the third run has thousands of writes and takes them from the pool. It makes one only when all are pending, so never more than
    // there are at its end; how many that is depends on the threads (the calm run below is exact).
    const auto made = end.InstanceWorks - middle.InstanceWorks;
    AddInfo(FString::Printf(TEXT("%llu instance writes made in all, %llu of them in the last run"), end.InstanceWorks, made));
    TestTrue(TEXT("The writes made in the first run"), start.InstanceWorks > 0);
    TestTrue(TEXT("Instance writes are kept from frame to frame"), made <= end.KeptInstanceWorks);
    TArray<TArray<FFloat16Color>> unused;
    if (!play(true, unused, true)) return false;
    AddInfo(FString::Printf(TEXT("%llu instance writes kept after the large scene, %llu after 150 frames of a small one, %llu made in 150 more frames of the large one"), many, few, again));
    TestEqual(TEXT("A scene that goes on takes the writes it has and makes none"), again, uint64(0));
    TestTrue(TEXT("A small scene gives the writes of a large one back"), few > 0 && few * 2 < many);
    if (!TestEqual(TEXT("Pictures"), together.Num(), apart.Num())) return false;
    for (auto index = 0; index < apart.Num(); ++index)
    {
        if (!TestEqual(*FString::Printf(TEXT("Picture %d: pixels"), index), together[index].Num(), apart[index].Num())) return false;
        auto different = 0, lit = 0;
        for (auto pixel = 0; pixel < apart[index].Num(); ++pixel)
        {
            const auto& a = apart[index][pixel];
            const auto& b = together[index][pixel];
            different += FMemory::Memcmp(&a, &b, sizeof(a)) != 0;
            lit += a.R.GetFloat() + a.G.GetFloat() + a.B.GetFloat() > 0.05f;
        }
        TestEqual(*FString::Printf(TEXT("Picture %d: pixels that differ"), index), different, 0);
        TestTrue(*FString::Printf(TEXT("Picture %d shows the effects (%d pixels)"), index, lit), lit > 100);
    }
    return !HasAnyErrors();
}

// The same for the GPU sprites of one Render Texture slot: the slot's texture. Needs -LiberaRenderTargetFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuStagesSlotTest, "Libera.Runtime.GpuStages.Slot",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuStagesSlotTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderTargetFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRenderTargetFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU systems need a real RHI."));
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read gpu-distortion.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-distortion.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept gpu-distortion.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto effects = TArray<ULiberaSpawnableComponent*>{};
    ON_SCOPE_EXIT
    {
        ULiberaGpuEffectRuntime::SetGpuStaged(true);
        for (auto* effect : effects) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    const auto makeTarget = [](UObject* owner)
    {
        auto* target = NewObject<UTextureRenderTarget2D>(owner);
        target->ClearColor = FLinearColor::Transparent;
        target->InitCustomFormat(256, 256, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        return target;
    };
    const auto from = FVector(-250, 0, 60);
    auto* actor = world->SpawnActor<ASceneCapture2D>(from, FRotator::ZeroRotator);
    auto* view = actor->GetCaptureComponent2D();
    view->TextureTarget = makeTarget(actor);
    view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR; // runs the post-process chain, where the slots are drawn
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    auto* slot = makeTarget(actor);
    auto* targets = ULiberaRenderTargetSubsystem::Find(world);
    if (!TestNotNull(TEXT("Render target subsystem"), targets) ||
        !TestTrue(TEXT("Register the slot texture"), targets->RegisterRenderTarget(TEXT("Distortion"), slot)))
        return false;
    for (auto index = 0; index < 8; ++index)
    {
        auto* owner = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(owner);
        owner->SetRootComponent(root);
        root->RegisterComponent();
        owner->SetActorLocation(FVector(index * 10.0, index * 30.0 - 100, 0));
        auto* effect = NewObject<ULiberaSpawnableComponent>(owner);
        effect->bAutoPlay = false;
        effect->Package = package;
        owner->AddInstanceComponent(effect);
        effect->RegisterComponent();
        effects.Add(effect);
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    }
    for (auto frame = 0; frame < 45; ++frame)
    {
        for (auto* effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        for (auto* effect : effects) effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    }
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    // The same particles each time: the first picture only prepares the materials.
    const auto capture = [&](bool staged)
    {
        ULiberaGpuEffectRuntime::SetGpuStaged(staged);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        view->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FFloat16Color>{};
        slot->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        return pixels;
    };
    capture(true);
    const auto start = LiberaGpuReadDispatchCounts();
    const auto apart = capture(false);
    const auto middle = LiberaGpuReadDispatchCounts();
    const auto together = capture(true);
    const auto end = LiberaGpuReadDispatchCounts();
    TestEqual(TEXT("One system after the other: no shared stages"), middle.StageGroups, start.StageGroups);
    TestEqual(TEXT("The slot's systems share their stages"), end.StageGroups - middle.StageGroups, uint64(1));
    TestEqual(TEXT("Every system of the slot"), end.StagedSystems - middle.StagedSystems, uint64(effects.Num()));
    if (!TestEqual(TEXT("Pixels"), together.Num(), apart.Num())) return false;
    auto different = 0, drawn = 0;
    for (auto pixel = 0; pixel < apart.Num(); ++pixel)
    {
        different += FMemory::Memcmp(&apart[pixel], &together[pixel], sizeof(FFloat16Color)) != 0;
        drawn += FMath::Abs(apart[pixel].R.GetFloat()) + FMath::Abs(apart[pixel].G.GetFloat()) > 1e-4f;
    }
    AddInfo(FString::Printf(TEXT("%d pixels drawn into the slot"), drawn));
    TestEqual(TEXT("Pixels that differ"), different, 0);
    TestTrue(TEXT("The slot shows the effects"), drawn > 100);
    return !HasAnyErrors();
}
#endif
