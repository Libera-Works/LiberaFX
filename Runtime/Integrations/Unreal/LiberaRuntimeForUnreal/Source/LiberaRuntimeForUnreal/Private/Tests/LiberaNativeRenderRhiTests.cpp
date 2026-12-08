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

namespace LiberaNativeRenderRhiTests
{
struct FSceneCapture
{
    ASceneCapture2D* Actor = nullptr;
    UTextureRenderTarget2D* Target = nullptr;
    USceneCaptureComponent2D* Component = nullptr;
};

auto CreateWorld(FAutomationTestBase& test, const TCHAR* name) -> UWorld*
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

void DestroyWorld(UWorld*& world)
{
    if (world)
    {
        world->DestroyWorld(false);
        if (GEngine)
        {
            GEngine->DestroyWorldContext(world);
        }
        world = nullptr;
    }
}

// One whole frame: the component ticks, then the world's post-actor tick presents the frame.
void StepFrame(UWorld& world, UActorComponent& component, float deltaSeconds)
{
    component.TickComponent(deltaSeconds, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(&world, LEVELTICK_All, deltaSeconds);
    FlushRenderingCommands();
}

auto CreateCapture(UWorld& world, const FVector& center, double distance) -> FSceneCapture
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

auto CapturePixels(UWorld& world, FSceneCapture& capture, TArray<FColor>& pixels,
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
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: scene capture pre-render flush completed"));
    capture.Component->CaptureScene();
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: CaptureScene returned"));
    FlushRenderingCommands();
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: scene capture render flush completed"));
    pixels.Reset();
    const auto pixelsRead = capture.Target->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: render-target pixels read"));
    return pixelsRead &&
        pixels.Num() == 256 * 256;
}

auto SavePixels(const FString& outputDirectory, const TCHAR* name,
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

auto HasRedPixels(const TArray<FColor>& pixels) -> bool
{
    return pixels.ContainsByPredicate([](const FColor& pixel)
    {
        return pixel.R > 50 && pixel.R > pixel.G * 1.5f && pixel.R > pixel.B * 1.5f;
    });
}

auto HasGreenPixels(const TArray<FColor>& pixels) -> bool
{
    return pixels.ContainsByPredicate([](const FColor& pixel)
    {
        return pixel.G > 50 && pixel.G > pixel.R * 1.5f && pixel.G > pixel.B * 1.5f;
    });
}

auto HasAnyBrightPixels(const TArray<FColor>& pixels) -> bool
{
    return pixels.ContainsByPredicate([](const FColor& pixel)
    {
        return pixel.R > 35 || pixel.G > 35 || pixel.B > 35;
    });
}

auto WaitForShaderCompilation(FAutomationTestBase& test, const TCHAR* label, double timeoutSeconds = 120.0) -> bool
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

auto CreateTexture(UObject& outer) -> UTexture2D*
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

auto CreateCpuSpriteMaterial(UObject& outer, UTexture2D& texture) -> UMaterial*
{
    auto* material = NewObject<UMaterial>(&outer, NAME_None, RF_Transient);
    material->BlendMode = BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    auto needsRecompile = false;
    material->SetMaterialUsage(needsRecompile, MATUSAGE_InstancedStaticMeshes);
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

auto CreateRibbonMaterial(UObject& outer, UTexture2D& texture) -> UMaterial*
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

auto CreateEffectActor(UWorld& world, ULiberaEffectComponent*& component,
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

auto RunNativeMeshPrimitiveLifetimeAcceptance(FAutomationTestBase& test,
    const FString& outputDirectory) -> bool
{
    auto* world = CreateWorld(test, TEXT("LiberaRhiNativeMeshLifetimeWorld"));
    if (!world)
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };

    auto* actor = world->SpawnActor<AActor>();
    if (!test.TestNotNull(TEXT("Native mesh lifetime actor"), actor))
    {
        return false;
    }
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* owner = NewObject<ULiberaSpawnableComponent>(actor);
    actor->AddInstanceComponent(owner);
    owner->RegisterComponent();
    auto* mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    auto* material = UMaterial::GetDefaultMaterial(MD_Surface);
    if (!test.TestNotNull(TEXT("Native mesh lifetime owner"), owner) ||
        !test.TestNotNull(TEXT("Native mesh lifetime fixture"), mesh) ||
        !test.TestNotNull(TEXT("Native mesh lifetime material"), material))
    {
        return false;
    }
    auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
    materials.Add(material);
    auto capture = CreateCapture(*world, FVector::ZeroVector, 350.0);
    if (!test.TestNotNull(TEXT("Native mesh lifetime scene capture"), capture.Component))
    {
        return false;
    }

    auto pixels = TArray<FColor>{};
    for (auto cycle = 0; cycle < 3; ++cycle)
    {
        auto primitive = MakeUnique<FLiberaNativeMeshPrimitive>();
        const auto transform = FTransform(FQuat(FVector::XAxisVector, UE_HALF_PI),
            FVector::ZeroVector, FVector(cycle == 1 ? -1.0 : 1.0, 1.0, 1.0));
        if (!test.TestTrue(TEXT("One ordinary Draw registers one native mesh primitive"),
            primitive->Create(*owner, mesh, MakeArrayView(materials), transform,
                0, FGuid::NewGuid(), FGuid::NewGuid(), 0)))
        {
            return false;
        }
        if (!test.TestTrue(TEXT("Native mesh primitive renders active pixels"),
                CapturePixels(*world, capture, pixels)) ||
            !test.TestTrue(TEXT("Native mesh active capture is non-clear"),
                HasAnyBrightPixels(pixels)))
        {
            return false;
        }
        if (cycle == 0 && !test.TestTrue(TEXT("Native mesh active pixels are saved"),
            SavePixels(outputDirectory, TEXT("single-draw-active.png"), pixels)))
        {
            return false;
        }

        primitive->Remove();
        FlushRenderingCommands();
        if (!test.TestFalse(TEXT("Removed descriptor no longer exposes its scene proxy"),
            primitive->HasSceneProxy()) ||
            !test.TestTrue(TEXT("Native mesh post-Stop capture is readable"),
                CapturePixels(*world, capture, pixels, false)) ||
            !test.TestTrue(TEXT("Native mesh post-Stop capture is clear"),
                !HasAnyBrightPixels(pixels)))
        {
            return false;
        }
        if (cycle == 0 && !test.TestTrue(TEXT("Native mesh stopped pixels are saved"),
            SavePixels(outputDirectory, TEXT("single-draw-stopped.png"), pixels)))
        {
            return false;
        }
        primitive.Reset();
        UE_LOG(LogTemp, Warning,
            TEXT("Libera RHI acceptance: ordinary native mesh Stop cycle %d completed"), cycle + 1);
    }
    return true;
}

auto RunOpaqueAcceptance(FAutomationTestBase& test, const FString& fixture,
    const FString& outputDirectory) -> bool
{
    auto bytes = TArray<uint8>{};
    if (!test.TestTrue(TEXT("Opaque instancing package loads"),
        FFileHelper::LoadFileToArray(bytes, *fixture)))
    {
        return false;
    }
    auto* world = CreateWorld(test, TEXT("LiberaRhiOpaqueWorld"));
    if (!world)
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Opaque fixture package validates"),
        package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto* actor = static_cast<AActor*>(nullptr);
    auto* root = static_cast<USceneComponent*>(nullptr);
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr);
    actor = CreateEffectActor(*world, component, root);
    if (!test.TestNotNull(TEXT("Opaque fixture actor"), actor))
    {
        return false;
    }
    component->Package = package;
    const auto mirrorDrawTransforms = FParse::Param(FCommandLine::Get(), TEXT("LiberaRhiMirrorOpaque"));
    if (mirrorDrawTransforms)
    {
        root->SetRelativeScale3D(FVector(-1.0, 1.0, 1.0));
    }
    auto* sourceMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!test.TestNotNull(TEXT("Engine primitive fixture mesh"), sourceMesh))
    {
        return false;
    }
    component->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), sourceMesh});
    component->AssetBindings.Add({TEXT("/Game/LiberaTests/Transparent.Transparent"), sourceMesh});
    if (!test.TestEqual(TEXT("Opaque package starts"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    for (auto tick = 0; tick < 4; ++tick)
    {
        StepFrame(*world, *component, 0.1f);
    }
    if (!WaitForShaderCompilation(test, TEXT("Opaque instancing")))
    {
        component->Stop();
        return false;
    }
    auto transforms = TArray<FTransform>{};
    auto bounds = TArray<FBoxSphereBounds>{};
    auto drawIds = TArray<FGuid>{};
    auto containerIds = TArray<FGuid>{};
    auto instanceIds = TArray<int64>{};
    component->GetDrawSnapshots(transforms, bounds, drawIds, containerIds, instanceIds);
    auto combinedBounds = FBox(ForceInit);
    for (const auto& bound : bounds)
    {
        combinedBounds += bound.GetBox();
    }
    const auto center = combinedBounds.IsValid ? combinedBounds.GetCenter() : FVector::ZeroVector;
    const auto radius = combinedBounds.IsValid ? combinedBounds.GetExtent().Size() : 100.0;
    auto capture = CreateCapture(*world, center, FMath::Max(300.0, radius * 4.0));
    if (!test.TestNotNull(TEXT("Opaque scene capture"), capture.Component))
    {
        component->Stop();
        return false;
    }
    auto logical = 0, primitives = 0, batches = 0;
    auto cpuBatches = 0, liveCpuParticles = 0, capacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    // Two Direct Draw Model cards: one instanced native primitive each, mirrored or not.
    if (!test.TestTrue(TEXT("Direct Draw models submit one native primitive each"),
        cpuBatches == 2 && primitives == 2 && batches == 0 && submittedBytes > 0))
    {
        component->Stop();
        return false;
    }
    auto pixels = TArray<FColor>{};
    if (!test.TestTrue(TEXT("Opaque batch renders to the target"),
        CapturePixels(*world, capture, pixels)))
    {
        component->Stop();
        return false;
    }
    if (!test.TestTrue(TEXT("Rendered opaque instances produce non-clear pixels"),
        HasAnyBrightPixels(pixels)) ||
        !test.TestTrue(TEXT("Opaque render evidence is saved in the isolated directory"),
            SavePixels(outputDirectory, TEXT("opaque-active.png"), pixels)))
    {
        component->Stop();
        return false;
    }
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: opaque active capture completed"));
    component->Stop();
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: opaque Stop returned"));
    FlushRenderingCommands();
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: opaque render flush completed"));
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    if (!test.TestTrue(TEXT("Stop removes the opaque scene primitive"),
        logical == 0 && primitives == 0 && batches == 0) ||
        !test.TestTrue(TEXT("Opaque Stop capture is readable"),
            CapturePixels(*world, capture, pixels, false)) ||
        !test.TestTrue(TEXT("Opaque Stop/flush removes the rendered pixels"),
            !HasAnyBrightPixels(pixels)) ||
        !test.TestTrue(TEXT("Opaque stopped evidence is saved"),
            SavePixels(outputDirectory, TEXT("opaque-stopped.png"), pixels)))
    {
        return false;
    }
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: opaque stopped capture completed"));
    return true;
}

auto RunCpuSpriteAcceptance(FAutomationTestBase& test, const FString& fixture,
    const FString& outputDirectory) -> bool
{
    const auto nested = FParse::Param(FCommandLine::Get(), TEXT("LiberaRhiNestedCpuSprite"));
    auto bytes = TArray<uint8>{};
    if (!test.TestTrue(TEXT("CPU Sprite package loads"),
        FFileHelper::LoadFileToArray(bytes, *fixture)))
    {
        return false;
    }
    auto* world = CreateWorld(test, TEXT("LiberaRhiCpuSpriteWorld"));
    if (!world)
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("CPU fixture package validates"),
        package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr);
    auto* root = static_cast<USceneComponent*>(nullptr);
    auto* actor = CreateEffectActor(*world, component, root);
    if (!test.TestNotNull(TEXT("CPU Sprite actor"), actor))
    {
        return false;
    }
    root->SetWorldScale3D(FVector(100.0));
    component->Package = package;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    const auto cameraLocation = FVector(0.0, -500.0, 0.0);
    camera->SetWorldLocationAndRotation(cameraLocation,
        (FVector::ZeroVector - cameraLocation).Rotation());
    component->EffectCameraOverride = camera;
    auto* texture = CreateTexture(*component);
    if (!test.TestNotNull(TEXT("Synthetic CPU Sprite texture"), texture))
    {
        return false;
    }
    auto* material = CreateCpuSpriteMaterial(*component, *texture);
    if (!test.TestNotNull(TEXT("CPU Sprite RGBA custom-data material"), material))
    {
        texture->RemoveFromRoot();
        return false;
    }
    // The sprites draw with their built-in material (colour = per-instance custom data 0-3); the bound
    // material only keeps the old binding identity honest: it must not be required.
    component->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), material});
    if (!test.TestEqual(TEXT("CPU particle package starts"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        texture->RemoveFromRoot();
        return false;
    }
    // The burst flies at 10 m/s under a 100x root: short steps keep the quads in front of the capture.
    const auto ticks = nested ? 30 : 4;
    for (auto tick = 0; tick < ticks; ++tick)
    {
        StepFrame(*world, *component, nested ? 0.1f : 0.001f);
    }
    if (!WaitForShaderCompilation(test, TEXT("CPU Sprite custom data")))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    auto capture = CreateCapture(*world, FVector::ZeroVector, 500.0);
    if (!test.TestNotNull(TEXT("CPU Sprite scene capture"), capture.Component))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    auto logical = 0, primitives = 0, batches = 0;
    auto cpuBatches = 0, liveCpuParticles = 0, capacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    UE_LOG(LogTemp, Display, TEXT("Libera RHI CPU: live=%d batches=%d primitives=%d capacity=%d stagedBytes=%llu"),
        liveCpuParticles, cpuBatches, primitives, capacity, submittedBytes);
    if (!test.TestTrue(TEXT("CPU Sprite has live particles and an RGBA payload"),
        liveCpuParticles > 0 && cpuBatches == 1 && primitives == 1 && submittedBytes > 0 &&
        (!nested || liveCpuParticles == 3)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    auto pixels = TArray<FColor>{};
    if (!test.TestTrue(TEXT("CPU Sprite render target is readable"),
        CapturePixels(*world, capture, pixels)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    SavePixels(outputDirectory, TEXT("cpu-sprite-active.png"), pixels);
    if (!test.TestTrue(TEXT("Per-instance RGB and alpha produce visible CPU Sprite pixels"),
        HasAnyBrightPixels(pixels)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("LiberaRhiCpuTinted")))
    {
        auto maxRed = uint8{};
        for (const auto& pixel : pixels)
        {
            maxRed = FMath::Max(maxRed, pixel.R);
        }
        if (!test.TestTrue(TEXT("Authored per-instance RGB tint reaches the pixel shader"),
                HasRedPixels(pixels)) ||
            !test.TestTrue(TEXT("Overlapping half-alpha particles remain below opaque red"),
                maxRed > 100 && maxRed < 250))
        {
            component->Stop();
            texture->RemoveFromRoot();
            return false;
        }
    }
    if (nested)
    {
        for (auto tick = 0; tick < 15; ++tick)
        {
            StepFrame(*world, *component, 0.1f);
        }
        component->GetNativeRenderSubmissionStats(logical, primitives, batches,
            cpuBatches, liveCpuParticles, capacity, submittedBytes);
        if (!test.TestTrue(TEXT("Particle death naturally retires both nested scopes"),
                logical == 0 && primitives == 0 && cpuBatches == 0) ||
            !test.TestTrue(TEXT("Natural CPU retirement capture is readable"),
                CapturePixels(*world, capture, pixels)) ||
            !test.TestTrue(TEXT("Natural CPU retirement leaves no pixels"),
                !HasAnyBrightPixels(pixels)) ||
            !test.TestEqual(TEXT("Nested CPU restarts after natural completion"),
                component->Play(), ELiberaRuntimeResult::Ok))
        {
            component->Stop();
            texture->RemoveFromRoot();
            return false;
        }
        StepFrame(*world, *component, 0.1f);
        component->GetNativeRenderSubmissionStats(logical, primitives, batches,
            cpuBatches, liveCpuParticles, capacity, submittedBytes);
        if (!test.TestTrue(TEXT("Restart creates one fresh nested CPU batch"),
            cpuBatches == 1 && primitives == 1 && liveCpuParticles == 3))
        {
            component->Stop();
            texture->RemoveFromRoot();
            return false;
        }
    }
    component->Stop();
    FlushRenderingCommands();
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    if (!test.TestTrue(TEXT("Stop releases CPU Sprite native instances"),
        logical == 0 && primitives == 0 && cpuBatches == 0) ||
        !test.TestTrue(TEXT("CPU Sprite stopped capture is readable"),
            CapturePixels(*world, capture, pixels, false)) ||
        !test.TestTrue(TEXT("CPU Sprite Stop/flush removes all rendered pixels"),
            !HasAnyBrightPixels(pixels)) ||
        !test.TestTrue(TEXT("CPU Sprite stopped evidence is saved"),
            SavePixels(outputDirectory, TEXT("cpu-sprite-stopped.png"), pixels)))
    {
        texture->RemoveFromRoot();
        return false;
    }
    texture->RemoveFromRoot();
    return true;
}

auto RunRibbonAcceptance(FAutomationTestBase& test, const FString& fixture,
    const FString& outputDirectory) -> bool
{
    auto bytes = TArray<uint8>{};
    if (!test.TestTrue(TEXT("Fixed-point Ribbon package loads"),
        FFileHelper::LoadFileToArray(bytes, *fixture)))
    {
        return false;
    }
    auto* world = CreateWorld(test, TEXT("LiberaRhiRibbonWorld"));
    if (!world)
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Fixed-point Ribbon package validates"),
        package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr);
    auto* root = static_cast<USceneComponent*>(nullptr);
    auto* actor = CreateEffectActor(*world, component, root);
    if (!test.TestNotNull(TEXT("Ribbon effect actor"), actor))
    {
        return false;
    }
    component->Package = package;
    // The Ribbon fixture is authored in host units with Z up (points 0..2 on X, viewed from above).
    component->EffectAxes = FIntVector(1, 2, 3);
    component->HostUnitsPerMetre = 1;
    auto* texture = CreateTexture(*component);
    if (!test.TestNotNull(TEXT("Synthetic Ribbon texture"), texture))
    {
        return false;
    }
    auto* material = CreateRibbonMaterial(*component, *texture);
    if (!test.TestNotNull(TEXT("Synthetic Ribbon vertex-color material"), material))
    {
        texture->RemoveFromRoot();
        return false;
    }
    auto* cubeSource = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!test.TestNotNull(TEXT("Ribbon fixture cube binding"), cubeSource))
    {
        texture->RemoveFromRoot();
        return false;
    }
    component->AssetBindings.Add({TEXT("/Game/FX/T_Ribbon"), texture});
    component->AssetBindings.Add({TEXT("builtin:ribbon"), material});
    component->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), cubeSource});
    if (!test.TestEqual(TEXT("Fixed-point Ribbon effect starts"),
        component->Play(), ELiberaRuntimeResult::Ok))
    {
        texture->RemoveFromRoot();
        return false;
    }
    for (auto tick = 0; tick < 4; ++tick)
    {
        StepFrame(*world, *component, 0.1f);
    }
    if (!WaitForShaderCompilation(test, TEXT("Ribbon vertex colors")))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    auto capture = CreateCapture(*world, FVector(1.0, 0.0, 0.0), 8.0);
    if (!test.TestNotNull(TEXT("Ribbon scene capture"), capture.Component))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    capture.Actor->SetActorLocationAndRotation(FVector(1.0, 0.0, 8.0), FRotator(-90.0, 0.0, 0.0));
    auto logical = 0, primitives = 0, batches = 0;
    auto cpuBatches = 0, liveCpuParticles = 0, capacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    if (!test.TestTrue(TEXT("Ribbon registers an effect-owned native primitive"),
        logical > 0 && primitives > 0 && submittedBytes > 0))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    auto pixels = TArray<FColor>{};
    if (!test.TestTrue(TEXT("Ribbon render target is readable"),
        CapturePixels(*world, capture, pixels)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    if (!test.TestTrue(TEXT("Ribbon render evidence is saved"),
            SavePixels(outputDirectory, TEXT("ribbon-active.png"), pixels)) ||
        !test.TestTrue(TEXT("Fixed-point Ribbon vertex colors render red and green"),
            HasRedPixels(pixels) && HasGreenPixels(pixels)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    // A second independent view must receive the same indexed geometry; this
    // covers the dynamic-mesh builder path, not CPU Ribbon or GPU retirement.
    auto secondCapture = CreateCapture(*world, FVector(1.0, 0.0, 0.0), 8.0);
    if (!test.TestNotNull(TEXT("Second Ribbon scene capture"), secondCapture.Component))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    secondCapture.Actor->SetActorLocationAndRotation(FVector(1.0, 0.0, 8.0), FRotator(-90.0, 0.0, 0.0));
    auto secondPixels = TArray<FColor>{};
    if (!test.TestTrue(TEXT("Second Ribbon capture is readable"),
            CapturePixels(*world, secondCapture, secondPixels)) ||
        !test.TestTrue(TEXT("Second view receives Ribbon indexed colors"),
            HasRedPixels(secondPixels) && HasGreenPixels(secondPixels)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    component->Stop();
    FlushRenderingCommands();
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    if (!test.TestTrue(TEXT("Stop removes the Ribbon native primitive"),
        logical == 0 && primitives == 0) ||
        !test.TestTrue(TEXT("Ribbon stopped capture is readable"),
            CapturePixels(*world, capture, pixels)) ||
        !test.TestTrue(TEXT("Ribbon Stop/flush removes its rendered colors"),
            !HasRedPixels(pixels) && !HasGreenPixels(pixels)) ||
        !test.TestTrue(TEXT("Second stopped Ribbon capture is readable"),
            CapturePixels(*world, secondCapture, secondPixels)) ||
        !test.TestTrue(TEXT("Ribbon Stop/flush removes second view colors"),
            !HasRedPixels(secondPixels) && !HasGreenPixels(secondPixels)) ||
        !test.TestTrue(TEXT("Ribbon stopped evidence is saved"),
            SavePixels(outputDirectory, TEXT("ribbon-stopped.png"), pixels)))
    {
        texture->RemoveFromRoot();
        return false;
    }
    texture->RemoveFromRoot();
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNativeRenderRhiAcceptanceTest,
    "Libera.Runtime.Rendering.RealRhiAcceptance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaNativeRenderRhiAcceptanceTest::RunTest(const FString&)
{
    auto opaqueFixture = FString{};
    auto cpuFixture = FString{};
    auto ribbonFixture = FString{};
    auto outputDirectory = FString{};
    FParse::Value(FCommandLine::Get(), TEXT("LiberaRealRenderOutput="), outputDirectory);
    // The plugin renders through the RHI, so the same build must pass on D3D11 and D3D12.
    if (!TestTrue(TEXT("This acceptance requires a real D3D11 or D3D12 RHI, not NullRHI"),
        GDynamicRHI && (RHIGetInterfaceType() == ERHIInterfaceType::D3D11 ||
            RHIGetInterfaceType() == ERHIInterfaceType::D3D12) &&
        GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5))
    {
        return false;
    }
    if (!TestTrue(TEXT("NullRHI was not requested"), !FParse::Param(FCommandLine::Get(), TEXT("nullrhi"))))
    {
        return false;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("LiberaRhiPrimitiveLifetimeOnly")))
    {
        return LiberaNativeRenderRhiTests::RunNativeMeshPrimitiveLifetimeAcceptance(
            *this, outputDirectory);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("LiberaRhiCpuSpriteOnly")))
    {
        if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuParticleFixture="), cpuFixture))
        {
            AddError(TEXT("Supply an isolated CPU Sprite fixture."));
            return false;
        }
        return LiberaNativeRenderRhiTests::RunCpuSpriteAcceptance(*this, cpuFixture,
            outputDirectory);
    }
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaOpaqueBatchFixture="), opaqueFixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuParticleFixture="), cpuFixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaRibbonFixture="), ribbonFixture))
    {
        AddError(TEXT("Supply isolated opaque, CPU Sprite and fixed-point Ribbon fixtures."));
        return false;
    }
    if (!LiberaNativeRenderRhiTests::RunOpaqueAcceptance(*this, opaqueFixture, outputDirectory))
    {
        return false;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("LiberaRhiOnlyOrdinary")))
    {
        return true;
    }
    if (!LiberaNativeRenderRhiTests::RunCpuSpriteAcceptance(*this, cpuFixture, outputDirectory))
    {
        return false;
    }
    return LiberaNativeRenderRhiTests::RunRibbonAcceptance(*this,
        ribbonFixture, outputDirectory);
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGeneratedDrawConsumerRhiTest,
    "Libera.Runtime.Spawnable.GeneratedDrawFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGeneratedDrawConsumerRhiTest::RunTest(const FString& parameters)
{
    using namespace LiberaNativeRenderRhiTests;
    auto fixtureDirectory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidFixtures="), fixtureDirectory) || fixtureDirectory.IsEmpty())
    {
        AddError(TEXT("Generated draw acceptance requires compiler fixtures."));
        return false;
    }
    auto* world = CreateWorld(*this, TEXT("LiberaGeneratedDrawWorld"));
    if (!world)
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    auto* root = static_cast<USceneComponent*>(nullptr);
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr);
    auto* actor = CreateEffectActor(*world, component, root);
    if (!TestNotNull(TEXT("Generated draw effect owner"), actor))
    {
        return false;
    }
    // The fixtures are authored in host units with Z up (a flat 100-unit sprite, a +-50 ribbon):
    // effect axes and units = host's, so the top-down capture sees them face on.
    component->EffectAxes = FIntVector(1, 2, 3);
    component->HostUnitsPerMetre = 1;
    auto* texture = CreateTexture(*actor);
    if (!TestNotNull(TEXT("Explicit material fixture texture"), texture))
    {
        return false;
    }
    ON_SCOPE_EXIT { texture->RemoveFromRoot(); };
    auto* material = NewObject<UMaterial>(actor, NAME_None, RF_Transient);
    material->BlendMode = BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    {
        // Direct Draw models are instanced primitives.
        auto needsRecompile = false;
        material->SetMaterialUsage(needsRecompile, MATUSAGE_InstancedStaticMeshes);
    }
    auto* sample = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    sample->ParameterName = TEXT("Texture");
    sample->Texture = texture;
    sample->SamplerType = SAMPLERTYPE_LinearColor;
    material->GetExpressionCollection().AddExpression(sample);
    auto* atlas = NewObject<UMaterialExpressionVectorParameter>(material);
    atlas->ParameterName = TEXT("AtlasRect");
    atlas->DefaultValue = FLinearColor(0, 0, 1, 1);
    material->GetExpressionCollection().AddExpression(atlas);
    auto* opacity = NewObject<UMaterialExpressionMultiply>(material);
    opacity->A.Connect(4, sample);
    opacity->B.Connect(4, atlas);
    material->GetExpressionCollection().AddExpression(opacity);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, sample);
    material->GetEditorOnlyData()->Opacity.Connect(0, opacity);
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    if (!WaitForShaderCompilation(*this, TEXT("Generated ordinary draw")))
    {
        return false;
    }
    component->AssetBindings.Add({TEXT("builtin:sprite"), material});
    component->AssetBindings.Add({TEXT("builtin:ribbon"), material});
    auto capture = CreateCapture(*world, FVector::ZeroVector, 200);
    capture.Actor->SetActorLocationAndRotation(FVector(0, 0, 200), FRotator(-90, 0, 0));
    capture.Component->ProjectionType = ECameraProjectionMode::Orthographic;
    capture.Component->OrthoWidth = 160;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(FVector(0, 0, 200), FRotator(-90, 0, 0));
    component->EffectCameraOverride = camera;
    // Sprites sample textures through their material only; the Model card's Engine Material covers that path.
    for (const auto* mode : {TEXT("generated-ribbon"), TEXT("generated-material"), TEXT("generated-material-dye"), TEXT("generated-material-fields")})
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(TEXT("Generated ordinary draw fixture loads"), FFileHelper::LoadFileToArray(bytes,
            *FPaths::Combine(fixtureDirectory, FString(mode) + TEXT(".lfxp")))))
        {
            return false;
        }
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestEqual(TEXT("Generated draw package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        component->AssetBindings.Reset();
        if (FString(mode).StartsWith(TEXT("generated-material")))
        {
            sample->ParameterName = TEXT("FluidTexture");
            const auto fields = FString(mode).EndsWith(TEXT("-fields"));
            material->GetEditorOnlyData()->EmissiveColor.Connect(fields ? 3 : 0, sample);
            opacity->A.Connect(fields ? 3 : 4, sample);
            if (FString(mode).EndsWith(TEXT("-dye")))
            {
                auto* safeAlpha = NewObject<UMaterialExpressionMax>(material);
                safeAlpha->A.Connect(4, sample);
                safeAlpha->ConstB = .000001f;
                material->GetExpressionCollection().AddExpression(safeAlpha);
                auto* straight = NewObject<UMaterialExpressionDivide>(material);
                straight->A.Connect(0, sample);
                straight->B.Connect(0, safeAlpha);
                material->GetExpressionCollection().AddExpression(straight);
                material->GetEditorOnlyData()->EmissiveColor.Connect(0, straight);
            }
            material->PostEditChange();
            material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
            if (!WaitForShaderCompilation(*this, TEXT("Generated material texture")))
            {
                return false;
            }
            auto* mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
            component->AssetBindings.Add({TEXT("/Game/LiberaTests/GeneratedMesh.GeneratedMesh"), mesh});
            component->AssetBindings.Add({TEXT("/Game/LiberaTests/GeneratedMaterial.GeneratedMaterial"), material});
        }
        else
        {
            component->AssetBindings.Add({TEXT("builtin:sprite"), material});
            component->AssetBindings.Add({TEXT("builtin:ribbon"), material});
        }
        component->Package = package;
        if (!TestEqual(TEXT("Generated draw plays through the public component"), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(component->LastError);
            return false;
        }
        // Whole frames: the GPU frame is staged on tick and issued after the shared world tick.
        for (auto frame = 0; frame < 30; ++frame)
        {
            component->TickComponent(1.0f / 60, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            FlushRenderingCommands();
        }
        auto pixels = TArray<FColor>{};
        if (!TestTrue(TEXT("Generated ordinary draw scene capture succeeds"), CapturePixels(*world, capture, pixels)))
        {
            component->Stop();
            return false;
        }
        TestTrue(FString(mode) + TEXT(" samples its generated straight color texture"), HasAnyBrightPixels(pixels));
        auto colored = 0;
        for (const auto& pixel : pixels)
        {
            if (pixel.R > 3 || pixel.G > 3 || pixel.B > 3)
            {
                ++colored;
            }
        }
        AddInfo(FString::Printf(TEXT("%s actual ordinary scene colored pixels=%d"), mode, colored));
        component->Stop();
        pixels.Reset();
        TestTrue(TEXT("Stopped generated ordinary draw scene capture"), CapturePixels(*world, capture, pixels));
        TestFalse(TEXT("Stop removes ordinary generated draw"), HasAnyBrightPixels(pixels));
        if (!TestEqual(TEXT("Generated ordinary draw restarts"), component->Play(), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        pixels.Reset();
        CapturePixels(*world, capture, pixels);
        TestFalse(TEXT("New producer starts with cleared contents"), HasAnyBrightPixels(pixels));
        component->Stop();
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaProceduralRealRhiTest,
    "Libera.Runtime.Procedural.RealRhi", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaProceduralRealRhiTest::RunTest(const FString&)
{
    using namespace LiberaNativeRenderRhiTests;
    auto fixtures = FString{}, output = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaProceduralFixtures="), fixtures) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaProceduralOutput="), output))
    {
        AddError(TEXT("Absolute procedural fixtures and output arguments are required."));
        return false;
    }
    auto* world = CreateWorld(*this, TEXT("LiberaProceduralVerification"));
    ON_SCOPE_EXIT { DestroyWorld(world); };
    if (!world || !GDynamicRHI)
    {
        return false;
    }
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr);
    auto* root = static_cast<USceneComponent*>(nullptr);
    auto* actor = CreateEffectActor(*world, component, root);
    if (!actor)
    {
        return false;
    }
    auto capture = CreateCapture(*world, FVector(0, 0, 80), 600);
    const auto cameraPosition = FVector(400, -500, 350);
    capture.Actor->SetActorLocationAndRotation(cameraPosition, (FVector(0, 0, 80) - cameraPosition).Rotation());
    for (const auto* sample : {TEXT("ModelOnly"), TEXT("Slash"), TEXT("Shockwave"), TEXT("Beam")})
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(TEXT("Compiler-produced procedural package loads"), FFileHelper::LoadFileToArray(bytes,
            *FPaths::Combine(fixtures, FString(sample) + TEXT(".lfxp")))))
        {
            return false;
        }
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestEqual(TEXT("Procedural package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        component->Package = package;
        if (!TestEqual(TEXT("Procedural effect starts without mesh bindings"), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(FString(sample) + TEXT(": ") + component->LastError);
            return false;
        }
        if (!WaitForShaderCompilation(*this, TEXT("Shipped procedural materials")))
        {
            return false;
        }
        for (auto frame = 0; frame < 5; ++frame)
        {
            component->TickComponent(.02f, LEVELTICK_All, nullptr);
            FlushRenderingCommands();
            FPlatformProcess::Sleep(.01f);
        }
        AddInfo(FString::Printf(TEXT("Procedural %s render objects=%d primitives=%d"), sample,
            component->GetRenderObjectCount(), component->GetNativeDrawPrimitiveCount()));
        AddInfo(FString::Printf(TEXT("Procedural playing=%d error=%s"), component->bIsPlaying, *component->LastError));
        auto first = TArray<FColor>{};
        if (!TestTrue(TEXT("Procedural capture succeeds"), CapturePixels(*world, capture, first)))
        {
            return false;
        }
        SavePixels(output, *(FString(sample) + TEXT("-first.png")), first);
        if (!TestTrue(FString(sample) + TEXT(" renders generated pixels"), HasAnyBrightPixels(first)))
        {
            return false;
        }
        component->TickComponent(.5f, LEVELTICK_All, nullptr);
        auto second = TArray<FColor>{}; CapturePixels(*world, capture, second);
        TestTrue(FString(sample) + TEXT(" updates correctly"), FString(sample) == TEXT("ModelOnly") ? first == second : first != second);
        SavePixels(output, *(FString(sample) + TEXT("-animated.png")), second);
        component->Stop();
        auto stopped = TArray<FColor>{}; CapturePixels(*world, capture, stopped);
        TestFalse(TEXT("Stopping removes procedural draw pixels"), HasAnyBrightPixels(stopped));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaParticleMaterialRealRhiTest,
    "Libera.Runtime.ParticleMaterial.RealRhi", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaParticleMaterialRealRhiTest::RunTest(const FString& testCase)
{
    using namespace LiberaNativeRenderRhiTests;
    const auto suite = FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialSuite"));
    if (suite && testCase.IsEmpty())
        return RunTest(TEXT("cpu")) && RunTest(TEXT("gpu")) && RunTest(TEXT("typed"));
    auto fixtures = FString{}, output = FString{};
    const auto gpuMaterial = suite ? testCase != TEXT("cpu") : FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialGpu"));
    const auto gpuPair = suite || FParse::Param(FCommandLine::Get(), TEXT("LiberaParticleMaterialGpuPair"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaParticleMaterialFixtures="), fixtures) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaParticleMaterialOutput="), output))
    {
        AddError(TEXT("Absolute particle material fixture/output paths are required.")); return false;
    }
    if (suite)
    {
        fixtures = FPaths::Combine(fixtures, testCase + TEXT("-fixtures"));
        output = FPaths::Combine(output, testCase);
        AddInfo(TEXT("Particle material case: ") + testCase);
    }
    for (auto particle : {false, true})
    for (auto additive : {false, true})
    for (auto doubleSided : {false, true})
    {
        auto error = FString{};
        if (!TestNotNull(TEXT("Procedural material master"), LiberaProceduralMaterial::Resolve(additive, doubleSided, error, particle)))
        {
            AddError(error); return false;
        }
    }
    if (!WaitForShaderCompilation(*this, TEXT("Particle material masters"), 600.0)) return false;
    auto* world = CreateWorld(*this, TEXT("LiberaParticleMaterialVerification"));
    ON_SCOPE_EXIT { DestroyWorld(world); };
    if (!world || !GDynamicRHI) return false;
    auto* component = static_cast<ULiberaEffectComponent*>(nullptr); auto* root = static_cast<USceneComponent*>(nullptr);
    auto* actor = CreateEffectActor(*world, component, root);
    if (!actor) return false;
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Particle material fixture loads"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, TEXT("TwoParticles.lfxp"))))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Particle package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    component->Package = package;
    auto capture = CreateCapture(*world, FVector::ZeroVector, 250);
    if (gpuMaterial) component->bUseSharedSimulation = false;
    capture.Actor->SetActorLocationAndRotation(FVector(-250, 0, 0), FRotator::ZeroRotator);
    if (gpuMaterial)
    {
        capture.Component->ShowFlags.SetPostProcessing(true);
        capture.Component->UnlitViewmode = ESceneCaptureUnlitViewmode::Disabled;
    }
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(capture.Actor->GetActorLocation(), capture.Actor->GetActorRotation());
    component->EffectCameraOverride = camera;
    if (!TestEqual(TEXT("Particle effect starts"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        AddError(component->LastError); return false;
    }
    StepFrame(*world, *component, .1f);
    if (gpuMaterial)
    {
        AddInfo(FString::Printf(TEXT("GPU package time=%.3f playing=%d error=%s"), component->TimeSeconds, component->bIsPlaying, *component->LastError));
        TestEqual(TEXT("GPU package advance succeeds"), component->LastResult, ELiberaRuntimeResult::Ok);
        TArray<UObject*> objects;
        GetObjectsWithOuter(actor, objects, true);
        for (auto* object : objects)
        {
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object))
            {
                auto report = FString{};
                TestTrue(TEXT("GPU package produces live particles"), runtime->VerifyGpuSmoke(report));
                AddInfo(report);
                if (auto extension = runtime->GetSceneViewExtension())
                    capture.Component->SceneViewExtensions.Add(extension);
            }
        }
        // Scene captures opt in to view extensions; normal game viewports
        // gather these automatically. Include the package's billboard pass.
    }
    auto pixels = TArray<FColor>{};
    if (!TestTrue(TEXT("Particle framebuffer capture"), CapturePixels(*world, capture, pixels))) return false;
    SavePixels(output, TEXT("particle-material.png"), pixels);
    auto left = uint64{}, right = uint64{};
    for (auto y = 0; y < 256; ++y)
    for (auto x = 0; x < 256; ++x)
    {
        (x < 128 ? left : right) += static_cast<uint64>(FLinearColor::FromSRGBColor(pixels[y * 256 + x]).R * 65535);
    }
    AddInfo(FString::Printf(TEXT("Particle material red sums: left=%llu right=%llu"), left, right));
    if (gpuMaterial && !gpuPair)
    {
        const auto center = pixels[128 * 256 + 128].R;
        TestTrue(TEXT("GPU Custom2 reaches fragment"), center > 20 && center < 240);
    }
    else TestTrue(TEXT("Distinct named values in one batch"), FMath::Min(left, right) > 100 && FMath::Max(left, right) > FMath::Min(left, right) * 2);
    auto logical = 0, primitives = 0, batches = 0, cpuBatches = 0, live = 0, capacity = 0;
    auto bytesSubmitted = uint64{};
    component->GetNativeRenderSubmissionStats(logical, primitives, batches, cpuBatches, live, capacity, bytesSubmitted);
    if (!gpuMaterial)
    {
        TestEqual(TEXT("One CPU particle primitive"), cpuBatches, 1);
        TestEqual(TEXT("Two live particles"), live, 2);
    }
    else TestEqual(TEXT("GPU render instance exists"), component->GetGpuInstanceCount(), 1);
    component->Stop(); auto stopped = TArray<FColor>{}; CapturePixels(*world, capture, stopped);
    TestFalse(TEXT("Stop removes particle pixels"), HasAnyBrightPixels(stopped));
    return !HasAnyErrors();
}

#endif
