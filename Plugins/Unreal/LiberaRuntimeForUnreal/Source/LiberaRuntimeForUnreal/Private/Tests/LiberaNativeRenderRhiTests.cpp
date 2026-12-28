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
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "DynamicRHI.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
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
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "MaterialDomain.h"
#include "TextureResource.h"

namespace LiberaNativeRenderRhiTests
{
// Two models in one instanced primitive each. Mirrored: one-sided planes under an owner mirrored in X, which must still show
// their upper side and only that one.
auto RunOpaqueAcceptance(FAutomationTestBase& test, const FString& fixture,
    const FString& outputDirectory, bool mirrored) -> bool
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
    if (mirrored)
    {
        root->SetRelativeScale3D(FVector(-1.0, 1.0, 1.0));
    }
    auto* sourceMesh = LoadObject<UStaticMesh>(nullptr, mirrored ? TEXT("/Engine/BasicShapes/Plane.Plane")
        : TEXT("/Engine/BasicShapes/Cube.Cube"));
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
    const auto distance = FMath::Max(300.0, radius * 4.0);
    auto capture = CreateCapture(*world, center, distance);
    if (!test.TestNotNull(TEXT("Opaque scene capture"), capture.Component))
    {
        component->Stop();
        return false;
    }
    if (mirrored)
    {
        capture.Actor->SetActorLocationAndRotation(center + FVector(0, 0, distance), FRotator(-90, 0, 0));
    }
    auto logical = 0, primitives = 0, batches = 0;
    auto cpuBatches = 0, liveCpuParticles = 0, capacity = 0;
    auto submittedBytes = uint64{};
    component->GetNativeRenderSubmissionStats(logical, primitives, batches,
        cpuBatches, liveCpuParticles, capacity, submittedBytes);
    // Two Direct Draw Model cards: one instanced native primitive each.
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
            SavePixels(outputDirectory, mirrored ? TEXT("opaque-mirrored-active.png") : TEXT("opaque-active.png"), pixels)))
    {
        component->Stop();
        return false;
    }
    if (mirrored)
    {
        auto below = CreateCapture(*world, center, distance);
        below.Actor->SetActorLocationAndRotation(center - FVector(0, 0, distance), FRotator(90, 0, 0));
        if (!test.TestTrue(TEXT("The mirrored planes are captured from below"), CapturePixels(*world, below, pixels)) ||
            !test.TestFalse(TEXT("A mirrored plane does not show its lower side"), HasAnyBrightPixels(pixels)))
        {
            component->Stop();
            return false;
        }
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
            SavePixels(outputDirectory, mirrored ? TEXT("opaque-mirrored-stopped.png") : TEXT("opaque-stopped.png"), pixels)))
    {
        return false;
    }
    UE_LOG(LogTemp, Warning, TEXT("Libera RHI acceptance: opaque stopped capture completed"));
    return true;
}

