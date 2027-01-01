#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

// #135 visibility skip (docs/design/sort-order.md §4) in Unreal. draw-order.lfxp (-LiberaDrawOrderFixtures=<dir>) has
// two Direct Draw sprites (CPU sprite cards). A scene capture is the only view: looking at the effect the cards build
// every frame; looking away the renderer stops stamping LastRenderTimeOnScreen, so after the 2 grace frames the cards
// are "skipped (not visible)" and the skip count grows; looking back they build again. bSkipUnseenDraws = false builds
// always. Needs a real RHI (nothing is drawn under NullRHI).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaVisibilitySkipTest, "Libera.Runtime.VisibilitySkip",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaVisibilitySkipTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("Visibility skip needs a real RHI: the renderer stamps draws only when it renders."));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read draw-order.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("draw-order.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept draw-order.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };

    const auto origin = FVector(200, 100, 50);
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(origin);
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();

    const auto eye = origin - FVector(800, 0, 0);
    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->InitCustomFormat(64, 64, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 60;
    // The sprites face this camera; the capture is the only view that renders.
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    effect->EffectCameraOverride = camera;
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT { effect->Stop(); };

    // One frame: world time advances (the renderer stamps primitives with it), the effect ticks, the capture renders.
    const auto frame = [&](int32 count)
    {
        for (auto index = 0; index < count; ++index)
        {
            ++GFrameCounter; // a tick function runs once per engine frame
            world->TimeSeconds += 1.0 / 60;
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            view->CaptureScene();
            FlushRenderingCommands();
        }
    };
    struct FCounts { int64 Built = 0, Skipped = 0; int32 Skipping = 0; };
    const auto counts = [&]
    {
        auto value = FCounts{};
        effect->GetPlay()->GetDrawVisibility(value.Built, value.Skipped, value.Skipping);
        return value;
    };
    const auto states = [&]
    {
        TArray<FLiberaNativePrimitiveSortInfo> primitives;
        effect->GetNativePrimitiveSortInfo(primitives);
        auto text = FString{};
        for (const auto& primitive : primitives) text += primitive.Kind + TEXT(":") + primitive.Visibility + TEXT(" ");
        return text;
    };

    // In view: after warm-up the cards build every frame and skip nothing.
    frame(6);
    const auto seen = counts();
    frame(4);
    auto now = counts();
    AddInfo(FString::Printf(TEXT("In view: built %lld, skipped %lld (%s)"), now.Built, now.Skipped, *states()));
    TestTrue(TEXT("In view: the cards build every frame"), now.Built - seen.Built >= 8);
    TestEqual(TEXT("In view: nothing skipped"), now.Skipped, seen.Skipped);
    TestTrue(TEXT("In view: state drawn"), states().Contains(TEXT("drawn")) && !states().Contains(TEXT("skipped")));

    // Out of view (the capture looks away): skips after the grace frames; the simulation keeps running.
    capture->SetActorRotation(FRotator(0, 180, 0));
    frame(8);
    const auto away = counts();
    AddInfo(FString::Printf(TEXT("Out of view: built %lld, skipped %lld, skipping %d (%s)"), away.Built, away.Skipped,
        away.Skipping, *states()));
    TestTrue(TEXT("Out of view: the skip count increases"), away.Skipped - now.Skipped >= 8);
    TestEqual(TEXT("Out of view: both cards skipping"), away.Skipping, 2);
    TestTrue(TEXT("Out of view: state skipped (not visible)"), states().Contains(TEXT("skipped (not visible)")));

    // Back in view: drawn again (the first frame back still shows the last built data).
    capture->SetActorRotation(FRotator::ZeroRotator);
    frame(3);
    auto back = counts();
    AddInfo(FString::Printf(TEXT("Back in view: built %lld, skipped %lld (%s)"), back.Built, back.Skipped, *states()));
    TestEqual(TEXT("Back in view: nothing skipping"), back.Skipping, 0);
    TestTrue(TEXT("Back in view: built again"), back.Built - away.Built >= 4);

    // Debug switch off: always build.
    effect->bSkipUnseenDraws = false;
    capture->SetActorRotation(FRotator(0, 180, 0));
    frame(6);
    const auto forced = counts();
    TestEqual(TEXT("Switch off: nothing skipped out of view"), forced.Skipped, back.Skipped);
    TestTrue(TEXT("Switch off: built every frame"), forced.Built - back.Built >= 12);

    // On again while it plays and nobody looks: it skips again, after the grace frames at the latest.
    effect->bSkipUnseenDraws = true;
    frame(8);
    const auto again = counts();
    TestTrue(*FString::Printf(TEXT("Switch on: skips again (%lld)"), again.Skipped - forced.Skipped), again.Skipped - forced.Skipped >= 8);
    TestEqual(TEXT("Switch on: both cards skipping"), again.Skipping, 2);

    // #487: a CPU ribbon (a Chain that faces the camera, with a Render Graph) builds no strip while no view sees it; what is drawn
    // stays the strip built last. In its second frame back it has the strip of that frame.
    effect->Stop();
    effect->bSkipUnseenDraws = true;
    auto* chain = NewObject<ULiberaSpawnableAsset>();
    if (!TestTrue(TEXT("Read per-view-chain-ribbon.lfxp"), FFileHelper::LoadFileToArray(bytes,
            *FPaths::Combine(directory, TEXT("per-view-chain-ribbon.lfxp")))) ||
        !TestEqual(TEXT("Accept per-view-chain-ribbon.lfxp"), chain->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    effect->Package = chain;
    capture->SetActorRotation(FRotator::ZeroRotator);
    if (!TestEqual(*FString::Printf(TEXT("Play the ribbon: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    const auto strip = [&]
    {
        TArray<float> vertices;
        int64 compute = 0, cpu = 0;
        int32 fallback = 0;
        effect->GetPlay()->GetTopologyRibbons(vertices, compute, cpu, fallback);
        return TPair<int32, int64>(vertices.Num(), cpu);
    };
    frame(20);
    const auto shown = strip();
    TestTrue(*FString::Printf(TEXT("Ribbon in view: drawn (%s)"), *states()), states().Contains(TEXT("ribbon:drawn")) && shown.Key > 0);
    capture->SetActorRotation(FRotator(0, 180, 0));
    frame(6);
    const auto unseen = strip();
    TestTrue(*FString::Printf(TEXT("Ribbon out of view: skipped (%s)"), *states()), states().Contains(TEXT("ribbon:skipped (not visible)")));
    TestEqual(TEXT("Ribbon out of view: no strip is built"), unseen.Key, 0);
    TestEqual(TEXT("Ribbon out of view: its topology goes on"), unseen.Value - shown.Value, int64(6));
    capture->SetActorRotation(FRotator::ZeroRotator);
    frame(2);
    TestTrue(*FString::Printf(TEXT("Ribbon back in view: built again (%s)"), *states()),
        states().Contains(TEXT("ribbon:drawn")) && strip().Key > 0);
    return !HasAnyErrors();
}
#endif
