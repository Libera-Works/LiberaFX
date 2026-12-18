// #285 stage 2: a CPU Model Renderer on the engine Cube (model-draw/Cube.lfxp) draws as instances, the Render Graph colour
// in PerInstanceCustomData 0-3. On the GPU chain (Libera.CpuModels.Gpu 1) and the CPU path (0) the instances (read back
// for inspection) and the rendered pixels must agree. A material without "Used with Instanced Static Meshes" is not
// drawn: nothing renders, the statistics name the material and the fix, and the plugin never sets the flag.
#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "AssetCompilingManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "LiberaTestCapture.h"

// Unlit; emissive = PerInstanceCustomData 0-2 (the Render Graph colour). The "Color" parameter the graph also drives is
// present but unused. flagged: the test's own material carries the instanced usage, as the engine's own instanced
// components give it on first use (the plugin never sets it on any material).
static UMaterial* NewRouteMaterial(UObject* outer, bool flagged)
{
    auto material = NewObject<UMaterial>(outer, NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    auto color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::White;
    material->GetExpressionCollection().AddExpression(color);
    auto custom = NewObject<UMaterialExpressionPerInstanceCustomData3Vector>(material);
    custom->DataIndex = 0;
    material->GetExpressionCollection().AddExpression(custom);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, custom);
    material->PostEditChange();
    if (flagged) material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    return material;
}

struct FLiberaCpuModelRouteResult
{
    FString Route;
    TArray<FTransform> Transforms;
    FLinearColor Center = FLinearColor::Black;
    bool bFlagKept = false;
    TArray<FString> NotDrawn;
};

