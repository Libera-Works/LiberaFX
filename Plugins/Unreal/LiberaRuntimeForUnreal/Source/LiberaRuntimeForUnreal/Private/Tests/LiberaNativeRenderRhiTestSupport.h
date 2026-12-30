#pragma once

// Shared helpers of the real-RHI render tests: a world, an effect actor, a scene capture and pixel checks.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "LiberaEffectComponent.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "UObject/UObjectHash.h"
#include "SceneViewExtension.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "DynamicRHI.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionMax.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "HAL/PlatformTime.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestWorld.h"
#include "TextureResource.h"

namespace LiberaNativeRenderRhiTests
{
struct FSceneCapture
{
    ASceneCapture2D* Actor = nullptr;
    UTextureRenderTarget2D* Target = nullptr;
    USceneCaptureComponent2D* Component = nullptr;
};

inline auto CreateWorld(FAutomationTestBase& test, const TCHAR* name) -> UWorld*
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(name), nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated real-RHI world"), world))
    {
        return nullptr;
    }
    if (GEngine)
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    }
    return world;
}

inline void DestroyWorld(UWorld*& world)
{
    if (world)
    {
        LiberaTestWorld::Destroy(world);
        if (GEngine)
        {
            GEngine->DestroyWorldContext(world);
        }
        world = nullptr;
    }
}

// One whole frame: the component ticks, then the world's post-actor tick presents the frame.
inline void StepFrame(UWorld& world, UActorComponent& component, float deltaSeconds)
{
    component.TickComponent(deltaSeconds, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(&world, LEVELTICK_All, deltaSeconds);
    LiberaTestFrame::End();
}

inline auto CreateCapture(UWorld& world, const FVector& center, double distance) -> FSceneCapture
{
    auto capture = FSceneCapture{};
    capture.Actor = world.SpawnActor<ASceneCapture2D>();
    if (!capture.Actor)
    {
        return capture;
    }
    capture.Target = NewObject<UTextureRenderTarget2D>(capture.Actor);
    capture.Target->ClearColor = FLinearColor::Black;
    capture.Target->InitCustomFormat(256, 256, PF_B8G8R8A8, false);
    capture.Target->UpdateResourceImmediate(true);
    capture.Component = capture.Actor->GetCaptureComponent2D();
    capture.Component->TextureTarget = capture.Target;
    capture.Component->bCaptureEveryFrame = false;
    capture.Component->bCaptureOnMovement = false;
    capture.Component->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
    capture.Component->FOVAngle = 90.0f;
    capture.Component->bOverride_CustomNearClippingPlane = true;
    capture.Component->CustomNearClippingPlane = 0.01f;
    capture.Component->ShowFlags.SetLighting(false);
    capture.Component->ShowFlags.SetTranslucency(true);
    capture.Component->ShowFlags.SetAtmosphere(false);
    capture.Component->ShowFlags.SetFog(false);
    capture.Component->ShowFlags.SetPostProcessing(false);
    const auto location = center + FVector(0.0, -distance, 0.0);
    capture.Actor->SetActorLocationAndRotation(location, (center - location).Rotation());
    return capture;
}

inline auto CapturePixels(UWorld& world, FSceneCapture& capture, TArray<FColor>& pixels,
    bool updateWorld = true) -> bool
{
    if (!capture.Component || !capture.Target)
    {
        return false;
    }
    if (updateWorld)
    {
        world.SendAllEndOfFrameUpdates();
    }
    FlushRenderingCommands();
    for (auto take = 0; take < 2 && LiberaTestRenderer::Wanted() == TEXT("mobile"); ++take) // the first take asks for the shaders
    {
        capture.Component->CaptureScene();
        FlushRenderingCommands();
        while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
        {
            GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
            FPlatformProcess::Sleep(0.01f);
        }
    }
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: scene capture pre-render flush completed"));
    capture.Component->CaptureScene();
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: CaptureScene returned"));
    FlushRenderingCommands();
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: scene capture render flush completed"));
    pixels.Reset();
    const auto pixelsRead = capture.Target->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: render-target pixels read"));
    LiberaTestCapture::Save(TEXT("capture"), capture.Target, pixels);
    return pixelsRead &&
        pixels.Num() == 256 * 256;
}

inline auto SavePixels(const FString& outputDirectory, const TCHAR* name,
    const TArray<FColor>& pixels) -> bool
{
    if (outputDirectory.IsEmpty())
    {
        return true;
    }
    IFileManager::Get().MakeDirectory(*outputDirectory, true);
    auto png = TArray64<uint8>{};
    FImageUtils::PNGCompressImageArray(256, 256,
        TArrayView64<const FColor>(pixels.GetData(), pixels.Num()), png);
    return FFileHelper::SaveArrayToFile(png, *FPaths::Combine(outputDirectory, name));
}

inline auto HasRedPixels(const TArray<FColor>& pixels) -> bool
{
    return pixels.ContainsByPredicate([](const FColor& pixel)
    {
        return pixel.R > 50 && pixel.R > pixel.G * 1.5f && pixel.R > pixel.B * 1.5f;
    });
}

inline auto HasGreenPixels(const TArray<FColor>& pixels) -> bool
{
    return pixels.ContainsByPredicate([](const FColor& pixel)
    {
        return pixel.G > 50 && pixel.G > pixel.R * 1.5f && pixel.G > pixel.B * 1.5f;
    });
}

inline auto HasAnyBrightPixels(const TArray<FColor>& pixels) -> bool
{
    return pixels.ContainsByPredicate([](const FColor& pixel)
    {
        return pixel.R > 35 || pixel.G > 35 || pixel.B > 35;
    });
}

inline auto WaitForShaderCompilation(FAutomationTestBase& test, const TCHAR* label, double timeoutSeconds = 120.0) -> bool
{
    // A cold shader cache (fresh project, new engine) can take longer: -LiberaShaderCompileTimeout=<seconds>.
    FParse::Value(FCommandLine::Get(), TEXT("LiberaShaderCompileTimeout="), timeoutSeconds);
    const auto deadline = FPlatformTime::Seconds() + timeoutSeconds;
    while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() &&
        FPlatformTime::Seconds() < deadline)
    {
        GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
        FPlatformProcess::Sleep(0.01f);
    }
    const auto complete = GShaderCompilingManager && !GShaderCompilingManager->IsCompiling();
    return test.TestTrue(FString::Printf(TEXT("%s shaders compile within %.0f seconds"),
        label, timeoutSeconds), complete);
}

