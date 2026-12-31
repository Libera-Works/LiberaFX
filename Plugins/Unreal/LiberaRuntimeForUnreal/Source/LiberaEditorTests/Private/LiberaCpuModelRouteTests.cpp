// #285 stage 2: a CPU Model Renderer on the engine Cube (model-draw/Cube.lfxp) draws as instances, the Render Graph colour
// in PerInstanceCustomData 0-3. On the GPU chain (Libera.CpuModels.Gpu 1) and the CPU path (0) the instances (read back
// for inspection) and the rendered pixels must agree. A material without "Used with Instanced Static Meshes": in the
// editor LIBERA FX sets the flag (one log line names the material) and the model draws; with the editor setting off
// (Libera.InstancedUsage.EditorSet 0, the path a cooked game takes) it is not drawn, the statistics name the material
// and the fix, and the flag stays unset.
#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaPackageResources.h"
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
#include "Misc/OutputDevice.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "TextureResource.h"

// Unlit; emissive = PerInstanceCustomData 0-2 (the Render Graph colour). The "Color" parameter the graph also drives is
// present but unused. flagged: the test's own material carries the instanced usage before the effect uses it.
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

// The three cases: the material already flagged; unflagged with the editor setting it; unflagged with the editor
// setting off (what a cooked game does).
enum class ELiberaRouteMaterial { Flagged, EditorSets, Refused };

// Counts the log lines that contain a text (the editor's "LIBERA FX set ... on <material>" line).
struct FLiberaLogCounter final : FOutputDevice
{
    FString Needle;
    int32 Count = 0;
    void Serialize(const TCHAR* text, ELogVerbosity::Type, const FName&) override
    {
        if (FString(text).Contains(Needle)) ++Count;
    }
};

struct FLiberaCpuModelRouteResult
{
    FString Route;
    TArray<FTransform> Transforms;
    FLinearColor Center = FLinearColor::Black;
    bool bFlagged = false;
    int32 SetLines = 0;
    TArray<FString> NotDrawn;
};

static bool RunCpuModelRoute(FAutomationTestBase& test, const TArray<uint8>& bytes, UStaticMesh* cube,
    ELiberaRouteMaterial mode, bool gpu, FLiberaCpuModelRouteResult& result)
{
    const auto flagged = mode == ELiberaRouteMaterial::Flagged;
    const auto drawn = mode != ELiberaRouteMaterial::Refused;
    auto* editorSet = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.InstancedUsage.EditorSet"));
    if (!test.TestNotNull(TEXT("Libera.InstancedUsage.EditorSet"), editorSet)) return false;
    const auto previousEditorSet = editorSet->GetInt();
    editorSet->Set(mode == ELiberaRouteMaterial::Refused ? 0 : 1, ECVF_SetByCode);
    ON_SCOPE_EXIT { editorSet->Set(previousEditorSet, ECVF_SetByCode); };
    auto counter = FLiberaLogCounter{};
    counter.Needle = TEXT("LIBERA FX set \"Used with Instanced Static Meshes\"");
    GLog->AddOutputDevice(&counter);
    ON_SCOPE_EXIT { GLog->RemoveOutputDevice(&counter); };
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
        LiberaTestWorld::Destroy(world);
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
    if (!test.TestTrue(*FString::Printf(TEXT("Cube override: %s"), *detail), FLiberaPackageResources::SetOverride(*asset, TEXT("/Game/LiberaFxSamples/Cube.Cube"), ELiberaPackageResourceKind::Model, cube, detail))) return false;
    component->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
    if (!test.TestEqual(*FString::Printf(TEXT("Cube plays: %s"), *component->LastError), component->Play(),
        ELiberaRuntimeResult::Ok)) return false;
    component->TickComponent(0, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0);
    FlushRenderingCommands();
    auto draws = TArray<FLiberaNativeDrawInfo>{};
    component->GetNativeDraws(draws);
    if (drawn && !test.TestTrue(TEXT("Model draws"), !draws.IsEmpty())) return false;
    result.Route = draws.IsEmpty() ? FString(TEXT("not-drawn")) : draws[0].Route;
    auto statistics = FLiberaEffectStatistics{};
    component->GetStatistics(statistics);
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
    const auto deadline = FPlatformTime::Seconds() + (drawn ? 60 : 2);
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
    LiberaTestCapture::Save(*FString::Printf(TEXT("%s-%s"), flagged ? TEXT("instanced")
        : drawn ? TEXT("editor-set") : TEXT("unflagged"),
        gpu ? TEXT("gpu") : TEXT("cpu")), target, pixels);
    if (!test.TestEqual(TEXT("Camera pixels"), pixels.Num(), 128 * 128)) return false;
    const auto& center = pixels[64 * 128 + 64];
    result.Center = FLinearColor(center.R.GetFloat(), center.G.GetFloat(), center.B.GetFloat(), 1);
    result.bFlagged = material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes);
    GLog->Flush();
    result.SetLines = counter.Count;
    component->Stop();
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
    FLiberaCpuModelRouteResult routes[6];
    const TCHAR* names[6]{TEXT("instanced-gpu"), TEXT("instanced-cpu"), TEXT("editor sets the flag (gpu)"),
        TEXT("editor sets the flag (cpu)"), TEXT("not-drawn (gpu)"), TEXT("not-drawn (cpu)")};
    const ELiberaRouteMaterial modes[3]{ELiberaRouteMaterial::Flagged, ELiberaRouteMaterial::EditorSets,
        ELiberaRouteMaterial::Refused};
    for (auto index = 0; index < 6; ++index)
    {
        const auto mode = modes[index / 2];
        const auto gpu = index % 2 == 0;
        if (!RunCpuModelRoute(*this, bytes, cube, mode, gpu, routes[index])) return false;
        const auto& route = routes[index];
        const auto lit = route.Center.R + route.Center.G + route.Center.B;
        if (mode != ELiberaRouteMaterial::Refused)
        {
            TestEqual(TEXT("Route"), route.Route, FString(gpu ? TEXT("instanced-gpu") : TEXT("instanced-cpu")));
            TestTrue(*FString::Printf(TEXT("%s: the material has the usage flag"), names[index]), route.bFlagged);
            // Exactly one log line names the material the editor changed; none when it was already flagged.
            TestEqual(*FString::Printf(TEXT("%s: editor log lines"), names[index]), route.SetLines,
                mode == ELiberaRouteMaterial::EditorSets ? 1 : 0);
            // The Render Graph colour reaches the material as PerInstanceCustomData.
            TestTrue(*FString::Printf(TEXT("%s draws its colour (%s)"), names[index], *route.Center.ToString()), lit > 0.05f);
            TestTrue(*FString::Printf(TEXT("%s reports nothing undrawn"), names[index]), route.NotDrawn.IsEmpty());
            continue;
        }
        TestEqual(TEXT("Route"), route.Route, FString(TEXT("not-drawn")));
        TestFalse(*FString::Printf(TEXT("%s leaves the flag unset"), names[index]), route.bFlagged);
        TestEqual(*FString::Printf(TEXT("%s: editor log lines"), names[index]), route.SetLines, 0);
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