static bool RunCpuModelRoute(FAutomationTestBase& test, const TArray<uint8>& bytes, UStaticMesh* cube, bool flagged,
    bool gpu, FLiberaCpuModelRouteResult& result)
{
    auto* cvar = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.CpuModels.Gpu"));
    if (!test.TestNotNull(TEXT("Libera.CpuModels.Gpu"), cvar)) return false;
    const auto previous = cvar->GetInt();
    cvar->Set(gpu ? 1 : 0, ECVF_SetByCode);
    ON_SCOPE_EXIT { cvar->Set(previous, ECVF_SetByCode); };
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    component->EffectAxes = FIntVector(1, 2, 3);
    component->HostUnitsPerMetre = 1;
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!test.TestEqual(TEXT("Cube package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    component->Package = asset;
    auto material = NewRouteMaterial(actor, flagged);
    auto detail = FString{};
    if (!test.TestTrue(*FString::Printf(TEXT("Cube override: %s"), *detail), asset->SetResourceOverride(
        TEXT("/Game/LiberaFxSamples/Cube.Cube"), ELiberaPackageResourceKind::Model, cube, detail))) return false;
    component->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
    if (!test.TestEqual(*FString::Printf(TEXT("Cube plays: %s"), *component->LastError), component->Play(),
        ELiberaRuntimeResult::Ok)) return false;
    component->TickComponent(0, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0);
    FlushRenderingCommands();
    auto draws = TArray<FLiberaNativeDrawInfo>{};
    component->GetNativeDraws(draws);
    if (flagged && !test.TestTrue(TEXT("Model draws"), !draws.IsEmpty())) return false;
    result.Route = draws.IsEmpty() ? FString(TEXT("not-drawn")) : draws[0].Route;
    auto statistics = FLiberaEffectStatistics{};
    component->GetEffectStatistics(statistics);
    result.NotDrawn = statistics.NotDrawn;
    for (const auto& draw : draws) result.Transforms.Add(draw.WorldTransform);
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    auto capture = world->SpawnActor<ASceneCapture2D>();
    auto camera = capture->GetCaptureComponent2D();
    auto target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(128, 128, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    camera->TextureTarget = target;
    camera->bCaptureEveryFrame = false;
    camera->bCaptureOnMovement = false;
    camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    camera->ShowFlags.SetTemporalAA(false);
    camera->ShowFlags.SetFog(false);
    camera->ShowFlags.SetAtmosphere(false);
    const auto viewLocation = FVector(-300, -400, 200);
    capture->SetActorLocation(viewLocation);
    capture->SetActorRotation((-viewLocation).Rotation());
    auto pixels = TArray<FFloat16Color>{};
    // The first route of a run waits for the instanced vertex factory's shaders of the new material.
    const auto deadline = FPlatformTime::Seconds() + (flagged ? 60 : 2);
    do
    {
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
        // Each frame rebuilds the draw (the GPU routes write their instances in the frame's render commands).
        component->TickComponent(0, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        camera->CaptureScene();
        FlushRenderingCommands();
        if (target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) && pixels.Num() == 128 * 128 &&
            pixels[64 * 128 + 64].R.GetFloat() + pixels[64 * 128 + 64].G.GetFloat() + pixels[64 * 128 + 64].B.GetFloat() > 0.05f)
            break;
        FPlatformProcess::Sleep(0.01f);
    } while (FPlatformTime::Seconds() < deadline);
    LiberaTestCapture::Save(*FString::Printf(TEXT("%s-%s"), flagged ? TEXT("instanced") : TEXT("unflagged"),
        gpu ? TEXT("gpu") : TEXT("cpu")), target, pixels);
    if (!test.TestEqual(TEXT("Camera pixels"), pixels.Num(), 128 * 128)) return false;
    const auto& center = pixels[64 * 128 + 64];
    result.Center = FLinearColor(center.R.GetFloat(), center.G.GetFloat(), center.B.GetFloat(), 1);
    result.bFlagKept = material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) == flagged;
    component->ForceTerminate();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuModelRouteTest, "Libera.Editor.ModelDraw.CpuModelRoutes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuModelRouteTest::RunTest(const FString& parameters)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaModelDrawFixture="), directory) || FPaths::IsRelative(directory))
    {
        AddError(TEXT("Supply -LiberaModelDrawFixture=<absolute compiler-produced fixture directory>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Cube package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("Cube.lfxp")))))
        return false;
    auto cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Engine Cube"), cube)) return false;
    FLiberaCpuModelRouteResult routes[4];
    const TCHAR* names[4]{TEXT("instanced-gpu"), TEXT("instanced-cpu"), TEXT("not-drawn (gpu)"), TEXT("not-drawn (cpu)")};
    for (auto index = 0; index < 4; ++index)
    {
        const auto flagged = index < 2;
        const auto gpu = index % 2 == 0;
        if (!RunCpuModelRoute(*this, bytes, cube, flagged, gpu, routes[index])) return false;
        const auto& route = routes[index];
        TestEqual(TEXT("Route"), route.Route, flagged ? FString(names[index]) : FString(TEXT("not-drawn")));
        TestTrue(*FString::Printf(TEXT("%s keeps the material's usage flag"), names[index]), route.bFlagKept);
        const auto lit = route.Center.R + route.Center.G + route.Center.B;
        if (flagged)
        {
            // The Render Graph colour reaches the material as PerInstanceCustomData.
            TestTrue(*FString::Printf(TEXT("%s draws its colour (%s)"), names[index], *route.Center.ToString()), lit > 0.05f);
            TestTrue(*FString::Printf(TEXT("%s reports nothing undrawn"), names[index]), route.NotDrawn.IsEmpty());
            continue;
        }
        TestTrue(*FString::Printf(TEXT("%s draws nothing (%s)"), names[index], *route.Center.ToString()), lit < 0.01f);
        TestTrue(*FString::Printf(TEXT("%s names the material and the fix in the statistics (%s)"), names[index],
            *FString::Join(route.NotDrawn, TEXT(" | "))), route.NotDrawn.Num() == 1 &&
            route.NotDrawn[0].Contains(TEXT("Used with Instanced Static Meshes")) && route.NotDrawn[0].Contains(TEXT("/")));
    }
    const auto& gpu = routes[0];
    const auto& cpu = routes[1];
    if (TestEqual(TEXT("Instances"), gpu.Transforms.Num(), cpu.Transforms.Num()))
        for (auto index = 0; index < gpu.Transforms.Num(); ++index)
            TestTrue(*FString::Printf(TEXT("Instance %d matches the CPU path"), index),
                gpu.Transforms[index].ToMatrixWithScale().Equals(cpu.Transforms[index].ToMatrixWithScale(), 1e-3));
    TestTrue(*FString::Printf(TEXT("The GPU pixel matches the CPU path (%s vs %s)"), *gpu.Center.ToString(),
        *cpu.Center.ToString()), gpu.Center.Equals(cpu.Center, 0.02f));
    return true;
}
#endif
