#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "LiberaRuntimeTypes.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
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
// finished after it. Unreal ships no default ribbon material, so the test binds "builtin:ribbon" to an unlit material with
// a Texture parameter, as a project does (engine-integration.md, "Ribbon, no material"). Fixtures: `LIBERAFX_AUTHORING_SAMPLE_FIXTURES=<dir> LiberaFx.Tests --particle-samples`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaReferenceEffectsTest, "Libera.Runtime.ReferenceEffects",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaReferenceEffectsTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaReferenceFixtures="), directory))
    {
        AddWarning(TEXT("Reference fixtures not supplied; pass -LiberaReferenceFixtures=<dir> to execute this test."));
        return true;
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
    // The project's ribbon material: unlit, additive, a global Texture parameter (engine-integration.md).
    auto *ribbon = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    ribbon->BlendMode = BLEND_Additive;
    ribbon->TwoSided = true;
    ribbon->SetShadingModel(MSM_Unlit);
    auto *white = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    auto *texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(ribbon);
    texture->ParameterName = TEXT("Texture");
    texture->Texture = white;
    ribbon->GetExpressionCollection().AddExpression(texture);
    ribbon->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    ribbon->PostEditChange();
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
        effect->AssetBindings.Add({TEXT("builtin:ribbon"), ribbon});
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
        auto advanced = true;
        for (auto frame = 0; frame < 60; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            // Let the render thread take the frame's uploads (procedural textures), as a rendered frame does.
            FlushRenderingCommands();
            advanced &= effect->LastResult == ELiberaRuntimeResult::Ok;
            FLiberaEffectStatistics statistics;
            if (effect->GetEffectStatistics(statistics)) peak = FMath::Max(peak, statistics.CpuParticles);
        }
        AddInfo(FString::Printf(TEXT("%s: peak CPU particles %lld, looping %d, finished %d"), *file, peak, looping ? 1 : 0,
                                effect->bRootFinished ? 1 : 0));
        TestTrue(file + TEXT(" advances without errors: ") + effect->LastError, advanced);
        TestTrue(file + TEXT(" makes CPU particles in its first second"), peak > 0);
        if (looping) TestFalse(file + TEXT(" (looping) is still playing after 1 s"), effect->bRootFinished);
        effect->Stop();
        actor->Destroy();
    }
    return true;
}
#endif
