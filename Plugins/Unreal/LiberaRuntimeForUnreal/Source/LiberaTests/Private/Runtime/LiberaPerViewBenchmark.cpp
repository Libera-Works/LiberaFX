#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"

// #285 the cost of evaluating per view: ms per frame (effects update, views render, the GPU finishes) with one view and
// with two, for view-dependent CPU and GPU sprites, a draw that does not depend on the view, and no effect at all (what a
// second view costs by itself). Sections: update = effects on the game thread, capture = the views on the game thread,
// finish = the render thread and the GPU after that, of which gpu = waiting for the GPU. One view must cost what it did before per-view evaluation: run the
// same test on both builds. Reports only; needs a quiet machine (the measure lock) and a real RHI.
//   -LiberaTimings: those times (run-ue-tests.py --timings). Without it every case plays a few frames, once, and nothing is
//   timed; the runs of -LiberaPerViewPackage always have all their frames.
//   -LiberaDrawOrderFixtures=<dir>  -LiberaCpuSpriteParityPackage=<comparison/engine-fountain-sim-1k.lfxp>
//   -LiberaOneView: one view only (a short before/after run)
//   -LiberaStagesApart: one GPU system after the other, without the stages that all of them and all views share (#336); what the second
//   view cost before them (#303). The passes in the output are the graph passes of a frame:
//   "shared" ones have the Render Graphs, sorts or instances of many systems, "lone" ones are all others.
//   -LiberaPerViewPackage=<file> -LiberaPerViewViews=<1|2> -LiberaPerViewRepeats=<n>: 16 effects of that package in place
//   of the cases, and only those runs. #306 (a crash of CpuGlowTrails in two views) is stressed this way, in a
//   new editor each time: Tools/Stress-UnrealReadbacks.py.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPerViewBenchmark, "Libera.Runtime.Benchmark.PerView",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)

