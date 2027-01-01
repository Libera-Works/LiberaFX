#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/Event.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaRenderedFrames.h"
#include "RenderCommandFence.h"
#include "RenderingThread.h"

// #135, #570: what the visibility skip decides while the render thread is behind the game. A game that the graphics card holds back has a
// late render thread: the effects in view then built new data in one frame of eight only. The test holds the render thread back by a
// number of frames on purpose. Needs a real RHI and -LiberaDrawOrderFixtures (draw-order.lfxp: two sprite cards).
namespace LiberaVisibilityLate
{
struct FScene
{
    UWorld* World = nullptr;
    AActor* Actor = nullptr;
    ULiberaEffectComponent* Effect = nullptr;
    TArray<ASceneCapture2D*> Captures;
    const FVector Origin = FVector(200, 100, 50), Eye = Origin - FVector(800, 0, 0);
    double Step = 1.0 / 60;

    // The frames whose views the render thread may not begin yet, the oldest first.
    struct FHeld { FSharedEventRef Release; TUniquePtr<FRenderCommandFence> Done; };
    TArray<FHeld> Held;
    TSharedRef<TAtomic<int32>, ESPMode::ThreadSafe> TimedOut = MakeShared<TAtomic<int32>, ESPMode::ThreadSafe>(0);

    void ReleaseOldest()
    {
        Held[0].Release->Trigger();
        Held[0].Done->Wait();
        Held.RemoveAt(0);
    }

    void ReleaseAll()
    {
        while (!Held.IsEmpty()) ReleaseOldest();
        FlushRenderingCommands();
    }

    // Frames of the game; the render thread is late frames behind. render false: no view is drawn (a minimized window).
    void Frames(int32 count, int32 late, bool render = true)
    {
        for (auto index = 0; index < count; ++index)
        {
            ++GFrameCounter; // a tick function runs once per engine frame
            World->TimeSeconds += Step;
            World->RealTimeSeconds += 1.0 / 60; // goes on in a pause; while it stands still, the renderer ignores its occlusion results
            Effect->TickComponent(static_cast<float>(Step), LEVELTICK_All, &Effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, static_cast<float>(Step));
            World->SendAllEndOfFrameUpdates();
            if (render)
            {
                auto held = FHeld{FSharedEventRef(EEventMode::ManualReset), MakeUnique<FRenderCommandFence>()};
                ENQUEUE_RENDER_COMMAND(LiberaTestHoldBack)([release = held.Release, timedOut = TimedOut](FRHICommandListImmediate&)
                {
                    if (!release->Wait(FTimespan::FromSeconds(20))) ++*timedOut; // never for ever
                });
                for (auto* capture : Captures) capture->GetCaptureComponent2D()->CaptureScene();
                held.Done->BeginFence();
                Held.Add(MoveTemp(held));
            }
            while (Held.Num() > late) ReleaseOldest();
        }
    }

    // Frames of the game in which the effect is not updated (its component does not tick).
    void Rest(int32 count)
    {
        GFrameCounter += count;
        World->TimeSeconds += Step * count;
        World->RealTimeSeconds += count / 60.0;
    }

    struct FCounts { int64 Built = 0, Skipped = 0; int32 Skipping = 0; };
    FCounts Counts() const
    {
        auto value = FCounts{};
        Effect->GetPlay()->GetDrawVisibility(value.Built, value.Skipped, value.Skipping);
        return value;
    }

