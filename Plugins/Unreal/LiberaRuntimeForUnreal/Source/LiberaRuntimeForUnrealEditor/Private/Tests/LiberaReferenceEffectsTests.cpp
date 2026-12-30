#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "LiberaRuntimeTypes.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

// #163 The reference effects (Effect Graph only) play in a real Unreal world, same expectations as Godot's
// reference_effects_smoke and Unity's LiberaReferenceEffectsVerification: each package plays, every advance succeeds,
// CPU particles appear within the first second, and a looping effect (byte 28 = 0: no auto-end when idle) has not
// finished after it. Nothing is bound to "builtin:ribbon": ribbons (Trail, Beam) draw with the plugin's shipped
// M_LiberaRibbon (#211), as in Unity and Godot. Fixtures: `LiberaFx.Tests --particle-sample-fixtures <dir>`.
// #422: the Trail then starts without a camera: its sprites and its time run, and the ribbon, which faces the camera, is
// drawn as soon as there is one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaReferenceEffectsTest, "Libera.Runtime.ReferenceEffects",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaReferenceEffectsTests
{
void PlayTrailWithoutCamera(FAutomationTestBase& test, UWorld& world, const FString& path)
{
    TArray<uint8> bytes;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestTrue(TEXT("Read the Trail"), FFileHelper::LoadFileToArray(bytes, *path)) ||
        !test.TestEqual(TEXT("Accept the Trail"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return;
    auto* actor = world.SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(-1200, 0, 200));
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    test.TestEqual(TEXT("The Trail starts without a camera: ") + effect->LastError, effect->Play(), ELiberaRuntimeResult::Ok);
    for (const auto* phase : {TEXT("no camera yet"), TEXT("with a camera"), TEXT("the camera is gone")})
    {
        const auto hasCamera = FCString::Strcmp(phase, TEXT("with a camera")) == 0;
        effect->EffectCameraOverride = hasCamera ? camera : nullptr;
        for (auto frame = 0; frame < 30; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(&world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::End();
        }
        FLiberaEffectStatistics statistics;
        const auto sprites = effect->GetStatistics(statistics) ? statistics.CpuParticles : 0;
        TArray<FLiberaNativePrimitiveSortInfo> primitives;
        effect->GetNativePrimitiveSortInfo(primitives);
        auto length = 0.0; // of the strip; an empty one has no extent
        for (const auto& primitive : primitives)
            if (primitive.Kind == TEXT("ribbon")) length = FMath::Max(length, primitive.MeasuredBounds.SphereRadius);
        test.AddInfo(FString::Printf(TEXT("Trail, %s: ribbon radius %.1f, CPU particles %lld"), phase, length, int64(sprites)));
        test.TestEqual(FString::Printf(TEXT("The Trail advances (%s): %s"), phase, *effect->LastError), effect->LastResult, ELiberaRuntimeResult::Ok);
        test.TestTrue(FString::Printf(TEXT("The Trail's sprites play (%s)"), phase), sprites > 0);
        test.TestEqual(FString::Printf(TEXT("The ribbon has a strip only with a camera (%s)"), phase), length > 1, hasCamera);
    }
    effect->Stop();
    actor->Destroy();
}
}

bool FLiberaReferenceEffectsTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaReferenceFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaReferenceFixtures"));
    }
    TArray<FString> files;
    IFileManager::Get().FindFiles(files, *FPaths::Combine(directory, TEXT("Reference*.lfxp")), true, false);
    files.Append({TEXT("SimpleFlame.lfxp"), TEXT("CandleFlame.lfxp"), TEXT("FlameInWind.lfxp")}); // a material that reads a random number which Spawn gave to it; #488: one that reads a fluid
    files.Add(TEXT("CpuToonSmoke.lfxp")); // #468: models whose material gets values of its own from Update
    files.Add(TEXT("CpuWaterMagic.lfxp")); // #489: metaballs that burst after 3.95 s, then drops out of models as well
    files.Add(TEXT("GpuRibbonSleeve.lfxp")); // GPU dust that reads the Fields of a Trail nobody draws; a ribbon that is weaker close to the camera
    files.Add(TEXT("SparkPortal.lfxp")); // #557: GPU sparks that read a ring of invisible CPU particles
    files.Sort();
    if (!TestTrue(FString::Printf(TEXT("The 18 packages are present (found %d)"), files.Num()), files.Num() >= 18))
        return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    for (const auto &file : files)
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read ") + file, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))) ||
            !TestTrue(file + TEXT(" has a header"), bytes.Num() > 28))
            return false;
        const auto looping = bytes[28] == 0;
        auto *package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept ") + file, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
        if (played != ELiberaRuntimeResult::Ok)
        {
            AddError(FString::Printf(TEXT("%s prepare=%d play=%d: %s"), *file, static_cast<int32>(prepared), static_cast<int32>(played),
                                     *effect->LastError));
            return false;
        }
        int64 peak = 0;
        auto ribbons = 0;
        auto advanced = true;
        const auto frames = file.Contains(TEXT("Water")) ? 270 : 60; // the water until after its burst
        for (auto frame = 0; frame < frames; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            // Let the render thread take the frame's uploads (procedural textures), as a rendered frame does.
            LiberaTestFrame::End();
            advanced &= effect->LastResult == ELiberaRuntimeResult::Ok;
            FLiberaEffectStatistics statistics;
            if (effect->GetStatistics(statistics)) peak = FMath::Max(peak, statistics.CpuParticles);
            TArray<FLiberaNativePrimitiveSortInfo> primitives;
            effect->GetNativePrimitiveSortInfo(primitives);
            for (const auto &primitive : primitives) ribbons = FMath::Max(ribbons, primitive.Kind.Contains(TEXT("ribbon")) ? 1 : 0);
        }
        AddInfo(FString::Printf(TEXT("%s: peak CPU particles %lld, looping %d, finished %d"), *file, peak, looping ? 1 : 0,
                                effect->bRootFinished ? 1 : 0));
        TestTrue(file + TEXT(" advances without errors: ") + effect->LastError, advanced);
        TestTrue(file + TEXT(" makes CPU particles in its first second"), peak > 0);
        if (file.Contains(TEXT("Trail")) || file.Contains(TEXT("Beam")))
            AddInfo(FString::Printf(TEXT("%s: ribbon primitive seen %d"), *file, ribbons));
        if (file.Contains(TEXT("Trail")))
            TestTrue(file + TEXT(" draws its ribbon with the shipped default material (no builtin:ribbon binding)"), ribbons > 0);
        if (looping) TestFalse(file + TEXT(" (looping) is still playing after 1 s"), effect->bRootFinished);
        effect->Stop();
        actor->Destroy();
    }
    LiberaReferenceEffectsTests::PlayTrailWithoutCamera(*this, *world, FPaths::Combine(directory, TEXT("ReferenceTrail.lfxp")));
    // #211: the shipped ribbon material must compile; Unreal otherwise silently draws the default material instead.
    auto* ribbon = LoadObject<UMaterial>(nullptr, TEXT("/LiberaRuntimeForUnreal/Materials/M_LiberaRibbon.M_LiberaRibbon"));
    if (TestNotNull(TEXT("The plugin ships M_LiberaRibbon"), ribbon))
    {
        const auto* resource = ribbon->GetMaterialResource(GMaxRHIShaderPlatform);
        if (TestNotNull(TEXT("M_LiberaRibbon has a material resource"), resource))
        {
            for (const auto& compileError : resource->GetCompileErrors()) AddError(TEXT("M_LiberaRibbon: ") + compileError);
        }
    }
    return true;
}
#endif
