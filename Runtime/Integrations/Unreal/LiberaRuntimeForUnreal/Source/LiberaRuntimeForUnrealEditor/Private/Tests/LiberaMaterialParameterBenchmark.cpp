// #300 (docs/design/shared-materials.md, section 9) the cost of named material parameters: ms per frame (effects tick, the
// scene capture renders, the render thread finishes) and draw calls of 200 CPU sprite or model effects and 50 GPU ones of one
// template, without parameters (plain-*.lfxp) and with them (parameters-*.lfxp: 12 to 28 more floats per instance, read by the
// material). The plain cases also run on a build from before #300's parameters (copy this file there): they must cost the same.
// Reports only: one untimed process first (a fresh build is slow), then a quiet machine (the measure lock) and a real RHI.
//   -LiberaMaterialParameterFixtures=<regen output>/material-parameters
#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#if __has_include("MaterialExpressionLiberaParameter.h")
#include "MaterialExpressionLiberaParameter.h"
#define LIBERA_BENCHMARK_PARAMETERS 1
#else
#define LIBERA_BENCHMARK_PARAMETERS 0
#endif
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHIStats.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/StrongObjectPtr.h"

namespace LiberaMaterialParameterBenchmark
{
struct FCase { const TCHAR* Name; int32 Count; bool bParameters; };
const FCase kLbCases[]{{TEXT("plain-cpu-sprite"), 200, false}, {TEXT("parameters-cpu-sprite"), 200, true},
    {TEXT("plain-cpu-model"), 200, false}, {TEXT("parameters-cpu-model"), 200, true},
    {TEXT("plain-gpu-sprite"), 50, false}, {TEXT("parameters-gpu-sprite"), 50, true},
    {TEXT("plain-gpu-model"), 50, false}, {TEXT("parameters-gpu-model"), 50, true}};
// A particle a second lives 4 s: after 270 frames the number alive no longer grows.
constexpr int32 kLbWarm = 270, kLbFrames = 240;

// The plain cases' material reads nothing per instance; the parameter cases' shows Glow plus Rim.
UMaterial* Material(bool parameters)
{
    auto* material = NewObject<UMaterial>();
    material->SetShadingModel(MSM_Unlit);
    auto* data = material->GetEditorOnlyData();
#if LIBERA_BENCHMARK_PARAMETERS
    if (parameters)
    {
        auto* node = NewObject<UMaterialExpressionLiberaParameter>(material);
        node->Parameter = TEXT("studio.params/Glow");
        material->GetExpressionCollection().AddExpression(node);
        data->EmissiveColor.Connect(0, node);
        data->EmissiveColor.SetMask(1, 1, 1, 1, 0);
    }
    else
#endif
    {
        auto* colour = NewObject<UMaterialExpressionVectorParameter>(material);
        colour->ParameterName = TEXT("Color");
        colour->DefaultValue = FLinearColor(0.5f, 0.25f, 0, 1);
        material->GetExpressionCollection().AddExpression(colour);
        data->EmissiveColor.Expression = colour;
    }
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    material->PostEditChange();
    return material;
}

class FRun final : public IAutomationLatentCommand
{
public:
    FRun(FAutomationTestBase& test, FString root) : Test(test), Root(MoveTemp(root)) {}
    bool Update() override
    {
        while (!World && Case < int32(UE_ARRAY_COUNT(kLbCases)) && kLbCases[Case].bParameters && !LIBERA_BENCHMARK_PARAMETERS) ++Case;
        if (Case >= int32(UE_ARRAY_COUNT(kLbCases))) return true;
        if (!World && !Begin()) return true;
        while (Effects.Num() < kLbCases[Case].Count)
            if (!Add()) { End(); return true; }
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) GShaderCompilingManager->FinishAllCompilation();
        const auto start = FPlatformTime::Seconds();
        World->TimeSeconds += 1.0 / 60;
        for (auto* effect : Effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
        World->SendAllEndOfFrameUpdates();
        View->CaptureScene();
        FlushRenderingCommands();
        if (++Frame > kLbWarm) { Times.Add((FPlatformTime::Seconds() - start) * 1000); Draws += GNumDrawCallsRHI[0]; }
        if (Frame < kLbWarm + kLbFrames) return false;
        Times.Sort();
        auto sum = 0.0;
        for (const auto value : Times) sum += value;
        Test.AddInfo(FString::Printf(TEXT("LIBERA-MEASURE %s x %d: %.3f ms per frame (median %.3f), %.1f draw calls"), kLbCases[Case].Name,
            kLbCases[Case].Count, sum / Times.Num(), Times[Times.Num() / 2], double(Draws) / kLbFrames));
        End();
        return ++Case >= int32(UE_ARRAY_COUNT(kLbCases));
    }

private:
    bool Begin()
    {
        TArray<uint8> bytes;
        const auto file = FString(kLbCases[Case].Name) + TEXT(".lfxp");
        Package.Reset(NewObject<ULiberaSpawnableAsset>());
        if (!Test.TestTrue(*(TEXT("Read ") + file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(Root, file))) ||
            !Test.TestEqual(*(TEXT("Accept ") + file), Package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        Shown.Reset(Material(kLbCases[Case].bParameters));
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        const auto eye = FVector(-3000, 0, 2000);
        const auto look = FRotator(-25, 0, 0);
        auto* actor = World->SpawnActor<AActor>();
        Camera = NewObject<UCameraComponent>(actor);
        actor->SetRootComponent(Camera);
        Camera->RegisterComponent();
        Camera->SetWorldLocationAndRotation(eye, look);
        View = World->SpawnActor<ASceneCapture2D>(eye, look)->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(View);
        target->InitCustomFormat(576, 324, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        View->TextureTarget = target;
        View->bCaptureEveryFrame = false;
        View->bCaptureOnMovement = false;
        View->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
        Frame = 0; Draws = 0; Times.Reset();
        return true;
    }
    bool Add()
    {
        const auto index = Effects.Num();
        const auto side = FMath::CeilToInt32(FMath::Sqrt(double(kLbCases[Case].Count)));
        auto* actor = World->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(FVector((index / side) * 150.0, (index % side - side / 2.0) * 150.0, 0));
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = Package.Get();
        effect->EffectCameraOverride = Camera;
        effect->AssetBindings.Add({TEXT("/Game/LiberaTests/M_Parameters"), Shown.Get()});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        Effects.Add(effect);
        const auto played = effect->Play();
        return Test.TestEqual(*FString::Printf(TEXT("Play %s: %s"), kLbCases[Case].Name, *effect->LastError), played, ELiberaRuntimeResult::Ok);
    }
    void End()
    {
        for (auto* effect : Effects) effect->Stop();
        Effects.Reset();
        FlushRenderingCommands();
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        World = nullptr;
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    }
    FAutomationTestBase& Test;
    FString Root;
    int32 Case = 0, Frame = 0;
    uint64 Draws = 0;
    TArray<double> Times;
    UWorld* World = nullptr;
    UCameraComponent* Camera = nullptr;
    USceneCaptureComponent2D* View = nullptr;
    TArray<ULiberaSpawnableComponent*> Effects;
    TStrongObjectPtr<ULiberaSpawnableAsset> Package;
    TStrongObjectPtr<UMaterial> Shown;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialParameterBenchmark, "Libera.Runtime.Benchmark.MaterialParameters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)
bool FLiberaMaterialParameterBenchmark::RunTest(const FString&)
{
    FString directory;
    if (GUsingNullRHI || !FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
    {
        AddWarning(TEXT("Needs a real RHI and -LiberaMaterialParameterFixtures=<dir>."));
        return true;
    }
    // The effects' parameters need the project's shader file; a file that is there stays.
    const auto project = FPaths::Combine(FPaths::ProjectDir(), TEXT("LiberaFx/Shaders/studio.ush"));
    FString text;
    if (!FPaths::FileExists(project) && FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, TEXT("unreal/studio.ush"))))
        FFileHelper::SaveStringToFile(text, *project, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    ADD_LATENT_AUTOMATION_COMMAND(LiberaMaterialParameterBenchmark::FRun(*this, directory));
    return true;
}
#endif