bool FLiberaPerViewBenchmark::RunTest(const FString&)
{
    FString directory, fountain;
    if (GUsingNullRHI || !FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuSpriteParityPackage="), fountain))
    {
        AddWarning(TEXT("Needs a real RHI, -LiberaDrawOrderFixtures=<dir> and -LiberaCpuSpriteParityPackage=<file>."));
        return true;
    }
    struct FCase
    {
        const TCHAR* Name;
        FString Path;
        int32 Effects;
    };
    TArray<FCase> cases = {{TEXT("no effect"), fountain, 0},
        {TEXT("gpu-model shared x16"), FPaths::Combine(directory, TEXT("../gpu-model.lfxp")), 16},
        {TEXT("cpu-1k-particles x16"), fountain, 16},
        {TEXT("cpu-1-sprite x64"), FPaths::Combine(directory, TEXT("per-view.lfxp")), 64},
        {TEXT("gpu-particles x16"), FPaths::Combine(directory, TEXT("per-view-gpu.lfxp")), 16}};
    // One view first for every draw: two views leave more primitives and a larger GPU Scene behind, which the next case
    // would pay for. Repeated, so a slow stretch of the machine shows as a spread.
    auto repeats = LiberaTestFrame::FullTimings() ? 2 : 1, onlyViews = FParse::Param(FCommandLine::Get(), TEXT("LiberaOneView")) ? 1 : 0;
    auto onlyPackage = FString{};
    FParse::Value(FCommandLine::Get(), TEXT("LiberaPerViewRepeats="), repeats);
    FParse::Value(FCommandLine::Get(), TEXT("LiberaPerViewViews="), onlyViews);
    FParse::Value(FCommandLine::Get(), TEXT("LiberaPerViewPackage="), onlyPackage);
    const auto fullTimings = LiberaTestFrame::FullTimings() || !onlyPackage.IsEmpty();
    if (!onlyPackage.IsEmpty()) cases = {{TEXT("package x16"), onlyPackage, 16}};
    const auto apart = FParse::Param(FCommandLine::Get(), TEXT("LiberaStagesApart"));
    FLiberaGpuEffectRuntime::SetGpuStaged(!apart);
    ON_SCOPE_EXIT { FLiberaGpuEffectRuntime::SetGpuStaged(true); };
    auto ran = 0;
    auto loneOfOneView = -1.0;
    for (auto viewCount = 1; viewCount <= 2; ++viewCount)
    for (auto repeat = 0; repeat < repeats; ++repeat)
    for (const auto& item : cases)
    {
        if (onlyViews && viewCount != onlyViews) continue;
        ++ran;
        TArray<uint8> bytes;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(*(TEXT("Read ") + item.Path), FFileHelper::LoadFileToArray(bytes, *item.Path)) ||
            !TestEqual(*(TEXT("Accept ") + item.Path), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        {
            auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
                .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
            auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
            if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
            TArray<ULiberaEffectComponent*> effects;
            ON_SCOPE_EXIT
            {
                for (auto* effect : effects) effect->Stop();
                FlushRenderingCommands();
                LiberaTestWorld::Destroy(world);
                GEngine->DestroyWorldContext(world);
            };
            TArray<USceneCaptureComponent2D*> views;
            for (auto index = 0; index < viewCount; ++index)
            {
                const auto offset = FVector(1600, 1200, 300) * (index == 0 ? 1.0 : -1.0);
                auto* view = world->SpawnActor<ASceneCapture2D>(offset, (-offset).Rotation())->GetCaptureComponent2D();
                auto* target = NewObject<UTextureRenderTarget2D>(view->GetOwner());
                target->InitCustomFormat(512, 512, PF_FloatRGBA, true);
                target->UpdateResourceImmediate();
                view->TextureTarget = target;
                view->bCaptureEveryFrame = false;
                view->bCaptureOnMovement = false;
                view->bAlwaysPersistRenderingState = true;
                views.Add(view);
            }
            // A camera-facing ribbon starts with a camera: the first view's.
            auto* lens = NewObject<UCameraComponent>(views[0]->GetOwner());
            lens->SetupAttachment(views[0]);
            lens->RegisterComponent();
            for (auto index = 0; index < item.Effects; ++index)
            {
                auto* actor = world->SpawnActor<AActor>();
                auto* root = NewObject<USceneComponent>(actor);
                actor->SetRootComponent(root);
                root->RegisterComponent();
                actor->SetActorLocation(FVector((index % 8 - 3.5) * 150, (index / 8 - 3.5) * 150, 0));
                auto* effect = NewObject<ULiberaEffectComponent>(actor);
                effect->bAutoPlay = false;
                effect->Package = package;
                effect->EffectCameraOverride = lens;
                actor->AddInstanceComponent(effect);
                effect->RegisterComponent();
                if (!TestEqual(*(TEXT("Play: ") + effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
                effects.Add(effect);
            }
            TArray<double> times, update, capture, finish, gpu;
            auto gpuWait = 0.0;
            auto before = FLiberaGpuDispatchCounts{};
            const auto warmFrames = fullTimings ? 100 : 6, measuredFrames = fullTimings ? 250 : 4;
            for (auto frame = 0; frame < warmFrames + measuredFrames; ++frame)
            {
                if (frame == warmFrames) before = LiberaGpuReadDispatchCounts(); // the frame before has flushed the render thread
                const auto start = FPlatformTime::Seconds();
                ++GFrameCounter;
                for (auto* effect : effects)
                {
                    effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                }
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
                world->SendAllEndOfFrameUpdates();
                const auto updated = FPlatformTime::Seconds();
                for (auto* view : views) view->CaptureScene();
                const auto captured = FPlatformTime::Seconds();
                ENQUEUE_RENDER_COMMAND(LiberaPerViewBenchmark)([&gpuWait](FRHICommandListImmediate& commandList)
                {
                    const auto from = FPlatformTime::Seconds();
                    commandList.SubmitAndBlockUntilGPUIdle();
                    gpuWait = FPlatformTime::Seconds() - from;
                });
                FlushRenderingCommands();
                if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) GShaderCompilingManager->FinishAllCompilation();
                const auto end = FPlatformTime::Seconds();
                LiberaTestFrame::End(); // not in the times
                if (frame < warmFrames) continue;
                times.Add((end - start) * 1000);
                update.Add((updated - start) * 1000);
                capture.Add((captured - updated) * 1000);
                finish.Add((end - captured) * 1000);
                gpu.Add(gpuWait * 1000);
            }
            const auto after = LiberaGpuReadDispatchCounts();
            const auto shared = double(after.StagePasses - before.StagePasses) / measuredFrames;
            const auto lone = double(after.LonePasses - before.LonePasses) / measuredFrames;
            const auto passes = FString::Printf(TEXT("%.1f shared and %.1f lone passes per frame%s"), shared, lone, apart ? TEXT(", stages apart") : TEXT(""));
            // #303: the second view's dispatches stand in shared passes too. One system after the other they would be 32 passes more, or 48 sorted.
            if (!apart && FString(item.Name) == TEXT("gpu-particles x16"))
            {
                if (viewCount == 1) loneOfOneView = lone;
                else if (loneOfOneView >= 0)
                    TestTrue(*FString::Printf(TEXT("%s: a second view adds no pass for each system (%.1f lone passes with one view; now %s)"), item.Name, loneOfOneView, *passes),
                        shared > 0 && lone < loneOfOneView + item.Effects);
            }
            if (!fullTimings)
            {
                AddInfo(FString::Printf(TEXT("PERVIEW %s, %d view(s): plays, not timed; %s"), item.Name, viewCount, *passes));
                continue;
            }
            for (auto* list : {&times, &update, &capture, &finish, &gpu}) list->Sort();
            const auto median = [](const TArray<double>& list) { return list[list.Num() / 2]; };
            AddInfo(FString::Printf(TEXT("PERVIEW %s, %d view(s), #%d: median %.3f ms per frame, p10 %.3f, p90 %.3f; update %.3f, ")
                TEXT("capture %.3f, finish %.3f, gpu %.3f; %s"), item.Name, viewCount, repeat + 1, median(times),
                times[times.Num() / 10], times[times.Num() * 9 / 10], median(update), median(capture), median(finish), median(gpu), *passes));
        }
    }
    return TestTrue(TEXT("The arguments select a run"), ran > 0) && !HasAnyErrors();
}
#endif
