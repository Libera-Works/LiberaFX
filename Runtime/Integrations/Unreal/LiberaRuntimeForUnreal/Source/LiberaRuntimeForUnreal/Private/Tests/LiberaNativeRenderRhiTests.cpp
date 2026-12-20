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
#include "Components/SplineComponent.h"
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
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaTestFrame.h"
#include "StaticMeshResources.h"
#include "UObject/UObjectIterator.h"
#include "liberafx/LbCoordinateBasis.h"

namespace LiberaNativeRenderRhiTests
{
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
    // Frame the drawn models (Direct Draw Model cards: one native draw per model instance).
    auto draws = TArray<FLiberaNativeDrawInfo>{};
    component->GetNativeDraws(draws);
    auto combinedBounds = FBox(ForceInit);
    for (const auto& draw : draws)
    {
        combinedBounds += draw.WorldTransform.GetLocation();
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
        material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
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
            LiberaTestFrame::End();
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
    // #192: FixedModel and ConnectedModel are a fixed and a connected model; PointModels is particles on a model's points
    // drawn as models; Petals is a model with branches (Merge, Copy to Points); PointSetPetals copies to a Point Set; Vine also sweeps along one.
    for (const auto* sample : {TEXT("ModelOnly"), TEXT("Slash"), TEXT("Shockwave"), TEXT("Beam"), TEXT("FixedModel"),
             TEXT("ConnectedModel"), TEXT("PointModels"), TEXT("Petals"), TEXT("PointSetPetals"), TEXT("Tornado"), TEXT("Vine")})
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
            LiberaTestFrame::End();
            FPlatformProcess::Sleep(.01f);
        }
        AddInfo(FString::Printf(TEXT("Procedural %s render objects=%d"), sample, component->GetRenderObjectCount()));
        AddInfo(FString::Printf(TEXT("Procedural playing=%d error=%s"), component->bIsPlaying, *component->LastError));
        // #285: the shipped procedural masters carry the instanced usage, so nothing they draw is reported undrawn.
        auto statistics = FLiberaEffectStatistics{};
        component->GetEffectStatistics(statistics);
        TestTrue(FString::Printf(TEXT("%s reports nothing undrawn: %s"), sample, *FString::Join(statistics.NotDrawn, TEXT(" | "))),
            statistics.NotDrawn.IsEmpty());
        auto first = TArray<FColor>{};
        if (!TestTrue(TEXT("Procedural capture succeeds"), CapturePixels(*world, capture, first)))
        {
            return false;
        }
        SavePixels(output, *(FString(sample) + TEXT("-first.png")), first);
        LiberaTestCapture::Save(sample, capture.Target, first);
        if (!TestTrue(FString(sample) + TEXT(" renders generated pixels"), HasAnyBrightPixels(first)))
        {
            return false;
        }
        component->TickComponent(.5f, LEVELTICK_All, nullptr);
        auto second = TArray<FColor>{}; CapturePixels(*world, capture, second);
        TestTrue(FString(sample) + TEXT(" updates correctly"), FString(sample) == TEXT("ModelOnly") ? first == second : first != second);
        SavePixels(output, *(FString(sample) + TEXT("-animated.png")), second);
        LiberaTestCapture::Save(sample, capture.Target, second);
        component->Stop();
        auto stopped = TArray<FColor>{}; CapturePixels(*world, capture, stopped);
        TestFalse(TEXT("Stopping removes procedural draw pixels"), HasAnyBrightPixels(stopped));
    }
    // #192: a model on the points of a spline that the actor gets after Play, drawn by the CPU and by the GPU. Until then
    // it draws nothing and says so once; then it appears without a restart.
    AddExpectedError(TEXT("The Procedural Model 'Flowers' draws nothing until the Point Set 'Places' has points."),
        EAutomationExpectedErrorFlags::Contains, 2);
    for (const auto* name : {TEXT("SplinePetals"), TEXT("GpuSplinePetals")})
    {
        auto bytes = TArray<uint8>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(*(FString(name) + TEXT(" loads")), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, FString(name) + TEXT(".lfxp"))) &&
                package->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        component->Package = package;
        TestEqual(*(FString(name) + TEXT(" starts without its spline")), component->Play(), ELiberaRuntimeResult::Ok);
        const auto frames = [&](TArray<FColor>& pixels)
        {
            for (auto frame = 0; frame < 5; ++frame)
            {
                component->TickComponent(.02f, LEVELTICK_All, nullptr);
                LiberaTestFrame::End();
                FPlatformProcess::Sleep(.01f);
            }
            return CapturePixels(*world, capture, pixels);
        };
        auto waiting = TArray<FColor>{}, drawn = TArray<FColor>{};
        TestTrue(*(FString(name) + TEXT(" draws nothing without points")), frames(waiting) && !HasAnyBrightPixels(waiting));
        TestTrue(*(FString(name) + TEXT(" keeps playing")), component->bIsPlaying);
        auto* spline = NewObject<USplineComponent>(actor);
        spline->SetupAttachment(root);
        spline->SetSplinePoints({FVector(-60, 0, 0), FVector(0, 0, 60), FVector(60, 0, 0)}, ESplineCoordinateSpace::Local);
        spline->RegisterComponent();
        TestTrue(*(FString(name) + TEXT(" appears with its points")), frames(drawn) && HasAnyBrightPixels(drawn));
        SavePixels(output, *(FString(name) + TEXT(".png")), drawn);
        LiberaTestCapture::Save(name, capture.Target, drawn);
        component->Stop();
        spline->DestroyComponent();
    }
    // #192: five Sweeps in one model. The static mesh that is drawn has the vertices that Core gives in the editor.
    {
        auto bytes = TArray<uint8>{};
        auto lines = TArray<FString>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(TEXT("SweepShapes loads"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, TEXT("SweepShapes.lfxp"))) &&
                FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(fixtures, TEXT("SweepShapes.vertices.txt"))) &&
                package->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        auto wanted = TArray<FVector3f>{};
        for (const auto& line : lines)
        {
            auto parts = TArray<FString>{};
            if (line.ParseIntoArray(parts, TEXT(" ")) != 3) continue;
            const double source[3] = {FCString::Atod(*parts[0]), FCString::Atod(*parts[1]), FCString::Atod(*parts[2])};
            double host[3] = {};
            liberafx::convertCoordinates(liberafx::CoordinateBasis::unreal(), liberafx::SpatialValueKind::Position, true, source, 3, host);
            wanted.Add(FVector3f(FVector(host[0], host[1], host[2])));
        }
        component->Package = package;
        TestEqual(TEXT("SweepShapes starts"), component->Play(), ELiberaRuntimeResult::Ok);
        if (!WaitForShaderCompilation(*this, TEXT("SweepShapes materials")))
        {
            return false;
        }
        for (auto frame = 0; frame < 5; ++frame)
        {
            component->TickComponent(.02f, LEVELTICK_All, nullptr);
            LiberaTestFrame::End();
            FPlatformProcess::Sleep(.01f);
        }
        auto drawn = TArray<FColor>{};
        TestTrue(TEXT("SweepShapes renders generated pixels"), CapturePixels(*world, capture, drawn) && HasAnyBrightPixels(drawn));
        SavePixels(output, TEXT("SweepShapes.png"), drawn);
        LiberaTestCapture::Save(TEXT("SweepShapes"), capture.Target, drawn);
        // The mesh has the pivot of the model at its origin, so every vertex is moved by the same amount.
        auto apart = MAX_flt;
        for (TObjectIterator<UStaticMesh> mesh; mesh; ++mesh)
        {
            if (mesh->GetOutermost() != GetTransientPackage() || !mesh->GetRenderData() || mesh->GetRenderData()->LODResources.IsEmpty()) continue;
            const auto& made = mesh->GetRenderData()->LODResources[0].VertexBuffers.PositionVertexBuffer;
            if (wanted.IsEmpty() || static_cast<int32>(made.GetNumVertices()) != wanted.Num() || !made.GetVertexData()) continue;
            const auto moved = made.VertexPosition(0) - wanted[0];
            auto most = 0.0f;
            for (auto i = 0; i < wanted.Num(); ++i)
            {
                most = FMath::Max(most, (made.VertexPosition(i) - moved - wanted[i]).Size());
            }
            apart = FMath::Min(apart, most);
        }
        AddInfo(FString::Printf(TEXT("SweepShapes: %d vertices, %g cm apart"), wanted.Num(), apart));
        TestTrue(TEXT("SweepShapes has the vertices of Core"), apart < 1e-3f);
        component->Stop();
    }
    return !HasAnyErrors();
}

#endif