inline auto CreateTexture(UObject& outer) -> UTexture2D*
{
    auto* texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
    if (!texture)
    {
        return nullptr;
    }
    texture->AddToRoot();
    texture->SRGB = false;
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto* pixel = static_cast<uint8*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    if (!pixel)
    {
        texture->RemoveFromRoot();
        return nullptr;
    }
    pixel[0] = 255;
    pixel[1] = 255;
    pixel[2] = 255;
    pixel[3] = 255;
    mip.BulkData.Unlock();
    texture->UpdateResource();
    texture->Rename(nullptr, &outer);
    return texture;
}

inline auto CreateCpuSpriteMaterial(UObject& outer, UTexture2D& texture) -> UMaterial*
{
    auto* material = NewObject<UMaterial>(&outer, NAME_None, RF_Transient);
    material->BlendMode = BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    auto* textureParameter = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    textureParameter->ParameterName = TEXT("Texture");
    textureParameter->Texture = &texture;
    textureParameter->SamplerType = SAMPLERTYPE_LinearColor;
    material->GetExpressionCollection().AddExpression(textureParameter);
    // Render Graph sprites carry the per-particle RGBA as vertex colour.
    auto* vertexColor = NewObject<UMaterialExpressionVertexColor>(material);
    material->GetExpressionCollection().AddExpression(vertexColor);
    auto* colorTimesTexture = NewObject<UMaterialExpressionMultiply>(material);
    colorTimesTexture->A.Connect(0, vertexColor);
    colorTimesTexture->B.Connect(0, textureParameter);
    material->GetExpressionCollection().AddExpression(colorTimesTexture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, colorTimesTexture);
    material->GetEditorOnlyData()->Opacity.Connect(4, vertexColor);
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    return material;
}

inline auto CreateRibbonMaterial(UObject& outer, UTexture2D& texture) -> UMaterial*
{
    auto* material = NewObject<UMaterial>(&outer, NAME_None, RF_Transient);
    material->BlendMode = BLEND_Opaque;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    auto* textureParameter = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    textureParameter->ParameterName = TEXT("Texture");
    textureParameter->Texture = &texture;
    textureParameter->SamplerType = SAMPLERTYPE_LinearColor;
    material->GetExpressionCollection().AddExpression(textureParameter);
    auto* vertexColor = NewObject<UMaterialExpressionVertexColor>(material);
    material->GetExpressionCollection().AddExpression(vertexColor);
    auto* colorTimesTexture = NewObject<UMaterialExpressionMultiply>(material);
    colorTimesTexture->A.Connect(0, vertexColor);
    colorTimesTexture->B.Connect(0, textureParameter);
    material->GetExpressionCollection().AddExpression(colorTimesTexture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, colorTimesTexture);
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    return material;
}

inline auto CreateEffectActor(UWorld& world, ULiberaEffectComponent*& component,
    USceneComponent*& root) -> AActor*
{
    auto* actor = world.SpawnActor<AActor>();
    if (!actor)
    {
        return nullptr;
    }
    root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    return actor;
}
}

#endif
