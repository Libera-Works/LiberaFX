#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectIterator.h"
#include "LiberaTestShaders.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "TextureResource.h"
#include "UObject/Package.h"

// GPU Model Renderer: engine Cubes at the live GPU particles, written into the GPU Scene by a compute
// pass (no readback) and drawn by engine instancing. A scene capture of the base colour must show them,
// and nothing before the effect plays. Fixture: CommentImageSmokeTests --gpu-model-fixture PATH.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuModelTest, "Libera.Editor.GpuModel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
// #181: the same with a Procedural Model on the Model pin (its default box, white): the scope's model is built into a
// static mesh and instanced; the translucent procedural master shows in the final colour.
// Fixture: CommentImageSmokeTests --gpu-procedural-model-fixture PATH.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuProceduralModelTest, "Libera.Editor.GpuProceduralModel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #181: GPU Ribbon Renderers with a Material on the card's pin (gpu-ribbon-engine / gpu-ribbon-procedural in the
// topology fixtures): an Engine Material (an unlit red one, bound to /Game/LiberaTests/M_RibbonSurface) draws the
// strips as a surface the GPU expands, and a Procedural Material's texture shows on the strips. #378: then ribbon-width-*,
// a white ribbon of Size 0.4 along effect +Y each, are measured in a flat picture: the GPU strip and its surfaces are 0.4 m wide,
// as the CPU ribbon is. #517: attributes-cpu takes its width and its white from custom attributes of red, wider particles.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuRibbonMaterialTest, "Libera.Editor.GpuRibbonMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FGpuCaptureCase
{
    const TCHAR* Argument = nullptr; // -Argument=<absolute .lfxp>, or a folder when File is set
    const TCHAR* File = nullptr;
    ESceneCaptureSource Source = ESceneCaptureSource::SCS_BaseColor;
    FString Key; // an asset binding for the effect, if any
    UObject* Bound = nullptr;
    bool bRed = false; // count red pixels only (the Engine Material) instead of any lit pixel
    double* Width = nullptr; // measure the ribbon: metres that are lit of the line one metre above the origin
};

