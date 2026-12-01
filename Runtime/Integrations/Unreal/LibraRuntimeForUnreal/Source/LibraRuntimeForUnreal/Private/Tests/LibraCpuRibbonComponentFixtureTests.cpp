#if WITH_DEV_AUTOMATION_TESTS

#include "LibraEffectComponent.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableAsset.h"
#include "Components/SceneComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "TextureResource.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonComponentFixtureTest,
    "Libra.Runtime.Private.CpuRibbonComponentFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonComponentFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{};
    auto projectPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonProjectAuthority="), projectPath))
    {
        AddWarning(TEXT("SKIPPED: supply isolated, authorized CPU Ribbon package and project authority assets."));
        return true;
    }
    auto* package = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* sourceAuthority = LoadObject<ULibraRibbonProjectAuthority>(nullptr, *projectPath);
    if (!TestNotNull(TEXT("Private imported fixture asset"), package) ||
        !TestNotNull(TEXT("Independent project authority"), sourceAuthority) || !GEngine)
    {
        return false;
    }
    // Mutate only this transient clone, never the supplied project asset.
    auto* project = DuplicateObject<ULibraRibbonProjectAuthority>(sourceAuthority, GetTransientPackage());
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated CPU Ribbon test world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->PrivateRibbonProjectAuthority = project;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("Public Component accepts the imported material package"),
        effect->SetPackage(package), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    const auto start = effect->Play();
#if WITH_EDITOR
    // The global diagnostic opt-in must not change how a material asset is
    // admitted, even when playback is rejected by the cooked-host gate.
    if (!package->IsPrivateRibbonColorPreviewOnly() && start != ELibraRuntimeResult::Ok)
    {
        const auto materialError = effect->LastError;
        effect->bExperimentalCpuRibbonColorPreview = true;
        const auto previewToggleResult = effect->Play();
        TestEqual(TEXT("Preview opt-in does not redirect an authored-material package"), previewToggleResult, start);
        TestEqual(TEXT("Authored-material failure remains unchanged with preview opt-in"), effect->LastError, materialError);
        effect->bExperimentalCpuRibbonColorPreview = false;
    }
