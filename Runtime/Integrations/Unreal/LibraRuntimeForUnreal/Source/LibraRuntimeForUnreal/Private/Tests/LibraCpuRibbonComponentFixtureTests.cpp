#if WITH_DEV_AUTOMATION_TESTS

#include "LibraCpuRibbonLifecycleProbe.h"
#include "LibraEffectComponent.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraRibbonMaterialAuthority.h"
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
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#if WITH_EDITOR
#include "ProceduralMeshComponent.h"
#endif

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
        effect->bExperimentalCpuRibbonMaterialPreview = true;
        TestEqual(TEXT("Material preview opt-in does not bypass the non-PIE cooked gate"), effect->Play(), start);
        effect->bExperimentalCpuRibbonMaterialPreview = false;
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
#if WITH_EDITORONLY_DATA
    effect->bExperimentalCpuRibbonColorPreview = true;
#endif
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

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonPieMaterialFixtureTest,
    "Libra.Runtime.Private.CpuRibbonPieMaterialFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonPieMaterialFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{};
    auto projectPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonProjectAuthority="), projectPath))
    {
        AddWarning(TEXT("SKIPPED: supply an isolated imported material package and project material mapping."));
        return true;
    }
    auto* package = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* sourceProject = LoadObject<ULibraRibbonProjectAuthority>(nullptr, *projectPath);
    if (!TestNotNull(TEXT("Imported material package"), package) ||
        !TestNotNull(TEXT("Project material mapping"), sourceProject) || !GEngine)
    {
        return false;
    }
    auto* project = DuplicateObject<ULibraRibbonProjectAuthority>(sourceProject, GetTransientPackage());
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated PIE world"), world))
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
    effect->PrivateRibbonProjectAuthority = project;
    effect->bExperimentalCpuRibbonMaterialPreview = true;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("PIE accepts the existing material package"), effect->SetPackage(package), ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("PIE starts the authored-material preview"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        AddError(effect->LastError);
        return false;
    }
    auto meshes = TInlineComponentArray<UProceduralMeshComponent*>(actor);
    if (!TestEqual(TEXT("One internal mesh per effect"), meshes.Num(), 1))
    {
        return false;
    }
    auto* materialAuthority = package->GetPrivateRibbonAuthority();
    if (!TestNotNull(TEXT("Imported material mapping exists"), materialAuthority))
    {
        return false;
    }
    TestTrue(TEXT("The mesh uses the exact imported material, not a fallback"),
        meshes[0]->GetMaterial(0) == materialAuthority->Material.Get());
    TestEqual(TEXT("One UE primitive is reported for the preview"), effect->GetNativeDrawPrimitiveCount(), 1);
    TestEqual(TEXT("Preview mesh has no collision"), meshes[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
    for (auto frame = 0; frame < 4; ++frame)
    {
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        if (!TestEqual(TEXT("PIE frame succeeds"), effect->LastResult, ELibraRuntimeResult::Ok))
        {
            return false;
        }
    }
    effect->bExperimentalCpuRibbonMaterialPreview = false;
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Disabling the preview stops playback"), effect->bIsPlaying);
    meshes.Reset();
    actor->GetComponents(meshes);
    TestEqual(TEXT("Stopping removes the internal mesh"), meshes.Num(), 0);
    effect->bExperimentalCpuRibbonMaterialPreview = true;
    if (TestEqual(TEXT("Preview restarts before deactivation"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        effect->Activate(true);
        effect->Deactivate();
        meshes.Reset();
        actor->GetComponents(meshes);
        TestFalse(TEXT("Deactivation stops the authored-material preview"), effect->bIsPlaying);
        TestEqual(TEXT("Deactivation removes the internal mesh"), meshes.Num(), 0);
        TestEqual(TEXT("Deactivation uses normal successful stop"), effect->LastResult, ELibraRuntimeResult::Ok);
        effect->Deactivate();
        meshes.Reset();
        actor->GetComponents(meshes);
        TestEqual(TEXT("Repeated deactivation does not recreate a mesh"), meshes.Num(), 0);
        effect->Activate(true);
    }
    if (TestEqual(TEXT("Preview can restart after deactivation"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        effect->Pause();
        effect->Deactivate();
        meshes.Reset();
        actor->GetComponents(meshes);
        TestFalse(TEXT("Deactivation stops a paused preview"), effect->bIsPlaying);
        TestEqual(TEXT("Deactivation removes the paused mesh"), meshes.Num(), 0);
        effect->Activate(true);
    }
    if (TestEqual(TEXT("Preview can restart"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        meshes.Reset();
        actor->GetComponents(meshes);
        if (TestEqual(TEXT("Restart creates one mesh"), meshes.Num(), 1))
        {
            meshes[0]->SetMaterial(0, nullptr);
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            TestFalse(TEXT("Replacing the internal material stops preview"), effect->bIsPlaying);
        }
        meshes.Reset();
        actor->GetComponents(meshes);
        TestEqual(TEXT("Material replacement removes the mesh"), meshes.Num(), 0);
    }
    if (TestEqual(TEXT("Preview restarts after material replacement"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        effect->UnregisterComponent();
        meshes.Reset();
        actor->GetComponents(meshes);
        TestFalse(TEXT("Unregister stops preview"), effect->bIsPlaying);
        TestEqual(TEXT("Unregister removes the mesh"), meshes.Num(), 0);
        effect->RegisterComponent();
    }
    if (TestEqual(TEXT("Preview restarts after registering"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        effect->Stop();
        meshes.Reset();
        actor->GetComponents(meshes);
        TestEqual(TEXT("Explicit stop removes the internal mesh"), meshes.Num(), 0);
    }
    auto* standalone = NewObject<ULibraSpawnableComponent>(actor);
    standalone->bAutoPlay = false;
    standalone->Package = package;
    standalone->PrivateRibbonProjectAuthority = project;
    standalone->bExperimentalCpuRibbonMaterialPreview = true;
    actor->AddInstanceComponent(standalone);
    standalone->RegisterComponent();
    if (TestEqual(TEXT("Direct Spawnable preview starts"), standalone->Play(), ELibraRuntimeResult::Ok))
    {
        standalone->Activate(true);
        standalone->Pause();
        standalone->Deactivate();
        meshes.Reset();
        actor->GetComponents(meshes);
        TestFalse(TEXT("Deactivating direct Spawnable stops preview"), standalone->bIsPlaying);
        TestEqual(TEXT("Deactivating direct Spawnable removes its mesh"), meshes.Num(), 0);
        TestEqual(TEXT("Direct Spawnable deactivation reports normal stop"),
            standalone->LastResult, ELibraRuntimeResult::Ok);
    }
    standalone->DestroyComponent();
    if (TestEqual(TEXT("Preview restarts before project mapping revocation"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        project->Materials.Reset();
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestFalse(TEXT("Revoking the project material mapping stops preview"), effect->bIsPlaying);
        meshes.Reset();
        actor->GetComponents(meshes);
        TestEqual(TEXT("Revocation removes the internal mesh"), meshes.Num(), 0);
    }
    return true;
}
#endif

#include "Camera/CameraComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include "LibraCpuSpriteTopologyPackage.h"

// The shared Sprite is bound either by its own slot-0 material path or, for
// the builtin CPU Sprite material, by the blend-specific builtin identity
// whose blend the supplied material must match.
static bool LibraSharedSpriteFixtureIdentity(FAutomationTestBase& test,
    const liberafx::topology::internal::CpuRibbonPackageDescriptor& descriptor,
    const UMaterialInterface& material, FString& identity)
{
    auto customPath = FString{};
    auto error = FString{};
    if (!test.TestTrue(TEXT("Fixture shared Sprite scene is valid"),
            LibraValidateCpuRibbonSharedSpriteScene(descriptor.spriteScene, descriptor.systemId,
                descriptor.spriteRendererId, customPath, error)))
    {
        test.AddError(error);
        return false;
    }
    if (!customPath.IsEmpty())
    {
        identity = customPath;
        return test.TestTrue(TEXT("Custom Sprite material enables instanced static meshes"),
            IsValid(material.GetMaterial()) &&
            material.GetMaterial()->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes));
    }
    // blendMode is the only scene field whose value can be "Additive".
    const auto additive = descriptor.spriteScene.find("\"Additive\"") != std::string::npos;
    identity = additive ? TEXT("builtin:cpu-particle-additive") : TEXT("builtin:cpu-particle-alpha");
    return test.TestEqual(TEXT("Sprite material blend matches the Sprite scene"),
        material.GetBlendMode() == BLEND_Additive, additive);
}

// LFRD schema 16: one Effect Component plays the approved Ribbon and the
// selected Sprite (builtin or slot-0 material) from one Host. A missing, duplicated or
// replaced Sprite material binding must retire both draws together, and only
// an explicit Play with one valid binding may start a new epoch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonSharedSpriteComponentFixtureTest,
    "Libra.Runtime.Private.CpuRibbonSharedSpriteComponentFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::RequiresUser | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonSharedSpriteComponentFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{};
    auto projectPath = FString{};
    auto materialPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonSharedSpriteFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonProjectAuthority="), projectPath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonSpriteMaterial="), materialPath))
    {
        AddWarning(TEXT("SKIPPED: supply an isolated approved schema-16 Ribbon/Sprite asset, project authority and Sprite material."));
        return true;
    }
    auto* package = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* sourceProject = LoadObject<ULibraRibbonProjectAuthority>(nullptr, *projectPath);
    auto* material = LoadObject<UMaterialInterface>(nullptr, *materialPath);
    if (!TestNotNull(TEXT("Shared Ribbon/Sprite fixture asset"), package) ||
        !TestNotNull(TEXT("Project authority"), sourceProject) ||
        !TestNotNull(TEXT("Sprite material"), material) || !GEngine)
    {
        return false;
    }
    auto parsed = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* ribbonMaterial = static_cast<UMaterialInterface*>(nullptr);
    auto error = FString{};
    if (!TestTrue(TEXT("Fixture is an imported private CPU Ribbon"),
            package->LoadPrivateCpuRibbon(parsed, descriptor, ribbonMaterial, error)) ||
        !TestTrue(TEXT("Fixture carries the schema-16 shared Sprite"),
            descriptor.schemaVersion == 16 && descriptor.sharedSprite && !descriptor.spriteScene.empty()))
    {
        AddError(error);
        return false;
    }
    auto binding = FLibraSpawnableAssetBinding{};
    if (!LibraSharedSpriteFixtureIdentity(*this, descriptor, *material, binding.Identity))
    {
        return false;
    }
    binding.Asset = material;
    // The supplied asset is never edited. An asset-level override, or a custom
    // Sprite material whose own object path loads, would make a removed
    // Component binding legitimately resolve, so that case is skipped.
    const auto hasAssetOverride =
        package->FindResourceOverride(binding.Identity, ELibraPackageResourceKind::Material) != nullptr ||
        (binding.Identity.StartsWith(TEXT("/")) &&
         LoadObject<UMaterialInterface>(nullptr, *binding.Identity) != nullptr);
    // The authority is only read. A transient duplicate would lose PKG_Cooked
    // and could never pass the immutable cooked-host gate, so use it directly.
    auto* project = sourceProject;
    // Only a non-cooked or Editor process may stop at the cooked-host gate;
    // in a cooked Game every other start failure is a fixture defect.
    const auto cookedGame = !GIsEditor && FPlatformProperties::RequiresCookedData();
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated shared Ribbon/Sprite world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->PrivateRibbonProjectAuthority = project;
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("Public Component accepts the shared package"), effect->SetPackage(package), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    const auto expectRetired = [&](const TCHAR* label) {
        TestFalse(FString::Printf(TEXT("%s: playback stopped"), label), effect->bIsPlaying);
        TestEqual(FString::Printf(TEXT("%s: Ribbon and Sprite scopes retired"), label),
            effect->GetRenderObjectCount(), 0);
        TestEqual(FString::Printf(TEXT("%s: no Sprite primitive remains"), label),
            effect->GetNativeDrawPrimitiveCount(), 0);
        TestFalse(FString::Printf(TEXT("%s: failure is reported"), label), effect->LastError.IsEmpty());
    };

    effect->AssetBindings.Reset();
    effect->AssetBindings.Add(binding);
    const auto start = effect->Play();
    const auto startError = effect->LastError;
    effect->Stop();
    const auto spriteFailure = TEXT("shared Sprite renderer or material could not be prepared");
    if (start != ELibraRuntimeResult::Ok && startError.Contains(spriteFailure))
    {
        AddError(TEXT("A single valid Sprite material binding was rejected: ") + startError);
        return false;
    }
    // Approval, mapping, material and shader gates precede the cooked-host
    // gate, so a valid fixture reaches exactly that gate outside a cooked
    // Game and starts inside one. Anything else is a fixture defect, not a skip.
    const auto cookedGateMessage = TEXT("immutable cooked host");
    if (cookedGame && start != ELibraRuntimeResult::Ok)
    {
        AddError(TEXT("The approved cooked fixture did not start: ") + startError);
        return false;
    }
    if (!cookedGame && (start == ELibraRuntimeResult::Ok || !startError.Contains(cookedGateMessage)))
    {
        AddError(start == ELibraRuntimeResult::Ok
            ? FString(TEXT("Shared Ribbon/Sprite started outside an immutable cooked Game."))
            : TEXT("Fixture failed before the cooked-host gate: ") + startError);
        return false;
    }
    // Start-time admission. These run in an Editor world too because the
    // Sprite renderer is prepared before Ribbon approval and the cooked gate.
    const auto expectStartRejected = [&](const TCHAR* label) {
        const auto result = effect->Play();
        TestTrue(FString::Printf(TEXT("%s: Play is rejected"), label), result != ELibraRuntimeResult::Ok);
        TestTrue(FString::Printf(TEXT("%s: rejection names the Sprite material"), label),
            effect->LastError.Contains(spriteFailure));
        expectRetired(label);
        effect->Stop();
    };
    effect->AssetBindings.Reset();
    effect->AssetBindings.Add(binding);
    effect->AssetBindings.Add(binding);
    expectStartRejected(TEXT("Duplicate Sprite material binding"));
    effect->AssetBindings.Reset();
    auto emptyBinding = binding;
    emptyBinding.Asset = nullptr;
    effect->AssetBindings.Add(emptyBinding);
    expectStartRejected(TEXT("Empty Sprite material binding"));
    if (!hasAssetOverride)
    {
        effect->AssetBindings.Reset();
        expectStartRejected(TEXT("Missing Sprite material binding"));
    }
    else
    {
        AddWarning(TEXT("SKIPPED missing-binding case: the supplied asset has its own Sprite material override."));
    }
    effect->AssetBindings.Reset();
    effect->AssetBindings.Add(binding);
    if (!cookedGame)
    {
        const auto recovered = effect->Play();
        TestTrue(TEXT("Restored binding reaches the cooked-host gate again"),
            recovered != ELibraRuntimeResult::Ok && effect->LastError.Contains(cookedGateMessage));
        effect->Stop();
        AddWarning(TEXT("SKIPPED live-frame cases: shared Ribbon/Sprite plays only in an approved cooked Game. ") + startError);
        return !HasAnyErrors();
    }

    const auto startLive = [&](const TCHAR* label) {
        effect->AssetBindings.Reset();
        effect->AssetBindings.Add(binding);
        if (!TestEqual(FString::Printf(TEXT("%s: explicit Play starts a new epoch"), label),
                effect->Play(), ELibraRuntimeResult::Ok))
        {
            AddError(effect->LastError);
            return false;
        }
        for (auto frame = 0; frame < 2; ++frame)
        {
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            if (!TestEqual(FString::Printf(TEXT("%s: shared frame succeeds"), label),
                    effect->LastResult, ELibraRuntimeResult::Ok))
            {
                AddError(effect->LastError);
                return false;
            }
        }
        return TestEqual(FString::Printf(TEXT("%s: Ribbon scope plus one Sprite scope"), label),
            effect->GetRenderObjectCount(), 2);
    };
    const auto tickRetired = [&](const TCHAR* label) {
        FlushRenderingCommands();
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        expectRetired(label);
        // No automatic recovery: a later frame stays stopped until Play.
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestEqual(FString::Printf(TEXT("%s: later frame does not resurrect a draw"), label),
            effect->GetRenderObjectCount(), 0);
    };

    if (!startLive(TEXT("Initial live playback")))
    {
        return false;
    }
    effect->AssetBindings.Add(binding);
    tickRetired(TEXT("Duplicate binding while playing"));
    const auto duplicateRestart = effect->Play();
    TestTrue(TEXT("Still-duplicated binding cannot restart"), duplicateRestart != ELibraRuntimeResult::Ok);
    expectRetired(TEXT("Rejected duplicate restart"));
    effect->Stop();

    if (!startLive(TEXT("Recovery after duplicate binding")))
    {
        return false;
    }
    if (!hasAssetOverride)
    {
        effect->AssetBindings.Reset();
        tickRetired(TEXT("Binding removed while playing"));
        TestTrue(TEXT("Missing binding cannot restart"), effect->Play() != ELibraRuntimeResult::Ok);
        expectRetired(TEXT("Rejected missing-binding restart"));
        effect->Stop();
        if (!startLive(TEXT("Recovery after missing binding")))
        {
            return false;
        }
    }
    auto* replacement = UMaterialInstanceDynamic::Create(material, effect);
    if (TestNotNull(TEXT("Distinct replacement material"), replacement))
    {
        effect->AssetBindings[0].Asset = replacement;
        tickRetired(TEXT("Binding replaced while playing"));
        if (!startLive(TEXT("Recovery after replaced binding")))
        {
            return false;
        }
    }

    // Paused scopes are still validated by the public Component tick.
    effect->Pause();
    TestEqual(TEXT("Paused shared scopes remain visible"), effect->GetRenderObjectCount(), 2);
    effect->AssetBindings.Add(binding);
    tickRetired(TEXT("Duplicate binding while paused"));
    if (!startLive(TEXT("Recovery after paused failure")))
    {
        return false;
    }
    // Resume is checked before simulation advances, without a frame tick.
    effect->Pause();
    effect->AssetBindings.Add(binding);
    TestTrue(TEXT("Resume with a duplicated binding is rejected"), effect->Play(false) != ELibraRuntimeResult::Ok);
    expectRetired(TEXT("Rejected paused resume"));
    effect->Stop();
    if (startLive(TEXT("Recovery after rejected resume")))
    {
        effect->Pause();
        TestEqual(TEXT("Unchanged binding resumes the same playback"), effect->Play(false), ELibraRuntimeResult::Ok);
        TestEqual(TEXT("Resumed playback keeps both scopes"), effect->GetRenderObjectCount(), 2);
    }
    effect->Stop();

    // Play publishes frame zero synchronously. Pausing before the first
    // Component tick keeps it; paused camera, transform and visibility
    // changes re-present that frame, and Resume continues the same Host.
    effect->AssetBindings.Reset();
    effect->AssetBindings.Add(binding);
    if (TestEqual(TEXT("Play before the first tick"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        effect->Pause();
        TestFalse(TEXT("Early Pause stops advancing"), effect->bIsPlaying);
        TestEqual(TEXT("Early Pause keeps Ribbon and Sprite"), effect->GetRenderObjectCount(), 2);
        FlushRenderingCommands();
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestEqual(TEXT("Paused validation accepts the unchanged first frame"),
            effect->LastResult, ELibraRuntimeResult::Ok);
        TestEqual(TEXT("Paused validation keeps both scopes"), effect->GetRenderObjectCount(), 2);
        camera->SetRelativeRotation(FRotator(0, 30, 0));
        actor->SetActorLocation(FVector(50, 0, 0));
        actor->SetActorHiddenInGame(true);
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestEqual(TEXT("Paused camera, transform and visibility changes are re-presented"),
            effect->GetRenderObjectCount(), 2);
        actor->SetActorHiddenInGame(false);
        camera->SetRelativeRotation(FRotator(0, -15, 0));
        // Resume re-presents a change made after the last paused tick.
        TestEqual(TEXT("Resume after an early Pause"), effect->Play(false), ELibraRuntimeResult::Ok);
        TestTrue(TEXT("Resume continues playback"), effect->bIsPlaying);
        for (auto frame = 0; frame < 2; ++frame)
        {
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            TestEqual(TEXT("Resumed frame succeeds"), effect->LastResult, ELibraRuntimeResult::Ok);
        }
        TestEqual(TEXT("Resumed early-paused playback keeps both scopes"), effect->GetRenderObjectCount(), 2);
        // Re-presentation does not relax the material contract.
        effect->Pause();
        camera->SetRelativeRotation(FRotator(0, 10, 0));
        effect->AssetBindings.Add(binding);
        tickRetired(TEXT("Duplicate binding with a paused camera change"));
    }
    effect->Stop();
    actor->SetActorLocation(FVector::ZeroVector);
    camera->SetRelativeRotation(FRotator::ZeroRotator);

    // Deactivate disables the public tick that validates the shared scopes,
    // so it retires them; Activate does not restart, an explicit Play does.
    if (startLive(TEXT("Before Deactivate")))
    {
        effect->Deactivate();
        TestFalse(TEXT("Deactivate stops shared playback"), effect->bIsPlaying);
        TestEqual(TEXT("Deactivate retires Ribbon and Sprite"), effect->GetRenderObjectCount(), 0);
        TestEqual(TEXT("Deactivate leaves no Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
        effect->Activate();
        TestFalse(TEXT("Activate does not restart shared playback"), effect->bIsPlaying);
        TestEqual(TEXT("Activate does not resurrect draws"), effect->GetRenderObjectCount(), 0);
        startLive(TEXT("Explicit Play after Activate"));
    }
    effect->Stop();

    // No internal playback may keep a shared Host or draw after teardown.
    const auto leftoverSharedDraws = [&]() {
        auto count = 0;
        TInlineComponentArray<ULibraSpawnableComponent*> playbacks(actor);
        for (auto* playback : playbacks)
        {
            if (playback->IsPrivateCpuRibbonSharedSpriteActive())
            {
                ++count;
            }
            count += playback->GetRenderObjectCount();
        }
        return count;
    };
    const auto findSharedPlayback = [&]() {
        TInlineComponentArray<ULibraSpawnableComponent*> playbacks(actor);
        for (auto* playback : playbacks)
        {
            if (playback->IsPrivateCpuRibbonSharedSpriteActive())
            {
                return playback;
            }
        }
        return static_cast<ULibraSpawnableComponent*>(nullptr);
    };

    // Unregistering removes the public tick that validates the shared scopes,
    // so the playback is destroyed without events; re-registration needs Play.
    if (startLive(TEXT("Before Unregister")))
    {
        effect->UnregisterComponent();
        TestFalse(TEXT("Unregister stops shared playback"), effect->bIsPlaying);
        TestEqual(TEXT("Unregister retires Ribbon and Sprite"), effect->GetRenderObjectCount(), 0);
        TestEqual(TEXT("Unregister leaves no Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
        TestEqual(TEXT("Unregister leaves no internal shared Host"), leftoverSharedDraws(), 0);
        effect->RegisterComponent();
        TestFalse(TEXT("Re-registration does not restart"), effect->bIsPlaying);
        TestEqual(TEXT("Re-registration does not resurrect draws"), effect->GetRenderObjectCount(), 0);
        startLive(TEXT("Explicit Play after re-registration"));
    }
    effect->Stop();

    // The internal playback can be unregistered first when an owner tears its
    // components down in another order; it retires its own shared Host.
    if (startLive(TEXT("Before internal playback Unregister")))
    {
        auto* playback = findSharedPlayback();
        if (TestNotNull(TEXT("Internal shared playback"), playback))
        {
            playback->UnregisterComponent();
            TestFalse(TEXT("Internal Unregister releases the shared Host"),
                playback->IsPrivateCpuRibbonSharedSpriteActive());
            TestEqual(TEXT("Internal Unregister retires Ribbon and Sprite"), effect->GetRenderObjectCount(), 0);
            TestEqual(TEXT("Internal Unregister leaves no Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
            playback->RegisterComponent();
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            TestFalse(TEXT("A later public frame does not resume"), effect->bIsPlaying);
            TestEqual(TEXT("A later public frame does not resurrect draws"), effect->GetRenderObjectCount(), 0);
        }
        effect->Stop();
        startLive(TEXT("Explicit Play after internal Unregister"));
    }
    effect->Stop();

    // Callback-driven lifecycle. A CPU Sprite pull consumer guards Sprite
    // batches during the public tick; it must not make Stop Busy for a Ribbon,
    // whose callbacks run after its frame was published.
    auto* probe = NewObject<ULibraCpuRibbonLifecycleProbe>(GetTransientPackage());
    probe->AddToRoot();
    ON_SCOPE_EXIT { probe->RemoveFromRoot(); };
    probe->Effect = effect;
    const auto expectCallbackRetired = [&](const TCHAR* label, int32 calls) {
        TestEqual(FString::Printf(TEXT("%s: action ran inside the callback"), label), probe->Calls, calls);
        TestEqual(FString::Printf(TEXT("%s: Stop is not Busy"), label),
            probe->ResultInCallback, ELibraRuntimeResult::Ok);
        TestFalse(FString::Printf(TEXT("%s: playback stopped in the callback"), label), probe->bPlayingInCallback);
        TestEqual(FString::Printf(TEXT("%s: scopes retired in the callback"), label), probe->RenderObjectsInCallback, 0);
        TestFalse(FString::Printf(TEXT("%s: playback stays stopped"), label), effect->bIsPlaying);
        TestEqual(FString::Printf(TEXT("%s: Ribbon and Sprite retired"), label), effect->GetRenderObjectCount(), 0);
        TestEqual(FString::Printf(TEXT("%s: no Sprite primitive"), label), effect->GetNativeDrawPrimitiveCount(), 0);
        TestEqual(FString::Printf(TEXT("%s: no internal shared Host"), label), leftoverSharedDraws(), 0);
    };
    if (TestEqual(TEXT("Pull consumer is configured while idle"),
            effect->ConfigurePrivateCpuSpriteEventConsumer(probe), ELibraRuntimeResult::Ok))
    {
        effect->OnEvaluationCompleted.AddDynamic(probe, &ULibraCpuRibbonLifecycleProbe::HandleEvaluation);
        if (startLive(TEXT("Ribbon with a pull consumer")))
        {
            probe->Action = ELibraCpuRibbonLifecycleProbeAction::Deactivate;
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            expectCallbackRetired(TEXT("Deactivate from a frame callback"), 1);
            TestFalse(TEXT("Deactivated Component tick stays disabled"), effect->IsComponentTickEnabled());
            effect->Activate();
            TestFalse(TEXT("Activate after a callback Deactivate does not restart"), effect->bIsPlaying);
        }
        effect->Stop();
        if (startLive(TEXT("Ribbon before a callback Unregister")))
        {
            probe->Action = ELibraCpuRibbonLifecycleProbeAction::Unregister;
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            expectCallbackRetired(TEXT("Unregister from a frame callback"), 2);
            TestFalse(TEXT("Callback Unregister took effect"), effect->IsRegistered());
            effect->RegisterComponent();
            TestEqual(TEXT("Re-registration after a callback Unregister draws nothing"),
                effect->GetRenderObjectCount(), 0);
        }
        effect->OnEvaluationCompleted.RemoveAll(probe);

        // Host events are broadcast from inside the Ribbon event drain.
        effect->OnHostEvent.AddDynamic(probe, &ULibraCpuRibbonLifecycleProbe::HandleHostEvent);
        effect->Stop();
        if (startLive(TEXT("Ribbon before a Host-event Deactivate")))
        {
            const auto callsBefore = probe->Calls;
            probe->Action = ELibraCpuRibbonLifecycleProbeAction::Deactivate;
            for (auto frame = 0; frame < 240 && probe->Calls == callsBefore; ++frame)
            {
                FlushRenderingCommands();
                effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            }
            if (probe->Calls == callsBefore)
            {
                probe->Action = ELibraCpuRibbonLifecycleProbeAction::None;
                AddWarning(TEXT("SKIPPED Host-event Deactivate: the fixture emitted no Host event after Play within 240 frames."));
            }
            else
            {
                expectCallbackRetired(TEXT("Deactivate from a Host event"), callsBefore + 1);
                effect->Activate();
            }
        }
        effect->OnHostEvent.RemoveAll(probe);
        effect->Stop();
        TestEqual(TEXT("Pull consumer is cleared while idle"),
            effect->ConfigurePrivateCpuSpriteEventConsumer(nullptr), ELibraRuntimeResult::Ok);
    }
    effect->Stop();
    TestEqual(TEXT("Stop retires both shared scopes"), effect->GetRenderObjectCount(), 0);
    return !HasAnyErrors();
}

#if WITH_EDITOR
// LFRD schema 16 in PIE: only with the explicit authored-material preview the
// shared Ribbon is the existing procedural mesh and the white Sprite the normal
// Sprite primitive, both from one Host and epoch. Without the preview, PIE
// stays rejected; any mesh, Sprite binding or preview change retires both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonSharedSpritePieFixtureTest,
    "Libra.Runtime.Private.CpuRibbonSharedSpritePieFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonSharedSpritePieFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{};
    auto projectPath = FString{};
    auto materialPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonSharedSpriteFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonProjectAuthority="), projectPath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonSpriteMaterial="), materialPath))
    {
        AddWarning(TEXT("SKIPPED: supply an isolated imported schema-16 Ribbon/Sprite asset, project mapping and Sprite material."));
        return true;
    }
    auto* package = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* project = LoadObject<ULibraRibbonProjectAuthority>(nullptr, *projectPath);
    auto* material = LoadObject<UMaterialInterface>(nullptr, *materialPath);
    if (!TestNotNull(TEXT("Shared Ribbon/Sprite fixture asset"), package) ||
        !TestNotNull(TEXT("Project material mapping"), project) ||
        !TestNotNull(TEXT("Sprite material"), material) || !GEngine)
    {
        return false;
    }
    auto parsed = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* ribbonMaterial = static_cast<UMaterialInterface*>(nullptr);
    auto error = FString{};
    if (!TestTrue(TEXT("Fixture is an imported private CPU Ribbon"),
            package->LoadPrivateCpuRibbon(parsed, descriptor, ribbonMaterial, error)) ||
        !TestTrue(TEXT("Fixture carries the schema-16 shared Sprite"),
            descriptor.schemaVersion == 16 && descriptor.sharedSprite && !descriptor.spriteScene.empty()))
    {
        AddError(error);
        return false;
    }
    auto binding = FLibraSpawnableAssetBinding{};
    if (!LibraSharedSpriteFixtureIdentity(*this, descriptor, *material, binding.Identity))
    {
        return false;
    }
    binding.Asset = material;
    auto* materialAuthority = package->GetPrivateRibbonAuthority();
    if (!TestNotNull(TEXT("Imported Ribbon material mapping exists"), materialAuthority))
    {
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated PIE world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->PrivateRibbonProjectAuthority = project;
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("PIE accepts the shared package"), effect->SetPackage(package), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    const auto ribbonMeshes = [&]() {
        auto meshes = TInlineComponentArray<UProceduralMeshComponent*>(actor);
        return meshes;
    };
    const auto expectRetired = [&](const TCHAR* label) {
        TestFalse(FString::Printf(TEXT("%s: playback stopped"), label), effect->bIsPlaying);
        TestEqual(FString::Printf(TEXT("%s: Ribbon and Sprite scopes retired"), label),
            effect->GetRenderObjectCount(), 0);
        TestEqual(FString::Printf(TEXT("%s: no Sprite primitive remains"), label),
            effect->GetNativeDrawPrimitiveCount(), 0);
        TestEqual(FString::Printf(TEXT("%s: Ribbon mesh removed"), label), ribbonMeshes().Num(), 0);
    };
    const auto tickRetired = [&](const TCHAR* label) {
        FlushRenderingCommands();
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        expectRetired(label);
        TestFalse(FString::Printf(TEXT("%s: failure is reported"), label), effect->LastError.IsEmpty());
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestEqual(FString::Printf(TEXT("%s: later frame does not resurrect a draw"), label),
            effect->GetRenderObjectCount(), 0);
        effect->Stop();
    };
    const auto startLive = [&](const TCHAR* label) {
        effect->bExperimentalCpuRibbonMaterialPreview = true;
        effect->AssetBindings.Reset();
        effect->AssetBindings.Add(binding);
        if (!TestEqual(FString::Printf(TEXT("%s: explicit Play starts a new epoch"), label),
                effect->Play(), ELibraRuntimeResult::Ok))
        {
            AddError(effect->LastError);
            return false;
        }
        for (auto frame = 0; frame < 2; ++frame)
        {
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            if (!TestEqual(FString::Printf(TEXT("%s: shared frame succeeds"), label),
                    effect->LastResult, ELibraRuntimeResult::Ok))
            {
                AddError(effect->LastError);
                return false;
            }
        }
        const auto meshes = ribbonMeshes();
        return TestEqual(FString::Printf(TEXT("%s: one Ribbon mesh"), label), meshes.Num(), 1) &&
            TestTrue(FString::Printf(TEXT("%s: mesh uses the exact imported material"), label),
                meshes[0]->GetMaterial(0) == materialAuthority->Material.Get()) &&
            TestEqual(FString::Printf(TEXT("%s: Ribbon scope plus one Sprite scope"), label),
                effect->GetRenderObjectCount(), 2);
    };

    // Without the explicit preview PIE remains outside both admitted modes.
    effect->bExperimentalCpuRibbonMaterialPreview = false;
    effect->AssetBindings.Reset();
    effect->AssetBindings.Add(binding);
    TestTrue(TEXT("PIE without the material preview is rejected"), effect->Play() != ELibraRuntimeResult::Ok);
    expectRetired(TEXT("Rejected PIE without preview"));
    effect->Stop();

    // A preview that cannot start its Sprite never starts the Ribbon alone.
    effect->bExperimentalCpuRibbonMaterialPreview = true;
    effect->AssetBindings.Add(binding);
    TestTrue(TEXT("Duplicate Sprite binding is rejected at Play"), effect->Play() != ELibraRuntimeResult::Ok);
    expectRetired(TEXT("Rejected duplicate start"));
    effect->Stop();

    if (!startLive(TEXT("Initial PIE playback")))
    {
        return false;
    }
    effect->AssetBindings.Add(binding);
    tickRetired(TEXT("Duplicate Sprite binding while playing"));

    if (!startLive(TEXT("Recovery after duplicate binding")))
    {
        return false;
    }
    auto* replacement = UMaterialInstanceDynamic::Create(material, effect);
    if (TestNotNull(TEXT("Distinct replacement material"), replacement))
    {
        effect->AssetBindings[0].Asset = replacement;
        tickRetired(TEXT("Sprite binding replaced while playing"));
    }

    if (startLive(TEXT("Before Ribbon mesh material replacement")))
    {
        ribbonMeshes()[0]->SetMaterial(0, nullptr);
        tickRetired(TEXT("Ribbon mesh material replaced"));
    }

    if (startLive(TEXT("Before preview is disabled")))
    {
        effect->bExperimentalCpuRibbonMaterialPreview = false;
        tickRetired(TEXT("Preview disabled while playing"));
    }

    // Pause keeps both draws; a paused actor move re-presents the same frame
    // at the new transform. Resume continues the same Host.
    if (startLive(TEXT("Before Pause")))
    {
        const auto before = ribbonMeshes()[0]->GetComponentLocation();
        effect->Pause();
        TestFalse(TEXT("Pause stops advancing"), effect->bIsPlaying);
        actor->SetActorLocation(actor->GetActorLocation() + FVector(50, 0, 0));
        FlushRenderingCommands();
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestEqual(TEXT("Paused validation succeeds"), effect->LastResult, ELibraRuntimeResult::Ok);
        TestEqual(TEXT("Paused move keeps Ribbon and Sprite"), effect->GetRenderObjectCount(), 2);
        const auto meshes = ribbonMeshes();
        if (TestEqual(TEXT("Paused move keeps one mesh"), meshes.Num(), 1))
        {
            TestTrue(TEXT("Paused Ribbon mesh follows the actor"),
                meshes[0]->GetComponentLocation().Equals(before + FVector(50, 0, 0), 0.1));
        }
        TestEqual(TEXT("Resume continues"), effect->Play(false), ELibraRuntimeResult::Ok);
        for (auto frame = 0; frame < 2; ++frame)
        {
            FlushRenderingCommands();
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            TestEqual(TEXT("Resumed frame succeeds"), effect->LastResult, ELibraRuntimeResult::Ok);
        }
        TestEqual(TEXT("Resumed playback keeps both scopes"), effect->GetRenderObjectCount(), 2);
        effect->Pause();
        effect->AssetBindings.Add(binding);
        tickRetired(TEXT("Duplicate binding while paused"));
    }
    actor->SetActorLocation(FVector::ZeroVector);

    if (startLive(TEXT("Before Deactivate")))
    {
        effect->Deactivate();
        expectRetired(TEXT("Deactivate"));
        effect->Activate();
        TestFalse(TEXT("Activate does not restart"), effect->bIsPlaying);
    }
    effect->Stop();
    if (startLive(TEXT("Before Unregister")))
    {
        effect->UnregisterComponent();
        expectRetired(TEXT("Unregister"));
        effect->RegisterComponent();
        TestFalse(TEXT("Re-registration does not restart"), effect->bIsPlaying);
    }
    effect->Stop();
    if (startLive(TEXT("Before Stop")))
    {
        effect->Stop();
        expectRetired(TEXT("Stop"));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonEditorPreviewTransferTest,
    "Libra.Runtime.Private.CpuRibbonEditorPreviewTransfer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonEditorPreviewTransferTest::RunTest(const FString&)
{
    FString transferFile;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonTransferFile="), transferFile))
    {
        AddWarning(TEXT("SKIPPED: supply -LibraCpuRibbonTransferFile=<path>."));
        return true;
    }

    TArray<uint8> packageBytes;
    if (!TestTrue(TEXT("Load transferred LFRD 18 package bytes"),
        FFileHelper::LoadFileToArray(packageBytes, *transferFile)) || packageBytes.IsEmpty())
    {
        return false;
    }

    auto* package = NewObject<ULibraSpawnableAsset>(GetTransientPackage());
    if (!TestNotNull(TEXT("Transient ULibraSpawnableAsset"), package) ||
        !TestTrue(TEXT("Standard SetPackageBytes still rejects raw LFRD 18"),
            package->SetPackageBytes(packageBytes) != ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("SetPrivateCpuRibbonEditorPreviewBytes accepts transferred ribbon LFXP"),
            package->SetPrivateCpuRibbonEditorPreviewBytes(packageBytes), ELibraRuntimeResult::Ok))
    {
        return false;
    }

    if (!TestNotNull(TEXT("GEngine available"), GEngine))
    {
        return false;
    }

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated EditorPreview world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };

    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();

    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->bUseSharedSimulation = false;
    effect->bExperimentalCpuRibbonMaterialPreview = true;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();

    if (!TestEqual(TEXT("EditorPreview accepts transferred package"),
            effect->SetPackage(package), ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("EditorPreview starts transferred ribbon playback"),
            effect->Play(true), ELibraRuntimeResult::Ok))
    {
        AddError(effect->LastError);
        return false;
    }

    for (auto frame = 0; frame < 4; ++frame)
    {
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        if (!TestEqual(TEXT("EditorPreview ribbon frame succeeds"),
            effect->LastResult, ELibraRuntimeResult::Ok))
        {
            AddError(effect->LastError);
            return false;
        }
    }

    TestTrue(TEXT("No runtime error reported"), effect->LastError.IsEmpty());
    TestEqual(TEXT("One native draw primitive is active for transferred ribbon"),
        effect->GetNativeDrawPrimitiveCount(), 1);

    TInlineComponentArray<UProceduralMeshComponent*> meshes(actor);
    if (!TestEqual(TEXT("One UProceduralMeshComponent created for ribbon"), meshes.Num(), 1))
    {
        return false;
    }

    const int32 numSections = meshes[0]->GetNumSections();
    TestTrue(TEXT("Ribbon mesh has at least one section"), numSections > 0);
    int32 totalVertices = 0;
    for (int32 sectionIndex = 0; sectionIndex < numSections; ++sectionIndex)
    {
        if (const FProcMeshSection* section = meshes[0]->GetProcMeshSection(sectionIndex))
        {
            totalVertices += section->ProcVertexBuffer.Num();
        }
    }
    AddInfo(FString::Printf(TEXT("Transferred ribbon rendered %d mesh section(s), %d vertices."),
        numSections, totalVertices));
    TestTrue(TEXT("Ribbon mesh generated non-zero vertices"), totalVertices > 0);

    effect->Stop();
    TestEqual(TEXT("Stop clears active ribbon draw primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraUnifiedRibbonEditorPreviewTest,
    "Libra.Runtime.Private.UnifiedRibbonEditorPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraUnifiedRibbonEditorPreviewTest::RunTest(const FString&)
{
    FString transferFile;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraUnifiedRibbonFile="), transferFile))
    {
        AddWarning(TEXT("SKIPPED: supply -LibraUnifiedRibbonFile=<path>."));
        return true;
    }

    TArray<uint8> packageBytes;
    if (!TestTrue(TEXT("Load unified LFXP v8 package bytes"),
        FFileHelper::LoadFileToArray(packageBytes, *transferFile)) || packageBytes.IsEmpty())
    {
        return false;
    }

    auto* package = NewObject<ULibraSpawnableAsset>(GetTransientPackage());
    if (!TestNotNull(TEXT("Transient ULibraSpawnableAsset"), package) ||
        !TestEqual(TEXT("Standard SetPackageBytes accepts unified LFXP v8"),
            package->SetPackageBytes(packageBytes), ELibraRuntimeResult::Ok))
    {
        return false;
    }

    if (!TestNotNull(TEXT("GEngine available"), GEngine))
    {
        return false;
    }

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated EditorPreview world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };

    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();

    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->bUseSharedSimulation = false;
    effect->bExperimentalCpuRibbonMaterialPreview = true;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();

    if (!TestEqual(TEXT("EditorPreview accepts unified LFXP v8"),
            effect->SetPackage(package), ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("EditorPreview plays unified LFXP v8"),
            effect->Play(true), ELibraRuntimeResult::Ok))
    {
        AddError(effect->LastError);
        return false;
    }

    for (auto frame = 0; frame < 4; ++frame)
    {
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        if (!TestEqual(TEXT("Unified LFXP v8 frame succeeds"),
            effect->LastResult, ELibraRuntimeResult::Ok))
        {
            AddError(effect->LastError);
            return false;
        }
    }

    TestTrue(TEXT("No runtime error reported"), effect->LastError.IsEmpty());
    TestEqual(TEXT("One unified ribbon draw primitive is active"),
        effect->GetNativeDrawPrimitiveCount(), 1);

    TInlineComponentArray<UProceduralMeshComponent*> meshes(actor);
    if (!TestEqual(TEXT("One UProceduralMeshComponent created for unified ribbon"), meshes.Num(), 1))
    {
        return false;
    }

    int32 totalVertices = 0;
    for (int32 sectionIndex = 0; sectionIndex < meshes[0]->GetNumSections(); ++sectionIndex)
    {
        if (const FProcMeshSection* section = meshes[0]->GetProcMeshSection(sectionIndex))
        {
            totalVertices += section->ProcVertexBuffer.Num();
        }
    }
    TestTrue(TEXT("Unified ribbon mesh generated non-zero vertices"), totalVertices > 0);

    effect->Stop();
    TestEqual(TEXT("Stop clears active primitives"), effect->GetNativeDrawPrimitiveCount(), 0);
    return !HasAnyErrors();
}
#endif
#endif
