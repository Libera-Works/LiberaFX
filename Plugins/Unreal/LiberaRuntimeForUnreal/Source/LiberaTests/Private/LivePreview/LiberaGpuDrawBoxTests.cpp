#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaEditorConnectionStatistics.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Gpu/LiberaGpuDrawBoxes.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// #413 (docs/design/bounds.md, "What the preview measures"): where GPU renderers draw, against their Bounds. The fixtures of
// CommentImageSmokeTests --bounds-fixtures <dir> (-LiberaBoundsFixtures=<dir>): bounds-draw-sprite and bounds-draw-model draw
// every particle at (7, 0, 0) of the effect's world, bounds-draw-inside at its origin, bounds-draw-ribbon is a trail of moving
// particles, bounds-draw-grows a Procedural Model that gets 2 m deep in the first second. The owner is moved
// and turned, so its space (that of the Bounds) differs from the world. A game measures nothing; each box is around the place where
// the particles are, in the space of the Bounds, and the preview's message carries it. Needs a real RHI.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuDrawBoxTest, "Libera.Runtime.GpuDrawBoxes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuDrawBoxTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaBoundsFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaBoundsFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The box of GPU draws needs a real RHI."));
    auto text = FString{};
    auto names = TSharedPtr<FJsonObject>{};
    if (!TestTrue(TEXT("Read bounds-draw.json"), FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, TEXT("bounds-draw.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), names) && names.IsValid()))
        return false;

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

    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();

    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocationAndRotation(FVector(200, 300, 0), FRotator(0, 90, 0));
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->SetupAttachment(root);
    effect->bAutoPlay = false;
    effect->RegisterComponent();

    const auto eye = FVector(-3000, 300, 300);
    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->InitCustomFormat(64, 64, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 60;
    view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR; // runs the post-process chain, where the ribbon is drawn
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    effect->EffectCameraOverride = camera;
    ON_SCOPE_EXIT { effect->Stop(); };

    const auto measured = [&](const TCHAR* name) -> TOptional<liberafx::host::DrawnBoxSeen>
    {
        const auto entry = names->GetObjectField(name);
        if (effect->DrawBoxes)
            for (const auto& box : effect->DrawBoxes->Read())
                if (box.Key.Node.Equals(entry->GetStringField(TEXT("node")), ESearchCase::IgnoreCase) &&
                    box.Key.Renderer == entry->GetStringField(TEXT("renderer")) && !box.Key.bCamera)
                    return box.Seen;
        return {};
    };
    const auto middle = [](const liberafx::host::Box& box)
    {
        return FVector(box.min[0] + box.max[0], box.min[1] + box.max[1], box.min[2] + box.max[2]) / 2;
    };
    const auto size = [](const liberafx::host::Box& box)
    {
        return FVector(box.max[0] - box.min[0], box.max[1] - box.min[1], box.max[2] - box.min[2]);
    };
    // The numbers come a few frames after the picture, more of them on a loaded machine: a first box may be that of a model that still grows.
    const auto arrived = [&](const TCHAR* name)
    {
        const auto box = measured(name);
        return box.IsSet() && (FString(name) != TEXT("grows") || size(box->box).GetMax() > 1.8);
    };
    const auto play = [&](const TCHAR* name, bool measure)
    {
        auto bytes = TArray<uint8>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(effect);
        if (!TestTrue(FString::Printf(TEXT("%s: read"), name), FFileHelper::LoadFileToArray(bytes,
                *FPaths::Combine(directory, FString::Printf(TEXT("bounds-draw-%s.lfxp"), name)))) ||
            !TestEqual(FString::Printf(TEXT("%s: accepted"), name), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        effect->Stop();
        effect->DrawBoxes.Reset();
        if (measure) effect->DrawBoxes = MakeShared<FLiberaGpuDrawBoxLog, ESPMode::ThreadSafe>();
        effect->SetPackage(package);
        if (!TestEqual(FString::Printf(TEXT("%s: plays: %s"), name, *effect->LastError), effect->Restart(), ELiberaRuntimeResult::Ok))
            return false;
        for (auto index = 0; index < 60 || (index < 260 && measure && !arrived(name)); ++index)
        {
            ++GFrameCounter; // a tick function runs once per engine frame
            world->Tick(LEVELTICK_All, 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
            view->CaptureScene();
            FlushRenderingCommands();
        }
        return true;
    };

    if (!play(TEXT("sprite"), false)) return false;
    TestFalse(TEXT("A game measures nothing"), effect->DrawBoxes.IsValid());
    for (const auto* name : {TEXT("sprite"), TEXT("model"), TEXT("grows"), TEXT("inside")})
    {
        if (!play(name, true)) return false;
        const auto box = measured(name);
        if (!TestTrue(FString::Printf(TEXT("%s: measured"), name), box.IsSet())) continue;
        // The effect's axes in Unreal are X right, Y up, Z forward: the owner's Y, Z and X, in metres.
        const auto toBox = [&](const FVector& place)
        {
            const auto local = actor->GetActorTransform().InverseTransformPosition(place) / 100;
            return FVector(local.Y, local.Z, local.X);
        };
        const auto expected = toBox(FVector(0, FString(name) == TEXT("inside") ? 0 : 700, 0));
        const auto place = middle(box->box);
        const auto extent = size(box->box);
        AddInfo(FString::Printf(TEXT("%s: around %s (expected %s), size %s"), name, *place.ToString(), *expected.ToString(), *extent.ToString()));
        TestTrue(FString::Printf(TEXT("%s: drawn where the particles are"), name), place.Equals(expected, 0.01));
        TestTrue(FString::Printf(TEXT("%s: as large as a particle"), name), extent.Size() > 0.01 && extent.Size() < 4);
        if (FString(name) == TEXT("grows")) TestTrue(TEXT("grows: the box is as deep as the model has become"), extent.GetMax() > 1.8); // #574
        TestTrue(FString::Printf(TEXT("%s: and seen from the camera"), name), middle(box->nearCamera).Equals(expected - toBox(eye), 0.01));
    }
    if (!play(TEXT("ribbon"), true)) return false;
    const auto ribbon = measured(TEXT("ribbon"));
    if (TestTrue(TEXT("ribbon: measured"), ribbon.IsSet()))
    {
        const auto extent = size(ribbon->box);
        AddInfo(FString::Printf(TEXT("ribbon: size %s"), *extent.ToString()));
        TestTrue(TEXT("ribbon: a box around the trails"), extent.GetMin() > 0.5 && extent.Size() < 100);
    }

    auto statistics = FLiberaPreviewStatistics{};
    statistics.Read({effect});
    const auto boxes = MakeArrayView(statistics.View.boxes, static_cast<int32>(statistics.View.boxCount));
    // The particles of the ribbon may have a sprite renderer beside it.
    const auto entry = names->GetObjectField(TEXT("ribbon"));
    const auto* found = boxes.FindByPredicate([&](const auto& box) { return entry->GetStringField(TEXT("renderer")) == UTF8_TO_TCHAR(box.renderer); });
    if (!TestNotNull(TEXT("The editor gets the ribbon's box"), found)) return false;
    TestEqual(TEXT("Its node"), FString(UTF8_TO_TCHAR(found->node)).ToLower(), entry->GetStringField(TEXT("node")).ToLower());
    TestTrue(TEXT("Its corners"), found->minimum[0] < found->maximum[0] && found->nearMinimum[0] <= found->nearMaximum[0]);
    return !HasAnyErrors();
}
#endif