bool RunGpuModelCapture(FAutomationTestBase& test, const FGpuCaptureCase& use)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), use.Argument, source) || FPaths::IsRelative(source))
    {
        test.AddError(FString::Printf(TEXT("Supply -%s<absolute path>."), use.Argument));
        return false;
    }
    if (use.File) source = FPaths::Combine(source, use.File);
    auto bytes = TArray<uint8>{};
    if (!test.TestTrue(TEXT("GPU model fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto capture = world->SpawnActor<ASceneCapture2D>();
    auto camera = capture->GetCaptureComponent2D();
    auto target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(256, 256, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    camera->TextureTarget = target;
    camera->bCaptureEveryFrame = false;
    camera->bCaptureOnMovement = false;
    // Base colour needs no light: the Cube's material shows wherever an instance is drawn (a translucent material
    // shows in the final colour instead).
    camera->CaptureSource = use.Source;
    camera->ShowFlags.SetTemporalAA(false);
    camera->ShowFlags.SetFog(false);
    camera->ShowFlags.SetAtmosphere(false);
    const auto viewLocation = FVector(-1500, 0, use.Width ? 100 : 300);
    capture->SetActorLocation(viewLocation);
    capture->SetActorRotation((FVector(0, 0, 100) - viewLocation).Rotation());
    if (use.Width)
    {
        camera->ProjectionType = ECameraProjectionMode::Orthographic;
        camera->OrthoWidth = 400;
        camera->ShowFlags.SetAntiAliasing(false);
        camera->ShowFlags.SetBloom(false);
        camera->ShowFlags.SetEyeAdaptation(false);
    }
    auto line = 0; // lit pixels of the picture's middle line
    auto pixels = TArray<FFloat16Color>{};
    const auto covered = [&](int32& count) -> bool
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        camera->CaptureScene();
        FlushRenderingCommands();
        if (!target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) || pixels.Num() != 256 * 256) return false;
        count = 0;
        for (const auto& pixel : pixels)
            count += use.bRed ? pixel.R.GetFloat() > 0.5f && pixel.G.GetFloat() < 0.2f && pixel.B.GetFloat() < 0.2f
                : pixel.R.GetFloat() + pixel.G.GetFloat() + pixel.B.GetFloat() > 0.05f;
        line = 0;
        for (auto x = 0; x < 256; ++x) line += (use.bRed ? pixels[128 * 256 + x].R : pixels[128 * 256 + x].G).GetFloat() > 0.05f; // only the Engine Material is red
        return true;
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    if (use.Width) // what the CPU ribbon faces
    {
        auto* eye = NewObject<UCameraComponent>(actor);
        eye->RegisterComponent();
        eye->SetWorldLocationAndRotation(capture->GetActorLocation(), capture->GetActorRotation());
        component->EffectCameraOverride = eye;
    }
    if (use.Bound) component->AssetBindings.Add({use.Key, use.Bound});
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!test.TestEqual(TEXT("GPU model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    auto before = 0;
    if (!test.TestTrue(TEXT("Capture before play"), covered(before)) ||
        !test.TestEqual(TEXT("Nothing is drawn before play"), before, 0))
        return false;
    if (!test.TestEqual(*FString::Printf(TEXT("GPU model effect plays: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    auto after = 0;
    auto ticks = 0;
    auto deadline = FPlatformTime::Seconds() + 30;
    do
    {
        ++ticks;
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0.1f);
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        if (!LiberaTestShaders::Wait()) return false;
        if (!test.TestTrue(*FString::Printf(TEXT("Capture while playing: %s"), *component->LastError), covered(after)))
            return false;
        // A ribbon that is measured needs particles above and below the line, and its material compiled.
        if (after > 50 && (!use.Width || (ticks >= 30 && line > 0 && !(GShaderCompilingManager && GShaderCompilingManager->IsCompiling())))) break;
        // The 30 s are for the effect, not for its shaders (#543).
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) deadline = FPlatformTime::Seconds() + 30;
        FPlatformProcess::Sleep(0.01f);
    } while (FPlatformTime::Seconds() < deadline);
    LiberaTestCapture::Save(FPaths::GetBaseFilename(source), target, pixels); // a picture for each package
    if (!test.TestTrue(*FString::Printf(TEXT("GPU particles draw their models (%d covered pixels): %s"), after,
            *component->LastError), after > 50))
        return false;
    test.AddInfo(FString::Printf(TEXT("GPU model coverage: %d pixels"), after));
    if (use.Width) *use.Width = line * 4.0 / 256;
    component->Stop();
    return true;
}
}

bool FLiberaGpuModelTest::RunTest(const FString& parameters)
{
    return RunGpuModelCapture(*this, {TEXT("LiberaGpuModelFixture=")});
}

bool FLiberaGpuProceduralModelTest::RunTest(const FString& parameters)
{
    return RunGpuModelCapture(*this, {TEXT("LiberaGpuProceduralModelFixture="), nullptr, ESceneCaptureSource::SCS_FinalColorLDR});
}

bool FLiberaGpuRibbonMaterialTest::RunTest(const FString& parameters)
{
    // An unlit red Engine Material: the surface shows red wherever a strip is drawn.
    auto* red = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    red->SetShadingModel(MSM_Unlit);
    auto* color = NewObject<UMaterialExpressionVectorParameter>(red);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::Red;
    red->GetExpressionCollection().AddExpression(color);
    red->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    red->PostEditChange();
    const auto engine = RunGpuModelCapture(*this, {TEXT("LiberaTopologyFixtures="), TEXT("gpu-ribbon-engine.lfxp"),
        ESceneCaptureSource::SCS_FinalColorLDR, TEXT("/Game/LiberaTests/M_RibbonSurface"), red, true});
    const auto procedural = RunGpuModelCapture(*this, {TEXT("LiberaTopologyFixtures="), TEXT("gpu-ribbon-procedural.lfxp"),
        ESceneCaptureSource::SCS_FinalColorLDR});
    auto same = true;
    auto cpu = 0.0;
    for (const auto* name : {TEXT("cpu"), TEXT("gpu-strip"), TEXT("gpu-engine"), TEXT("gpu-procedural"),
             TEXT("slant-cpu"), TEXT("slant-gpu-strip"), TEXT("slant-gpu-procedural"), TEXT("attributes-cpu")})
    {
        auto width = 0.0;
        // #494: the slanted ones have a Width Direction that shows 0.6 of the width.
        const auto wanted = FStringView(name).StartsWith(TEXT("slant")) ? 0.24 : 0.4;
        const auto file = FString::Printf(TEXT("ribbon-width-%s.lfxp"), name);
        auto use = FGpuCaptureCase{TEXT("LiberaTopologyFixtures="), *file, ESceneCaptureSource::SCS_FinalColorLDR};
        if (file.Contains(TEXT("engine")))
        {
            use.Key = TEXT("/Game/LiberaTests/M_RibbonSurface");
            use.Bound = red;
            use.bRed = true;
        }
        use.Width = &width;
        if (!RunGpuModelCapture(*this, use)) return false;
        if (FStringView(name).EndsWith(TEXT("cpu"))) cpu = width;
        same &= TestTrue(*FString::Printf(TEXT("%s: %.3f m wide, not %.2f; the CPU ribbon %.3f m"), *file, width, wanted, cpu),
            FMath::Abs(width - wanted) < 0.04 && FMath::Abs(width - cpu) < 0.03);
    }
    return engine && procedural && same;
}
// #122: a GPU Model Renderer's Material pin input driven by the graph updates every frame. The fixture draws the
// engine Cube with builtin:unlit-color whose Color = (frac(Time), 0.25, 0.5, 1); the material instance the
// renderer creates must carry that value at two effect times. Fixture: CommentImageSmokeTests
// --driven-model-material-fixture PATH.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuModelDrivenMaterialTest, "Libera.Editor.GpuModelDrivenMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuModelDrivenMaterialTest::RunTest(const FString& parameters)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrivenModelMaterialFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaDrivenModelMaterialFixture=<absolute driven-gpu-model.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Driven GPU model fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    // builtin:unlit-color: an unlit material with a white "Color" vector parameter.
    auto material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    auto color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::White;
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    material->PostEditChange();
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    component->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Driven GPU model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    if (!TestEqual(*FString::Printf(TEXT("Driven GPU model effect plays: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    const auto step = [&](float delta)
    {
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, false);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
    };
    // The renderer's material instance of the bound material (the GPU model's only slot).
    const auto read = [&](FLinearColor& value) -> bool
    {
        auto found = 0;
        for (TObjectIterator<UMaterialInstanceDynamic> it; it; ++it)
        {
            if (it->Parent != material || !IsValid(*it)) continue;
            value = it->K2_GetVectorParameterValue(TEXT("Color"));
            ++found;
        }
        return TestEqual(TEXT("One GPU model material instance of builtin:unlit-color"), found, 1);
    };
    // Effect times 0.3 and 0.7: frac(Time) stays clear of the wrap.
    auto samples = TArray<FLinearColor>{};
    for (const auto delta : {0.3f, 0.4f})
    {
        step(delta);
        if (!TestEqual(*FString::Printf(TEXT("Driven GPU model step: %s"), *component->LastError),
            component->LastResult, ELiberaRuntimeResult::Ok)) return false;
        auto value = FLinearColor{};
        if (!read(value)) return false;
        const auto time = component->GetEffectTime();
        AddInfo(FString::Printf(TEXT("Effect time %.3f (playback %.3f): Color %s"), time, component->GetEffectTime(),
            *value.ToString()));
        TestFalse(TEXT("Color is driven, not the material default"), value.Equals(FLinearColor::White));
        TestTrue(TEXT("Color G/B/A come from the graph"), FMath::IsNearlyEqual(value.G, 0.25f, 1e-4f) &&
            FMath::IsNearlyEqual(value.B, 0.5f, 1e-4f) && FMath::IsNearlyEqual(value.A, 1.0f, 1e-4f));
        TestTrue(*FString::Printf(TEXT("Color R = frac(Time) (%f vs %f)"), value.R, FMath::Frac(time)),
            FMath::IsNearlyEqual(value.R, float(FMath::Frac(time)), 1e-3f));
        samples.Add(value);
    }
    TestTrue(TEXT("Color R updates between frames"), !FMath::IsNearlyEqual(samples[0].R, samples[1].R, 0.05f));
    component->Stop();
    return true;
}
#endif
