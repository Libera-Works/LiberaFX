#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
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
// M_LiberaRibbon (#211), as in Unity and Godot. Fixtures: `LIBERAFX_AUTHORING_SAMPLE_FIXTURES=<dir> LiberaFx.Tests --particle-samples`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaReferenceEffectsTest, "Libera.Runtime.ReferenceEffects",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaReferenceEffectsTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaReferenceFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaReferenceFixtures"));
    }
    TArray<FString> files;
    IFileManager::Get().FindFiles(files, *FPaths::Combine(directory, TEXT("Reference*.lfxp")), true, false);
    files.Sort();
    if (!TestTrue(FString::Printf(TEXT("The 14 reference packages are present (found %d)"), files.Num()), files.Num() >= 14))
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
        world->DestroyWorld(false);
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
        const auto prepared = effect->PrewarmEffect();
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
        for (auto frame = 0; frame < 60; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            // Let the render thread take the frame's uploads (procedural textures), as a rendered frame does.
            LiberaTestFrame::End();
            advanced &= effect->LastResult == ELiberaRuntimeResult::Ok;
            FLiberaEffectStatistics statistics;
            if (effect->GetEffectStatistics(statistics)) peak = FMath::Max(peak, statistics.CpuParticles);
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