// Sprites of one CPU emitter, red with half alpha. Nested: three particles in a child of a child, whose scopes have ended
// while the particles still live; they draw until the particles die, and the effect starts again after that.
auto RunCpuSpriteAcceptance(FAutomationTestBase& test, const FString& fixture,
    const FString& outputDirectory, bool nested) -> bool
{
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
    auto center = FVector::ZeroVector;
    auto distance = 500.0;
    if (nested)
    {
        // After three seconds the particles have flown away: look at where they are.
        auto drawn = TArray<FLiberaNativePrimitiveSortInfo>{};
        component->GetNativePrimitiveSortInfo(drawn);
        if (!test.TestEqual(TEXT("The nested sprites are one primitive"), drawn.Num(), 1))
        {
            component->Stop();
            texture->RemoveFromRoot();
            return false;
        }
        center = drawn[0].SceneBounds.Origin;
        distance = FMath::Max(distance, drawn[0].SceneBounds.SphereRadius * 1.5);
        test.AddInfo(FString::Printf(TEXT("Nested sprites: centre %s, radius %.0f"), *center.ToString(), drawn[0].SceneBounds.SphereRadius));
    }
    auto capture = CreateCapture(*world, center, distance);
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
    SavePixels(outputDirectory, nested ? TEXT("cpu-sprite-nested-active.png") : TEXT("cpu-sprite-active.png"), pixels);
    if (!test.TestTrue(TEXT("Per-instance RGB and alpha produce visible CPU Sprite pixels"),
        HasAnyBrightPixels(pixels)))
    {
        component->Stop();
        texture->RemoveFromRoot();
        return false;
    }
    if (!nested)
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
            SavePixels(outputDirectory, nested ? TEXT("cpu-sprite-nested-stopped.png") : TEXT("cpu-sprite-stopped.png"), pixels)))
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
    auto nestedFixture = FString{};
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
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaOpaqueBatchFixture="), opaqueFixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuParticleFixture="), cpuFixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaNestedCpuFixture="), nestedFixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaRibbonFixture="), ribbonFixture))
    {
        AddError(TEXT("Supply isolated opaque, CPU Sprite, nested CPU Sprite and fixed-point Ribbon fixtures."));
        return false;
    }
    // Every part runs, so that one failure does not hide the next.
    using namespace LiberaNativeRenderRhiTests;
    auto passed = true;
    passed &= RunOpaqueAcceptance(*this, opaqueFixture, outputDirectory, false);
    passed &= RunOpaqueAcceptance(*this, opaqueFixture, outputDirectory, true);
    passed &= RunCpuSpriteAcceptance(*this, cpuFixture, outputDirectory, false);
    passed &= RunCpuSpriteAcceptance(*this, nestedFixture, outputDirectory, true);
    passed &= RunRibbonAcceptance(*this, ribbonFixture, outputDirectory);
    return passed;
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
    for (const auto* mode : {TEXT("generated-ribbon"), TEXT("generated-material"), TEXT("generated-material-dye"), TEXT("generated-material-fields"),
        TEXT("generated-material-decal")})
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
            if (FString(mode).EndsWith(TEXT("-decal")))
            {
                // #428: the same material as a deferred decal, on a black wall in the plane of the other draws.
                material->MaterialDomain = MD_DeferredDecal;
                material->SetShadingModel(MSM_DefaultLit);
                // Black, rough and without a highlight, as the ground of Libera.Runtime.VisualDecalSoft: it shows nothing itself.
                auto* black = NewObject<UMaterial>(actor, NAME_None, RF_Transient);
                const auto constant = [&](float value)
                {
                    auto* node = NewObject<UMaterialExpressionConstant>(black);
                    node->R = value;
                    black->GetExpressionCollection().AddExpression(node);
                    return node;
                };
                black->GetEditorOnlyData()->BaseColor.Connect(0, constant(0));
                black->GetEditorOnlyData()->Specular.Connect(0, constant(0));
                black->GetEditorOnlyData()->Roughness.Connect(0, constant(1));
                black->PostEditChange();
                black->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
                auto* wall = world->SpawnActor<AStaticMeshActor>();
                wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
                wall->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
                wall->SetActorScale3D(FVector(2));
                wall->GetStaticMeshComponent()->SetMaterial(0, black);
            }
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
        // 80 x 80 of the 160 units in 256 pixels: a decal without the fluid's texture would be empty or full.
        if (FString(mode).EndsWith(TEXT("-decal")))
        {
            LiberaTestCapture::Save(TEXT("fluid-decal"), capture.Target, pixels);
            TestTrue(TEXT("The decal shows the fluid, not its box"), colored > 100 && colored < 16000);
        }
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
    "Libera.Runtime.Procedural.RealRhi", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace LiberaNativeRenderRhiTests
{
// #391: Mobile cannot make a Procedural Texture while the game runs, so an effect with one that no file shows says so and does not start.
static bool NeedsTextureOfGpu(const TArray<uint8>& bytes)
{
    auto description = liberafx::draw::RenderDescription{};
    auto loaded = liberafx::SpawnablePackage{};
    return liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), loaded) == liberafx::Result::Ok &&
        liberafx::draw::describeRender(loaded.rootRenderConfiguration.data(), loaded.rootRenderConfiguration.size(), description, true) ==
            liberafx::Result::Ok &&
        std::any_of(description.procedural.begin(), description.procedural.end(),
            [](const auto& resource) { return resource.kind == liberafx::draw::ProceduralKind::Texture; });
}
static bool RefusesInMobile(FAutomationTestBase& test, const FString& label, const TArray<uint8>& bytes, ULiberaEffectComponent& component)
{
    if (LiberaTestRenderer::GpuParts() || !NeedsTextureOfGpu(bytes)) return false;
    test.AddExpectedErrorPlain(TEXT("A Procedural Texture that no file shows needs Shader Model 5"), EAutomationExpectedErrorFlags::Contains, -1);
    test.TestNotEqual(*(label + TEXT(" does not start in Mobile")), component.Play(), ELiberaRuntimeResult::Ok);
    test.TestTrue(*(label + TEXT(" says why: ") + component.LastError), component.LastError.Contains(TEXT("needs Shader Model 5")));
    test.AddInfo(label + TEXT(" does not start in Mobile"));
    component.Stop();
    return true;
}
// #356: Mobile plays an effect whose textures are files. Texture k of a TexturesBall is (k + 1) / 16 everywhere (Tests/FresnelFixture.cs), so these are
// the files that an import makes of them, in the order of the material's slots.
static void GiveTexturesFiles(FAutomationTestBase& test, const FString& label, const TArray<uint8>& bytes, ULiberaSpawnableAsset& package)
{
    auto description = liberafx::draw::RenderDescription{};
    auto loaded = liberafx::SpawnablePackage{};
    test.TestTrue(*(label + TEXT(" is described")), liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), loaded) == liberafx::Result::Ok &&
        liberafx::draw::describeRender(loaded.rootRenderConfiguration.data(), loaded.rootRenderConfiguration.size(), description, true) == liberafx::Result::Ok);
    for (const auto& resource : description.procedural)
    {
        for (auto slot = std::size_t{}; slot < resource.textures.size(); ++slot)
        {
            const auto value = static_cast<float>(slot + 1) / 16.0f;
            auto* texture = UTexture2D::CreateTransient(1, 1, PF_FloatRGBA);
            texture->SRGB = false;
            const auto pixel = FFloat16Color(FLinearColor(value, value, value, 1));
            auto& bulk = texture->GetPlatformData()->Mips[0].BulkData;
            FMemory::Memcpy(bulk.Lock(LOCK_READ_WRITE), &pixel, sizeof(pixel));
            bulk.Unlock();
            texture->UpdateResource();
            auto& row = package.TextureAssets.AddDefaulted_GetRef();
            row.NodeId = BytesToHexLower(resource.textures[slot].data(), 16);
            row.Replacement = texture;
        }
    }
    test.TestTrue(*(label + TEXT(" has textures")), package.TextureAssets.Num() >= 5);
}
}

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
    // The component asks for its frame, and the world makes it after its actors.
    const auto advance = [&](float delta)
    {
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
    };
    auto capture = CreateCapture(*world, FVector(0, 0, 80), 600);
    const auto cameraPosition = FVector(400, -500, 350);
    capture.Actor->SetActorLocationAndRotation(cameraPosition, (FVector(0, 0, 80) - cameraPosition).Rotation());
    // #192: FixedModel and ConnectedModel are a fixed and a connected model; PointModels is particles on a model's points
    // drawn as models; Petals is a model with branches (Merge, Copy to Points); PointSetPetals copies to a Point Set; Vine also sweeps along one.
    for (const auto* sample : {TEXT("ModelOnly"), TEXT("Slash"), TEXT("Shockwave"), TEXT("Beam"), TEXT("FixedModel"),
             TEXT("ConnectedModel"), TEXT("PointModels"), TEXT("Petals"), TEXT("PointSetPetals"), TEXT("Tornado"), TEXT("Vine"), TEXT("EnergyBall")})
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
        if (RefusesInMobile(*this, sample, bytes, *component)) continue;
        if (!TestEqual(TEXT("Procedural effect starts without mesh bindings"), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(FString(sample) + TEXT(": ") + component->LastError);
            return false;
        }
        if (!WaitForShaderCompilation(*this, TEXT("Shipped procedural materials"), 600.0))
        {
            return false;
        }
        for (auto frame = 0; frame < 5; ++frame)
        {
            advance(.02f);
            LiberaTestFrame::End();
            FPlatformProcess::Sleep(.01f);
        }
        AddInfo(FString::Printf(TEXT("Procedural %s render objects=%d"), sample, component->GetRenderObjectCount()));
        AddInfo(FString::Printf(TEXT("Procedural playing=%d error=%s"), component->IsPlaying(), *component->LastError));
        // #285: the shipped procedural masters carry the instanced usage, so nothing they draw is reported undrawn.
        auto statistics = FLiberaEffectStatistics{};
        component->GetStatistics(statistics);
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
        advance(.5f);
        auto second = TArray<FColor>{}; CapturePixels(*world, capture, second);
        TestTrue(FString(sample) + TEXT(" updates correctly"), FString(sample) == TEXT("ModelOnly") ? first == second : first != second);
        SavePixels(output, *(FString(sample) + TEXT("-animated.png")), second);
        LiberaTestCapture::Save(sample, capture.Target, second);
        component->Stop();
        auto stopped = TArray<FColor>{}; CapturePixels(*world, capture, stopped);
        TestFalse(TEXT("Stopping removes procedural draw pixels"), HasAnyBrightPixels(stopped));
    }
    // #357: an asset in the place of the effect's texture is what is drawn. A black one leaves nothing of the additive slash.
    {
        auto bytes = TArray<uint8>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(TEXT("TextureImport loads"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, TEXT("TextureImport.lfxp"))) &&
                package->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        const auto draws = [&]()
        {
            component->Package = package;
            TestEqual(TEXT("The effect with a texture asset starts"), component->Play(), ELiberaRuntimeResult::Ok);
            for (auto frame = 0; frame < 5; ++frame)
            {
                advance(.02f);
                LiberaTestFrame::End();
            }
            auto pixels = TArray<FColor>{};
            CapturePixels(*world, capture, pixels);
            component->Stop();
            return HasAnyBrightPixels(pixels);
        };
        const auto ownIsDrawn = [&](const TCHAR* what)
        {
            component->Package = package;
            if (!RefusesInMobile(*this, TEXT("TextureImport"), bytes, *component)) TestTrue(what, draws());
        };
        ownIsDrawn(TEXT("Its own texture is drawn"));
        auto description = liberafx::draw::RenderDescription{};
        auto loaded = liberafx::SpawnablePackage{};
        TestTrue(TEXT("TextureImport is described"), liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), loaded) == liberafx::Result::Ok &&
            liberafx::draw::describeRender(loaded.rootRenderConfiguration.data(), loaded.rootRenderConfiguration.size(), description, true) == liberafx::Result::Ok);
        const auto plain = [](uint8 value)
        {
            auto* texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
            FMemory::Memset(texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE), value, 4);
            texture->GetPlatformData()->Mips[0].BulkData.Unlock();
            texture->UpdateResource();
            return texture;
        };
        auto* black = plain(0);
        for (const auto& resource : description.procedural)
        {
            if (resource.kind != liberafx::draw::ProceduralKind::Texture) continue;
            auto& row = package->TextureAssets.AddDefaulted_GetRef();
            row.NodeId = BytesToHexLower(resource.nodeId.data(), 16);
            row.Replacement = black;
        }
        TestEqual(TEXT("TextureImport has one texture"), package->TextureAssets.Num(), 1);
        TestFalse(TEXT("The asset is drawn instead"), draws());
        for (auto& row : package->TextureAssets) row.Replacement = plain(255);
        TestTrue(TEXT("A white asset is drawn, in every renderer"), draws());
        package->TextureAssets.Reset();
        ownIsDrawn(TEXT("Without the asset its own texture is drawn again"));
    }
    // #192: a model on the points of a spline that the actor gets after Play, drawn by the CPU and by the GPU. Until then
    // it draws nothing and says so once; then it appears without a restart.
    AddExpectedError(TEXT("The Procedural Model 'Flowers' draws nothing until the Point Set 'Places' has points."),
        EAutomationExpectedErrorFlags::Contains, LiberaTestRenderer::GpuParts() ? 2 : 1);
    for (const auto* name : {TEXT("SplinePetals"), TEXT("GpuSplinePetals")})
    {
        if (FString(name).StartsWith(TEXT("Gpu")) && !LiberaTestRenderer::GpuParts()) continue; // #391: Mobile leaves its particles out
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
                advance(.02f);
                LiberaTestFrame::End();
                FPlatformProcess::Sleep(.01f);
            }
            return CapturePixels(*world, capture, pixels);
        };
        auto waiting = TArray<FColor>{}, drawn = TArray<FColor>{};
        TestTrue(*(FString(name) + TEXT(" draws nothing without points")), frames(waiting) && !HasAnyBrightPixels(waiting));
        TestTrue(*(FString(name) + TEXT(" keeps playing")), component->IsPlaying());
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
    // SplineBeam is one Sweep that follows a spline of the actor, which moves while it plays.
    for (const auto* name : {TEXT("SweepShapes"), TEXT("SplineBeam")})
    {
        const auto label = FString(name);
        auto bytes = TArray<uint8>{};
        auto lines = TArray<FString>{}, knotLines = TArray<FString>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(*(label + TEXT(" loads")), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, label + TEXT(".lfxp"))) &&
                FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(fixtures, label + TEXT(".vertices.txt"))) &&
                package->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        // Core's numbers from `first` on, in centimetres of the engine.
        const auto hostOf = [](const FString& line, int32 first)
        {
            auto parts = TArray<FString>{};
            double source[3] = {}, host[3] = {};
            if (line.ParseIntoArray(parts, TEXT(" ")) < first + 3) return FVector::ZeroVector;
            for (auto axis = 0; axis < 3; ++axis) source[axis] = FCString::Atod(*parts[first + axis]);
            liberafx::convertCoordinates(liberafx::CoordinateBasis::unreal(), liberafx::SpatialValueKind::Position, true, source, 3, host);
            return FVector(host[0], host[1], host[2]);
        };
        auto wanted = TArray<FVector3f>{};
        for (const auto& line : lines)
        {
            if (!line.IsEmpty()) wanted.Add(FVector3f(hostOf(line, 0)));
        }
        auto* spline = label == TEXT("SplineBeam") ? NewObject<USplineComponent>(actor) : nullptr;
        if (spline)
        {
            FFileHelper::LoadFileToStringArray(knotLines, *FPaths::Combine(fixtures, label + TEXT(".knots.txt")));
            knotLines.RemoveAll([](const FString& line) { return line.IsEmpty(); });
            spline->SetupAttachment(root);
            spline->ClearSplinePoints(false);
            for (auto knot = 0; knot < knotLines.Num(); ++knot)
            {
                // Before it moves: half a metre higher, and with 0 as Z of Core.
                auto position = FVector{};
                auto parts = TArray<FString>{};
                knotLines[knot].ParseIntoArray(parts, TEXT(" "));
                position = hostOf(FString::Printf(TEXT("%s %f 0"), *parts[0], FCString::Atod(*parts[1]) + .5), 0);
                spline->AddSplinePoint(position, ESplineCoordinateSpace::Local, false);
                spline->SetTangentsAtSplinePoint(knot, hostOf(knotLines[knot], 3) * -3, hostOf(knotLines[knot], 6) * 3,
                    ESplineCoordinateSpace::Local, false);
            }
            spline->UpdateSpline();
            spline->RegisterComponent();
        }
        component->Package = package;
        TestEqual(*(label + TEXT(" starts")), component->Play(), ELiberaRuntimeResult::Ok);
        if (!WaitForShaderCompilation(*this, *(label + TEXT(" materials"))))
        {
            return false;
        }
        for (auto frame = 0; frame < 10; ++frame)
        {
            for (auto knot = 0; spline && frame == 5 && knot < knotLines.Num(); ++knot)
            {
                spline->SetLocationAtSplinePoint(knot, hostOf(knotLines[knot], 0), ESplineCoordinateSpace::Local);
            }
            // A tick only queues the effect; the world's tick draws it in the same frame. Without it the mesh is a frame old.
            StepFrame(*world, *component, .02f);
            FPlatformProcess::Sleep(.01f);
        }
        auto drawn = TArray<FColor>{};
        TestTrue(*(label + TEXT(" is captured")), CapturePixels(*world, capture, drawn));
        SavePixels(output, *(label + TEXT(".png")), drawn);
        LiberaTestCapture::Save(name, capture.Target, drawn);
        // #391: a GPU particle draws SweepShapes, so Mobile leaves it out.
        const auto shown = spline || LiberaTestRenderer::GpuParts();
        TestEqual(*(label + TEXT(" renders generated pixels")), HasAnyBrightPixels(drawn), shown);
        if (!shown)
        {
            component->Stop();
            continue;
        }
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
        AddInfo(FString::Printf(TEXT("%s: %d vertices, %g cm apart"), name, wanted.Num(), apart));
        TestTrue(*(label + TEXT(" has the vertices of Core")), apart < 1e-3f);
        component->Stop();
        if (spline) spline->DestroyComponent();
    }
    // #348: for each kind of tile a material and a baked texture that compare the cell values with those of Core: green where
    // they are the same, red where not (Tests/TileCellFixture.cs). #114: the same for the maths nodes (Tests/PictureMathsTests.cs).
    // The camera comes near: the cube fills a tenth of the picture instead of a fiftieth.
    const auto near = FVector(160, -200, 140);
    capture.Actor->SetActorLocationAndRotation(near, (-near).Rotation());
    // LineDistances (#405): the same for the distances to lines, in a baked texture (Tests/LineDistanceFixture.cs).
    for (const auto* name : {TEXT("LineDistances"), TEXT("TileCellsHexagons"), TEXT("TileCellsBricks"), TEXT("TileCellsTriangles"), TEXT("TileCellsRhombuses"), TEXT("TileCellsSphere"), TEXT("PictureMathsNumbers")})
    {
        const auto label = FString(name);
        auto bytes = TArray<uint8>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(*(label + TEXT(" loads")), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, label + TEXT(".lfxp"))) &&
                package->SetPackageBytes(bytes) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        component->Package = package;
        if (RefusesInMobile(*this, label, bytes, *component)) continue;
        TestEqual(*(label + TEXT(" starts")), component->Play(), ELiberaRuntimeResult::Ok);
        if (!WaitForShaderCompilation(*this, *(label + TEXT(" materials"))))
        {
            return false;
        }
        for (auto frame = 0; frame < 5; ++frame)
        {
            StepFrame(*world, *component, .02f);
            FPlatformProcess::Sleep(.01f);
        }
        auto drawn = TArray<FColor>{};
        TestTrue(*(label + TEXT(" is captured")), CapturePixels(*world, capture, drawn));
        SavePixels(output, *(label + TEXT(".png")), drawn);
        LiberaTestCapture::Save(name, capture.Target, drawn);
        auto same = 0, other = 0;
        for (const auto& pixel : drawn)
        {
            same += pixel.G > 50 && pixel.G > pixel.R * 1.5f;
            other += pixel.R > 50 && pixel.R > pixel.G;
        }
        AddInfo(FString::Printf(TEXT("%s: %d green and %d red pixels"), name, same, other));
        TestTrue(*(label + TEXT(" has the numbers of Core, live and baked")), same > 1000 && other == 0);
        component->Stop();
    }
    // #410: a ball that is red where Fresnel is above 0.4. How much of it is red follows from the camera (Tests/FresnelFixture.cs); from
    // its middle every back face is looked at straight.
    auto ball = TArray<uint8>{};
    struct FBallView
    {
        const TCHAR* Name;
        double Distance;
        float Red;
    };
    // #356: the balls with textures are green everywhere while the material reads the right picture from each of 5 or 12 textures.
    for (const TCHAR* angleBall : {TEXT("FresnelBall"), TEXT("TexturesBall5"), TEXT("TexturesBall12")})
    {
        auto* ballPackage = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(*(FString(angleBall) + TEXT(" loads")), FFileHelper::LoadFileToArray(ball, *FPaths::Combine(fixtures, FString(angleBall) + TEXT(".lfxp"))) &&
                ballPackage->SetPackageBytes(ball) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        if (FString(angleBall).StartsWith(TEXT("Textures")) && !LiberaTestRenderer::GpuParts()) GiveTexturesFiles(*this, angleBall, ball, *ballPackage);
        component->Package = ballPackage;
        TestEqual(*(FString(angleBall) + TEXT(" starts")), component->Play(), ELiberaRuntimeResult::Ok);
        if (!WaitForShaderCompilation(*this, *(FString(angleBall) + TEXT(" materials"))))
        {
            return false;
        }
        for (auto frame = 0; frame < 5; ++frame)
        {
            StepFrame(*world, *component, .02f);
            FPlatformProcess::Sleep(.01f);
        }
        for (const auto& view : {FBallView{TEXT("orthographic"), 500, .36f}, FBallView{TEXT("perspective"), 150, .503f}, FBallView{TEXT("inside"), 0, 0}})
        {
            const auto label = FString(angleBall) + TEXT("-") + view.Name;
            capture.Component->ProjectionType = view.Distance == 500 ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
            capture.Component->OrthoWidth = 300;
            capture.Component->FOVAngle = 100;
            capture.Actor->SetActorLocationAndRotation(FVector(-view.Distance, 0, 0), FRotator::ZeroRotator);
            auto drawn = TArray<FColor>{};
            TestTrue(*(label + TEXT(" is captured")), CapturePixels(*world, capture, drawn));
            SavePixels(output, *(label + TEXT(".png")), drawn);
            LiberaTestCapture::Save(*label, capture.Target, drawn);
            auto green = 0, red = 0;
            for (const auto& pixel : drawn)
            {
                red += pixel.R > 50 && pixel.R > pixel.G;
                green += pixel.G > 50 && pixel.G >= pixel.R;
            }
            const auto wanted = FString(angleBall) == TEXT("FresnelBall") ? view.Red : 0.0f;
            const auto part = red / static_cast<float>(FMath::Max(red + green, 1));
            AddInfo(FString::Printf(TEXT("%s: %d green and %d red pixels, part %f"), *label, green, red, part));
            TestTrue(*(label + TEXT(" is as red as its angles say")), red + green > 5000 && FMath::Abs(part - wanted) < .02f);
        }
        component->Stop();
    }
    // #490: the same ball, red, green and blue where the X, Y and Z of its normal in LIBERA's axes of the world are above 0.3. The colour that a pixel must
    // have follows from where its ray meets the ball. Turning or mirroring the owner changes nothing; from inside one sees the other side.
    // SurfaceNormalBallCamera has the axes of the camera that draws: right and up in the picture, and towards the viewer.
    // BentNormalBall has a picture in the Normal slot of its material that leans by (0.6, 0.3) along U and V, BentNormalBallWorld a direction in the world: its
    // own normal as LIBERA's (y, z, x). A normal that would point away from the camera stops at the rim.
    struct FNormalView
    {
        const TCHAR* Name;
        FVector Eye;
        double Angle; // 0: orthographic
        bool Turned;
        double Mirror;
        bool SameFrame = false; // as the view before it
    };
    const auto aslant = FVector(180, 160, 120);
    for (const TCHAR* ballName : {TEXT("SurfaceNormalBall"), TEXT("SurfaceNormalBallCamera"), TEXT("BentNormalBall"), TEXT("BentNormalBallWorld")})
    {
        const auto ofCamera = FString(ballName).EndsWith(TEXT("Camera"));
        auto* normalPackage = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestTrue(*FString::Printf(TEXT("%s loads"), ballName), FFileHelper::LoadFileToArray(ball, *FPaths::Combine(fixtures, FString(ballName) + TEXT(".lfxp"))) &&
                normalPackage->SetPackageBytes(ball) == ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        component->Package = normalPackage;
        TestEqual(*FString::Printf(TEXT("%s starts"), ballName), component->Play(), ELiberaRuntimeResult::Ok);
        if (!WaitForShaderCompilation(*this, ballName))
        {
            return false;
        }
        for (const auto& view : {FNormalView{TEXT("front"), FVector(-300, 0, 0), 60, false, 1}, FNormalView{TEXT("aslant"), aslant, 60, false, 1},
                 FNormalView{TEXT("turned"), aslant, 60, true, 1}, FNormalView{TEXT("mirrored"), aslant, 60, true, -1},
                 FNormalView{TEXT("orthographic"), aslant, 0, true, 1}, FNormalView{TEXT("inside"), FVector(-.3, 0, 0), 100, true, 1},
                 FNormalView{TEXT("first camera"), FVector(-300, 0, 0), 60, true, 1}, FNormalView{TEXT("second camera"), aslant, 60, true, 1, true}})
        {
            const auto label = FString(ballName) + TEXT("-") + view.Name;
            actor->SetActorTransform(FTransform(view.Turned ? FRotator(20, 40, 30) : FRotator::ZeroRotator, FVector::ZeroVector, FVector(view.Mirror, 1, 1)));
            for (auto frame = 0; frame < 5 && !view.SameFrame; ++frame)
            {
                StepFrame(*world, *component, .02f);
                FPlatformProcess::Sleep(.01f);
            }
            const auto look = (-view.Eye).Rotation();
            capture.Component->ProjectionType = view.Angle == 0 ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
            capture.Component->OrthoWidth = 300;
            capture.Component->FOVAngle = view.Angle == 0 ? 90 : view.Angle;
            capture.Actor->SetActorLocationAndRotation(view.Eye, look);
            auto drawn = TArray<FColor>{};
            TestTrue(*(label + TEXT(" is captured")), CapturePixels(*world, capture, drawn));
            SavePixels(output, *(label + TEXT(".png")), drawn);
            LiberaTestCapture::Save(*label, capture.Target, drawn);
            const auto width = static_cast<int32>(capture.Target->SizeX);
            const auto axes = FRotationMatrix(look);
            const auto wide = view.Angle == 0 ? 150.0 : FMath::Tan(FMath::DegreesToRadians(view.Angle / 2));
            auto right = 0, wrong = 0;
            for (auto index = 0; index < drawn.Num(); index += 3)
            {
                const auto half = width / 2.0;
                const auto across = (index % width + .5 - half) / half * wide;
                const auto up = (capture.Target->SizeY / 2.0 - (index / width + .5)) / half * wide;
                const auto aside = axes.GetUnitAxis(EAxis::Y) * across + axes.GetUnitAxis(EAxis::Z) * up;
                const auto forward = axes.GetUnitAxis(EAxis::X);
                const auto from = (view.Angle == 0 ? view.Eye + aside : view.Eye) / 100;
                const auto along = view.Angle == 0 ? forward : (forward + aside).GetSafeNormal();
                const auto middle = from.Dot(along);
                const auto inside = from.Size() < .5;
                const auto rootSquare = middle * middle - from.SizeSquared() + 1;
                if (rootSquare < .05) // beside the ball, or at its rim
                {
                    continue;
                }
                auto normal = (from + along * (-middle + (inside ? 1 : -1) * FMath::Sqrt(rootSquare))) * (inside ? -1 : 1);
                if (FString(ballName).StartsWith(TEXT("Bent")))
                {
                    const auto& owner = actor->GetActorTransform();
                    const auto place = owner.InverseTransformPosition(normal * (inside ? -1 : 1));
                    if (FMath::Abs(place.Z) > .9) // U has no way at the poles
                    {
                        continue;
                    }
                    if (FString(ballName) == TEXT("BentNormalBall"))
                    {
                        // The ways of U and V on the ball that Core makes, at this place in the owner's own axes.
                        const auto alongU = owner.TransformVector(FVector(place.Y, -place.X, 0)).GetSafeNormal();
                        const auto alongV = owner.TransformVector(FVector(0, 0, 1) - place * place.Z).GetSafeNormal();
                        normal = normal * .7416 + alongU * .6 + alongV * .3;
                    }
                    else
                    {
                        normal = FVector(normal.Y, normal.Z, normal.X); // LIBERA's X, Y, Z are Unreal's Y, Z, X
                    }
                    const auto away = FMath::Min(normal.Dot(-along), 0.0);
                    normal += along * away;
                    if (normal.Size() < .15) // looks straight away: every way to the rim is as good
                    {
                        continue;
                    }
                    normal.Normalize();
                }
                if (ofCamera)
                {
                    normal = FVector(-normal.Dot(forward), normal.Dot(axes.GetUnitAxis(EAxis::Y)), normal.Dot(axes.GetUnitAxis(EAxis::Z)));
                }
                if (FMath::Abs(normal.X - .3) < .04 || FMath::Abs(normal.Y - .3) < .04 || FMath::Abs(normal.Z - .3) < .04)
                {
                    continue;
                }
                const auto& pixel = drawn[index];
                const auto same = pixel.R > 100 == normal.Y > .3 && pixel.G > 100 == normal.Z > .3 && pixel.B > 100 == normal.X > .3; // LIBERA's X, Y, Z
                ++(same ? right : wrong);
            }
            AddInfo(FString::Printf(TEXT("%s: %d right and %d wrong pixels"), *label, right, wrong));
            TestTrue(*(label + TEXT(" has the right directions")), right > 1000 && wrong == 0);
        }
        component->Stop();
    }
    return !HasAnyErrors();
}

#endif