    ASceneCapture2D* AddCapture()
    {
        auto* capture = World->SpawnActor<ASceneCapture2D>(Eye, FRotator::ZeroRotator);
        auto* view = capture->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(capture);
        target->InitCustomFormat(64, 64, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        view->bAlwaysPersistRenderingState = true; // occlusion needs the frame before
        view->FOVAngle = 60;
        Captures.Add(capture);
        return capture;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaVisibilityLateRenderTest, "Libera.Runtime.VisibilityLateRender",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaVisibilityLateRenderTest::RunTest(const FString&)
{
    // The rule alone.
    {
        auto frames = FLiberaRenderedFrames{};
        frames.Issue(1);
        TestTrue(TEXT("Rule: nothing is known before a frame is finished"), frames.Newest(1, .001) < 0);
        frames.Begin(1);
        frames.Issue(2);
        frames.Begin(2);
        frames.Issue(3);
        frames.Issue(4);
        TestEqual(TEXT("Rule: the render thread draws frame 2, so frame 1 is finished"), frames.Newest(4, .001), 1.0);
        frames.Begin(2);
        TestEqual(TEXT("Rule: a second view of frame 2 finishes nothing"), frames.Newest(4, .001), 1.0);
        TestEqual(TEXT("Rule: a frame without a view is not waited for"), frames.Newest(5, .001), 5.0);
        frames.Begin(.5);
        frames.Issue(6);
        TestTrue(TEXT("Rule: the time of the world began again"), frames.Newest(6, .001) < 0);
    }

    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    if (GUsingNullRHI)
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The renderer stamps draws only when it renders."));
    if (!GIsThreadedRendering)
        return LiberaTestSkip::Skip(*this, TEXT("rhi:threaded"), TEXT("Without a render thread nothing can be late."));
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read draw-order.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("draw-order.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept draw-order.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = LiberaVisibilityLate::FScene{};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), scene.World)) return false;
    auto* world = scene.World;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    scene.Actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(scene.Actor);
    scene.Actor->SetRootComponent(root);
    root->RegisterComponent();
    scene.Actor->SetActorLocation(scene.Origin);
    auto* effect = scene.Effect = NewObject<ULiberaEffectComponent>(scene.Actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    scene.Actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(scene.Eye, FRotator::ZeroRotator);
    effect->EffectCameraOverride = camera;
    auto* capture = scene.AddCapture();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT
    {
        scene.ReleaseAll();
        effect->Stop();
    };
    const auto at = FRotator::ZeroRotator, away = FRotator(0, 180, 0);
    scene.Frames(6, 0);

    for (const auto late : {0, 1, 2, 3})
    {
        const auto name = FString::Printf(TEXT("%d frames late, "), late);
        scene.Frames(4, late);
        auto before = scene.Counts();
        scene.Frames(16, late);
        auto now = scene.Counts();
        TestEqual(*(name + TEXT("in view: nothing is skipped")), now.Skipped, before.Skipped);
        TestEqual(*(name + TEXT("in view: both cards build in every frame")), now.Built - before.Built, int64(32));

        capture->SetActorRotation(away);
        scene.Frames(6 + late, late);
        before = scene.Counts();
        TestEqual(*(name + TEXT("out of view: both cards skip")), before.Skipping, 2);
        scene.Frames(16, late);
        now = scene.Counts();
        TestEqual(*(name + TEXT("out of view: one frame of eight is built, as ever")), now.Built - before.Built, int64(4));
        TestEqual(*(name + TEXT("out of view: the others are not")), now.Skipped - before.Skipped, int64(28));

        // Back: the renderer finds the card in the first frame that it draws; the game hears of it late frames later.
        capture->SetActorRotation(at);
        scene.Frames(1 + late, late);
        before = scene.Counts();
        scene.Frames(8, late);
        now = scene.Counts();
        TestEqual(*(name + TEXT("back in view: nothing is skipped from the first report on")), now.Skipped, before.Skipped);

        // New primitives: the render thread has not come to them yet, which does not mean that no view sees them.
        scene.ReleaseAll();
        effect->Stop();
        if (!TestEqual(*(name + TEXT("play again")), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        before = scene.Counts();
        scene.Frames(16, late);
        now = scene.Counts();
        TestEqual(*(name + TEXT("new in view: nothing is skipped")), now.Skipped, before.Skipped);
        TestTrue(*(name + TEXT("new in view: the cards are built")), now.Built > before.Built);
    }
    scene.ReleaseAll();
    scene.Frames(4, 0);

    // No view at all, as with a minimized window: the cards were in view, and still the skip sets in.
    scene.Frames(6, 0, false);
    TestEqual(TEXT("No view: both cards skip"), scene.Counts().Skipping, 2);
    scene.Frames(4, 0);
    TestEqual(TEXT("The view is back: nothing skips"), scene.Counts().Skipping, 0);

    // An effect that was not updated for a while starts again as a new one: what was known before about its cards is no answer about now.
    for (const auto rest : {5, 40})
    {
        const auto name = FString::Printf(TEXT("After %d frames without an update: "), rest);
        capture->SetActorRotation(away);
        scene.Frames(6, 0);
        TestEqual(*(name + TEXT("both cards skipped before")), scene.Counts().Skipping, 2);
        scene.Rest(rest);
        const auto before = scene.Counts();
        scene.Frames(1, 0);
        TestEqual(*(name + TEXT("nothing is skipped")), scene.Counts().Skipped, before.Skipped);
        TestEqual(*(name + TEXT("both cards are built")), scene.Counts().Built - before.Built, int64(2));
        scene.Frames(4, 0);
        TestEqual(*(name + TEXT("out of view, the skip sets in again")), scene.Counts().Skipping, 2);
    }
    capture->SetActorRotation(at);
    scene.Frames(4, 0);

    // A component that ticks in every third frame: out of view its cards are skipped, and in view they are built.
    capture->SetActorRotation(away);
    const auto thirds = [&](int32 count) { for (auto index = 0; index < count; ++index) { scene.Rest(2); scene.Frames(1, 0); } };
    thirds(8);
    TestEqual(TEXT("Every third frame, out of view: both cards are skipped"), scene.Counts().Skipping, 2);
    capture->SetActorRotation(at);
    thirds(4);
    TestEqual(TEXT("Every third frame, back in view: nothing skips"), scene.Counts().Skipping, 0);
    scene.Frames(4, 0);

    // Two views in one frame, one of them sees the effect.
    auto* second = scene.AddCapture();
    for (auto order = 0; order < 2; ++order)
    {
        capture->SetActorRotation(order ? at : away);
        second->SetActorRotation(order ? away : at);
        scene.Frames(4, 2);
        const auto before = scene.Counts();
        scene.Frames(10, 2);
        TestEqual(*FString::Printf(TEXT("Two views, view %d sees the effect: nothing is skipped"), order ? 1 : 2), scene.Counts().Skipped, before.Skipped);
    }
    capture->SetActorRotation(away);
    scene.Frames(8, 2);
    TestEqual(TEXT("Two views, both look away: both cards skip"), scene.Counts().Skipping, 2);
    capture->SetActorRotation(at);
    second->SetActorRotation(at);
    scene.Frames(6, 2);

    // Slow motion, then a pause (the time of the world stands still).
    auto before = scene.Counts();
    scene.Step = 1.0 / 600;
    scene.Frames(12, 2);
    scene.Step = 0;
    scene.Frames(12, 2);
    scene.Step = 1.0 / 60;
    scene.Frames(6, 2);
    TestEqual(TEXT("Slow motion and pause: nothing is skipped in view"), scene.Counts().Skipped, before.Skipped);

    // Behind a wall: the renderer's occlusion culling leaves the effect out. It tests what it saw last only in some frames, chosen at
    // random (about one of ten, fewer for a large object), so the number of frames until then is not fixed.
    scene.ReleaseAll();
    auto* wall = world->SpawnActor<AActor>();
    auto* mesh = NewObject<UStaticMeshComponent>(wall);
    wall->SetRootComponent(mesh);
    mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    mesh->RegisterComponent();
    wall->SetActorScale3D(FVector(.2, 20, 20));
    wall->SetActorLocation(scene.Eye + FVector(300, 0, 0));
    TestEqual(TEXT("Before the renderer has seen the wall: nothing skips"), scene.Counts().Skipping, 0);
    auto waited = 0;
    for (; waited < 1000 && scene.Counts().Skipping < 2; ++waited) scene.Frames(1, 2);
    AddInfo(FString::Printf(TEXT("Behind a wall: %d cards skip after %d frames"), scene.Counts().Skipping, waited));
    TestEqual(TEXT("Behind a wall: both cards skip"), scene.Counts().Skipping, 2);
    before = scene.Counts();
    scene.Frames(16, 2);
    TestEqual(TEXT("Behind a wall: one frame of eight is built"), scene.Counts().Built - before.Built, int64(4));
    wall->SetActorLocation(scene.Eye - FVector(200, 0, 0));
    scene.Frames(12, 2); // the occlusion results are a few frames old, and the render thread is late
    TestEqual(TEXT("The wall is gone: nothing skips"), scene.Counts().Skipping, 0);
    TestEqual(TEXT("The render thread was never held for too long"), scene.TimedOut->Load(), 0);
    return !HasAnyErrors();
}
#endif
