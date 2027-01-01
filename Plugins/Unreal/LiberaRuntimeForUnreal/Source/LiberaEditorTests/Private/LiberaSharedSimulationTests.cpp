#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedSimulationTest, "Libera.Runtime.SharedSimulation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSharedSimulationTest::RunTest(const FString &)
{
    FString path;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSharedFixture="), path))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSharedFixture"));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read compiled CPU fixture"), FFileHelper::LoadFileToArray(bytes, *path)))
    {
        return false;
    }
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept compiled fixture"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    // CPU Sprite materials are explicit engine bindings, independent of the
    // portable simulation package. Supply the documented contract for this test.
    auto *material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = BLEND_Additive;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto *texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture =
        LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->GetEditorOnlyData()->Opacity.Connect(4, texture);
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();
    auto *alphaMaterial = DuplicateObject<UMaterial>(material, GetTransientPackage());
    alphaMaterial->BlendMode = BLEND_Translucent;
    alphaMaterial->PostEditChange();
    TArray<ULiberaEffectComponent *> effects;
    for (auto i = 0; i < 8; ++i)
    {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto *effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), material});
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), alphaMaterial});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = effect->Play();
        AddInfo(FString::Printf(TEXT("Shared effect %d prepare=%d play=%d detail=%s"), i, static_cast<int32>(prepared),
                                static_cast<int32>(played), *effect->LastError));
        if (!TestEqual(TEXT("Prepare shared pool"), prepared, ELiberaRuntimeResult::Ok) ||
            !TestEqual(TEXT("Acquire playback"), played, ELiberaRuntimeResult::Ok) ||
            !TestTrue(TEXT("Uses prepared storage"), effect->UsesPreparedStorage()))
        {
            return false;
        }
        effects.Add(effect);
    }
    const auto tick = [&]
    {
        for (auto *effect : effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    };
    tick();
    tick();
    tick();
    for (auto *effect : effects)
    {
        TestEqual(TEXT("Eight instances share one simulation frame"), effect->GetPlay()->LastSimulationBatchSize, 8);
        TestEqual(TEXT("Shared advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    }
    const auto pausedTime = effects[0]->GetSteppedSeconds();
    for (auto *effect : effects)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
    }
    effects[0]->SetPaused(true);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    TestEqual(TEXT("Queued pause does not consume an unexecuted clock step"), effects[0]->GetSteppedSeconds(), pausedTime);
    TestEqual(TEXT("Resume paused playback"), effects[0]->Play(), ELiberaRuntimeResult::Ok);
    tick();
    for (auto *effect : effects)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
    }
    TestEqual(TEXT("Stop queued playback"), effects[0]->Stop(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Recycle queued playback"), effects[0]->Play(), ELiberaRuntimeResult::Ok);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    // The component has asked for this frame: the new play has it, from its beginning, as if it had been played before the tick.
    TestEqual(TEXT("The new play takes part in the frame"), effects[1]->GetPlay()->LastSimulationBatchSize, 8);
    TestEqual(TEXT("Nothing of the old play is left in it"), static_cast<double>(effects[0]->GetSteppedSeconds()), 1.0 / 60, 1e-6);
    tick();
    tick();
    for (auto *effect : effects)
    {
        TestEqual(TEXT("Recycled playback rejoins shared frame"), effect->GetPlay()->LastSimulationBatchSize, 8);
        TestEqual(TEXT("Return prepared playback"), effect->Stop(), ELiberaRuntimeResult::Ok);
    }
    AddInfo(TEXT("Prepared pooling, UE task jobs, gathered frames, queued Stop/restart identity and reuse passed."));
    return !HasAnyErrors();
}
#endif
