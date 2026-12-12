#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "AssetCompilingManager.h"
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

// GPU Model Renderer: engine Cubes at the live GPU particles, written into the GPU Scene by a compute
// pass (no readback) and drawn by engine instancing. A scene capture of the base colour must show them,
// and nothing before the effect plays. Fixture: CommentImageSmokeTests --gpu-model-fixture PATH.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuModelTest, "Libera.Editor.GpuModel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuModelTest::RunTest(const FString& parameters)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaGpuModelFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaGpuModelFixture=<absolute gpu-model.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("GPU model fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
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
    // Base colour needs no light: the Cube's material shows wherever an instance is drawn.
    camera->CaptureSource = ESceneCaptureSource::SCS_BaseColor;
    camera->ShowFlags.SetTemporalAA(false);
    camera->ShowFlags.SetFog(false);
    camera->ShowFlags.SetAtmosphere(false);
    const auto viewLocation = FVector(-1500, 0, 300);
    capture->SetActorLocation(viewLocation);
    capture->SetActorRotation((FVector(0, 0, 100) - viewLocation).Rotation());
    const auto covered = [&](int32& count) -> bool
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        camera->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FFloat16Color>{};
        if (!target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) || pixels.Num() != 256 * 256) return false;
        count = 0;
        for (const auto& pixel : pixels)
            count += pixel.R.GetFloat() + pixel.G.GetFloat() + pixel.B.GetFloat() > 0.05f;
        return true;
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("GPU model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    auto before = 0;
    if (!TestTrue(TEXT("Capture before play"), covered(before)) ||
        !TestEqual(TEXT("Nothing is drawn before play"), before, 0))
        return false;
    if (!TestEqual(*FString::Printf(TEXT("GPU model effect plays: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    auto after = 0;
    const auto deadline = FPlatformTime::Seconds() + 30;
    do
    {
        component->TickComponent(0.1f, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0.1f);
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, false);
        if (!TestTrue(*FString::Printf(TEXT("Capture while playing: %s"), *component->LastError), covered(after)))
            return false;
        if (after > 50) break;
        FPlatformProcess::Sleep(0.01f);
    } while (FPlatformTime::Seconds() < deadline);
    if (!TestTrue(*FString::Printf(TEXT("GPU particles draw engine Cubes (%d covered pixels): %s"), after,
            *component->LastError), after > 50))
        return false;
    AddInfo(FString::Printf(TEXT("GPU model coverage: %d pixels"), after));
    component->Stop();
    return true;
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
        world->DestroyWorld(false);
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
        const auto time = component->LastEvaluatedTimeSeconds;
        AddInfo(FString::Printf(TEXT("Effect time %.3f (playback %.3f): Color %s"), time, component->TimeSeconds,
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
