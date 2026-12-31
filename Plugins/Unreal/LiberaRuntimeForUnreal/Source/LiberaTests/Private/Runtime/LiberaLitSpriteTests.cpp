// #344: the lit side of a sprite faces the viewer. CPU, GPU and Direct Draw sprites with a one-sided and a two-sided lit
// Engine Material stand beside an engine quad that faces the camera: with the light on the camera's side each is as bright as
// the quad, with the light behind nothing is lit. Fixtures: plain-{cpu,gpu,direct}-sprite.lfxp of
// -LiberaMaterialParameterFixtures (Tests/MaterialParameterFixtures.cs).
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/Package.h"

namespace LiberaLitSprites
{
TStrongObjectPtr<UMaterial> LitMaterial(bool twoSided)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->TwoSided = twoSided;
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    const auto constant = [&](float value)
    {
        auto* node = NewObject<UMaterialExpressionConstant>(material);
        node->R = value;
        material->GetExpressionCollection().AddExpression(node);
        return node;
    };
    auto& data = *material->GetEditorOnlyData();
    data.BaseColor.Connect(0, constant(0.5f));
    data.Specular.Connect(0, constant(0));
    data.Roughness.Connect(0, constant(1));
    material->PostEditChange();
    return TStrongObjectPtr<UMaterial>(material);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLitSpriteTest, "Libera.Render.LitSprites",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaLitSpriteTest::RunTest(const FString&)
{
    constexpr auto size = 256;
    constexpr auto width = 840.0, column = width / 7; // the engine quad, then each renderer one-sided and two-sided
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto effects = TArray<ULiberaSpawnableComponent*>{};
    ON_SCOPE_EXIT
    {
        for (auto* effect : effects) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    const auto eye = FVector(-1600, 0, 100);
    const auto place = [&](int32 index) { return FVector(0, (index - 3) * column, 0); };
    auto* camera = NewObject<UCameraComponent>(world->SpawnActor<AActor>());
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    const TStrongObjectPtr<UMaterial> materials[]{LiberaLitSprites::LitMaterial(false), LiberaLitSprites::LitMaterial(true)};

    auto* quad = NewObject<UStaticMeshComponent>(world->SpawnActor<AActor>());
    quad->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
    quad->SetMaterial(0, materials[0].Get());
    quad->SetCastShadow(false);
    quad->RegisterComponent();
    quad->SetWorldLocationAndRotation(place(0), FRotator(90, 0, 0)); // its normal toward the camera
    auto* light = world->SpawnActor<ADirectionalLight>()->GetLightComponent();
    light->SetMobility(EComponentMobility::Movable);
    light->SetIntensity(2);
    light->SetCastShadows(false);

    const TCHAR* renderers[]{TEXT("cpu"), TEXT("gpu"), TEXT("direct")};
    auto packages = TArray<TStrongObjectPtr<ULiberaSpawnableAsset>>{};
    for (const auto* renderer : renderers)
    {
        const auto path = FPaths::Combine(directory, FString::Printf(TEXT("plain-%s-sprite.lfxp"), renderer));
        auto bytes = TArray<uint8>{};
        auto& package = packages.Emplace_GetRef(NewObject<ULiberaSpawnableAsset>());
        if (!TestTrue(*(TEXT("Read ") + path), FFileHelper::LoadFileToArray(bytes, *path)) ||
            !TestEqual(*(TEXT("Accept ") + path), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        for (const auto& material : materials)
        {
            auto* actor = world->SpawnActor<AActor>();
            auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package.Get();
            effect->EffectCameraOverride = camera;
            effect->AssetBindings.Add({TEXT("/Game/LiberaTests/M_Parameters"), material.Get()});
            auto* root = NewObject<USceneComponent>(actor);
            actor->SetRootComponent(root);
            root->RegisterComponent();
            actor->SetActorLocation(place(effects.Num() + 1));
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            effects.Add(effect);
            const auto played = effect->Play();
            if (!TestEqual(*FString::Printf(TEXT("%s plays: %s"), renderer, *effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
        }
    }

    auto* view = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator)->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(view);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(size, size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = view->bCaptureOnMovement = false;
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = width;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    const auto step = [&](float seconds)
    {
        world->TimeSeconds += seconds;
        for (auto* effect : effects)
        {
            effect->TickComponent(seconds, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        world->SendAllEndOfFrameUpdates();
        LiberaTestFrame::End();
    };
    for (auto frame = 0; frame < 150; ++frame)
    {
        step(1.0f / 60);
        if (frame == 1) view->CaptureScene(); // starts the shaders the sprites need
    }
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    FAssetCompilingManager::Get().FinishAllCompilation();

    for (const auto inFront : {true, false})
    {
        light->SetWorldRotation(FRotator(-20, inFront ? 30 : 150, 0));
        for (auto frame = 0; frame < 3; ++frame)
        {
            step(0);
            view->CaptureScene();
            FlushRenderingCommands();
        }
        auto pixels = TArray<FFloat16Color>{};
        target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        if (!TestEqual(TEXT("Pixels"), pixels.Num(), size * size)) return false;
        LiberaTestCapture::Save(inFront ? TEXT("light in front") : TEXT("light behind"), target, pixels);
        // The brightness of each column: how many pixels are lit, the darkest and the brightest of them.
        int32 lit[7]{};
        float low[7], high[7]{};
        for (auto& value : low) value = 100;
        for (auto index = 0; index < pixels.Num(); ++index)
        {
            const auto value = pixels[index].G.GetFloat();
            if (value < 0.001f) continue;
            const auto at = FMath::Min(index % size * 7 / size, 6);
            ++lit[at];
            low[at] = FMath::Min(low[at], value);
            high[at] = FMath::Max(high[at], value);
        }
        for (auto at = 0; at < 7; ++at)
        {
            const auto name = at == 0 ? FString(TEXT("the engine quad")) : FString::Printf(TEXT("%s sprite, %s"), renderers[(at - 1) / 2],
                at % 2 ? TEXT("one-sided") : TEXT("two-sided"));
            AddInfo(FString::Printf(TEXT("light %s, %s: %d pixels, %f to %f"), inFront ? TEXT("in front") : TEXT("behind"), *name, lit[at], low[at], high[at]));
            if (!inFront) TestEqual(*(TEXT("Light behind: no lit pixel on ") + name), lit[at], 0);
            else TestTrue(*(TEXT("Light in front: as bright as the engine quad, ") + name), lit[at] > 100 && low[0] > 0.05f &&
                low[at] > high[0] * 0.95f && high[at] < high[0] * 1.05f);
        }
    }
    return !HasAnyErrors();
}
#endif