#endif
    if ((start == ELibraRuntimeResult::NotReady &&
         effect->LastError.Contains(TEXT("immutable cooked host"))) ||
        (start == ELibraRuntimeResult::UnsupportedBinary &&
         effect->LastError.Contains(TEXT("direct material or independent artifact approval"))))
    {
        TestFalse(TEXT("Blocked playback does not start"), effect->bIsPlaying);
        TestEqual(TEXT("Blocked playback creates no primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
        AddWarning(TEXT("SKIPPED: playback and pixels require direct approval and an immutable cooked host, not an Editor world."));
        return true;
    }
    if (!TestEqual(TEXT("Authorized private Component starts"), start, ELibraRuntimeResult::Ok))
    {
        return false;
    }
    for (auto frame = 0; frame < 4; ++frame)
    {
        FlushRenderingCommands();
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        if (!TestEqual(TEXT("Each real Component frame succeeds"), effect->LastResult, ELibraRuntimeResult::Ok))
        {
            return false;
        }
    }
    TestTrue(TEXT("Simulation clock advances"), effect->TimeSeconds > 0);
    TestEqual(TEXT("Direct pass does not create a Scene primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    TestEqual(TEXT("One private direct draw scope"), effect->GetRenderObjectCount(), 1);
    auto before = TArray<FTransform>{};
    auto bounds = TArray<FBoxSphereBounds>{};
    auto drawIds = TArray<FGuid>{};
    auto scopes = TArray<FGuid>{};
    auto instances = TArray<int64>{};
    effect->GetDrawSnapshots(before, bounds, drawIds, scopes, instances);
    root->SetWorldLocation(FVector(37, 19, 11));
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    auto after = TArray<FTransform>{};
    effect->GetDrawSnapshots(after, bounds, drawIds, scopes, instances);
    if (TestEqual(TEXT("Presentation has one transform before motion"), before.Num(), 1) &&
        TestEqual(TEXT("Presentation has one transform after motion"), after.Num(), 1))
    {
        TestTrue(TEXT("Actor motion reaches the Scene primitive"),
            before[0].GetLocation() != after[0].GetLocation());
    }
    auto* captureActor = static_cast<ASceneCapture2D*>(nullptr);
    auto* target = static_cast<UTextureRenderTarget2D*>(nullptr);
    auto visiblePixels = TArray<FColor>{};
    if (FParse::Param(FCommandLine::Get(), TEXT("LibraCpuRibbonCapture")))
    {
        captureActor = world->SpawnActor<ASceneCapture2D>();
        if (!TestNotNull(TEXT("Isolated Ribbon camera"), captureActor))
        {
            return false;
        }
        target = NewObject<UTextureRenderTarget2D>(captureActor);
        target->InitAutoFormat(256, 256);
        auto* camera = captureActor->GetCaptureComponent2D();
        camera->TextureTarget = target;
        camera->bCaptureEveryFrame = false;
        camera->bCaptureOnMovement = false;
        camera->ShowFlags.SetAtmosphere(false);
        camera->ShowFlags.SetFog(false);
        camera->ShowFlags.SetTemporalAA(false);
        camera->ShowFlags.SetEyeAdaptation(false);
        captureActor->SetActorLocation(FVector(300, -450, 300));
        captureActor->SetActorRotation((-captureActor->GetActorLocation()).Rotation());
        world->SendAllEndOfFrameUpdates();
        camera->CaptureScene();
        FlushRenderingCommands();
        TestTrue(TEXT("Camera reads the live private Ribbon frame"),
            target->GameThread_GetRenderTargetResource()->ReadPixels(visiblePixels));
    }
    effect->Stop();
    TestEqual(TEXT("Stop removes the primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    if (captureActor && target)
    {
        world->SendAllEndOfFrameUpdates();
        captureActor->GetCaptureComponent2D()->CaptureScene();
        FlushRenderingCommands();
        auto stoppedPixels = TArray<FColor>{};
        const auto read = target->GameThread_GetRenderTargetResource()->ReadPixels(stoppedPixels);
        TestTrue(TEXT("Camera reads the stopped negative control"), read);
        auto changed = 0;
        if (read && stoppedPixels.Num() == visiblePixels.Num())
        {
            for (auto index = 0; index < stoppedPixels.Num(); ++index)
            {
                const auto& live = visiblePixels[index];
                const auto& stopped = stoppedPixels[index];
                if (int32(live.R) > int32(stopped.R) + 10 ||
                    int32(live.G) > int32(stopped.G) + 10 ||
                    int32(live.B) > int32(stopped.B) + 10)
                {
                    ++changed;
                }
            }
        }
        TestTrue(TEXT("Visible fixture differs from stopped frame"), changed >= 10);
    }
    TestEqual(TEXT("Restart creates a new private playback"), effect->Play(), ELibraRuntimeResult::Ok);
    project->Materials.Reset();
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Revoked project approval stops playback"), effect->bIsPlaying);
    TestEqual(TEXT("Revoked approval removes the primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonColorPreviewFixtureTest,
    "Libra.Runtime.Private.CpuRibbonPieColorPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonColorPreviewFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{};
    auto projectPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonPreviewFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonProjectAuthority="), projectPath))
    {
        AddWarning(TEXT("SKIPPED: supply isolated preview-only schema-3 CPU Ribbon fixture and project authority."));
        return true;
    }
    auto* original = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* originalProject = LoadObject<ULibraRibbonProjectAuthority>(nullptr, *projectPath);
    if (!TestNotNull(TEXT("Imported fixture"), original) ||
        !TestNotNull(TEXT("Project fixture"), originalProject) || !GEngine)
    {
        return false;
    }
    auto* source = DuplicateObject<ULibraSpawnableAsset>(original, GetTransientPackage());
    if (!TestTrue(TEXT("Fixture is explicitly imported as schema-3 preview-only"), source->IsPrivateRibbonColorPreviewOnly()))
    {
        return false;
    }
    auto* project = DuplicateObject<ULibraRibbonProjectAuthority>(originalProject, GetTransientPackage());
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated PIE-type world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = source;
    effect->PrivateRibbonProjectAuthority = project;
    effect->bExperimentalCpuRibbonColorPreview = true;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!world->GetGameViewport())
    {
        TestEqual(TEXT("Preview refuses an isolated PIE world without a diagnostic viewport"),
            effect->Play(), ELibraRuntimeResult::NotReady);
        TestFalse(TEXT("No unlabelled preview remains active"), effect->bIsPlaying);
        AddWarning(TEXT("SKIPPED: labelled preview, stop and pixels need a real PIE viewport."));
        return !HasAnyErrors();
    }
    if (!TestEqual(TEXT("Explicit diagnostic preview starts"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    FlushRenderingCommands();
    effect->Pause();
    root->SetWorldLocation(FVector(37, 19, 11));
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestEqual(TEXT("Paused preview scope remains active"), effect->GetRenderObjectCount(), 1);
    // This intentionally rejected setter still revokes BEFORE attempting any
    // source mutation. It touches only the transient source clone.
    TestTrue(TEXT("Empty replacement is rejected"),
        source->SetPackageBytes({}) != ELibraRuntimeResult::Ok);
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestEqual(TEXT("Source invalidation stops the preview"), effect->GetRenderObjectCount(), 0);
    TestEqual(TEXT("Explicit restart uses a fresh epoch"), effect->Play(), ELibraRuntimeResult::Ok);
    effect->Stop();
    TestEqual(TEXT("Stop removes preview scope"), effect->GetRenderObjectCount(), 0);
    AddInfo(TEXT("Host/admission mechanics only: no viewport, pixels, actual reimport or GPU-fence proof."));
    return true;
}

#endif
