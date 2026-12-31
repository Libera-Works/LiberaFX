// #300 (docs/design/shared-materials.md, section 9) the cost of named material parameters: ms per frame (effects tick, the
// scene capture renders, the render thread finishes) and draw calls of 200 CPU sprite or model effects and 50 GPU ones of one
// template, without parameters (plain-*.lfxp) and with them (parameters-*.lfxp: 12 to 28 more floats per instance, read by the
// material). The plain cases also run on a build from before #300's parameters (copy this file there): they must cost the same.
// Reports only: one untimed process first (a fresh build is slow), then a quiet machine (the measure lock) and a real RHI.
//   -LiberaTimings                 the times (run-ue-tests.py --timings). Without it every case plays a few frames and only its
//                                  draw calls are printed.
//   -LiberaMaterialParameterFixtures=<regen output>/material-parameters
//   -LiberaMaterialParameterPlain  only the plain cases. Use it on both builds of such a comparison: the older one skips the
//                                  parameter cases, and the CPU models after them then looked 1.4% slower in the newer one.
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
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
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
const TArray<FCase> kLbCases{{TEXT("plain-cpu-sprite"), 200, false}, {TEXT("parameters-cpu-sprite"), 200, true},
    {TEXT("plain-cpu-model"), 200, false}, {TEXT("parameters-cpu-model"), 200, true},
    {TEXT("plain-gpu-sprite"), 50, false}, {TEXT("parameters-gpu-sprite"), 50, true},
    {TEXT("plain-gpu-model"), 50, false}, {TEXT("parameters-gpu-model"), 50, true}};
// A particle a second lives 4 s: after 270 frames the number alive no longer grows.
constexpr int32 kLbWarm = 270, kLbFrames = 240;
// Not timed: past the second Play in frame 4.
constexpr int32 kLbShortWarm = 8, kLbShortFrames = 4;
// The draw call test: each template alone and twelve times. The engine counts a whole frame's draws, the editor's own too, so the
// scene is captured in every other block of frames: the median with the capture less the median without it is what the capture
// draws. The editor's some 900 draws still vary by a few a frame: the capture runs several times a frame, so that they count less.
// The engine's count is of a frame the GPU has finished, so each block's first frames are left out.
const TArray<FCase> kLbDrawCases{{TEXT("plain-cpu-sprite"), 1, false}, {TEXT("plain-cpu-sprite"), 12, false}, {TEXT("parameters-cpu-sprite"), 12, true},
    {TEXT("plain-cpu-model"), 1, false}, {TEXT("plain-cpu-model"), 12, false}, {TEXT("parameters-cpu-model"), 12, true},
    {TEXT("plain-gpu-sprite"), 1, false}, {TEXT("plain-gpu-sprite"), 12, false}, {TEXT("parameters-gpu-sprite"), 12, true},
    {TEXT("plain-gpu-model"), 1, false}, {TEXT("plain-gpu-model"), 12, false}, {TEXT("parameters-gpu-model"), 12, true}};
constexpr int32 kLbDrawBlock = 10, kLbDrawSettle = 6, kLbDrawBlocks = 8;
constexpr int32 kLbDrawCaptures = 16;
// Twelve effects that do not merge draw at least eleven times more than one.
constexpr double kLbDrawTolerance = 2;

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
    // Without times: the draw call test.
    FRun(FAutomationTestBase& test, FString root, TArray<FCase> cases, int32 warm, int32 frames, bool times)
        : Test(test), Root(MoveTemp(root)), Cases(MoveTemp(cases)), Warm(warm), Frames(frames), bTimes(times) {}
    bool Update() override
    {
        while (!World && Case < Cases.Num() && Cases[Case].bParameters && !LIBERA_BENCHMARK_PARAMETERS) ++Case;
        if (Case >= Cases.Num()) return true;
        if (!World && !Begin()) return true;
        while (Effects.Num() < Cases[Case].Count)
            if (!Add()) { End(); return true; }
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling()) GShaderCompilingManager->FinishAllCompilation();
        if (Frame == 4)
        {
            // Builds from before #308, which this file is also copied to: a primitive first drawn while its material
            // still compiled keeps the default material. Play again.
            for (auto* effect : Effects)
            {
                effect->Stop();
                if (!Test.TestEqual(TEXT("Play again"), effect->Play(), ELiberaRuntimeResult::Ok)) { End(); return true; }
            }
        }
        const auto start = FPlatformTime::Seconds();
        World->TimeSeconds += 1.0 / 60;
        for (auto* effect : Effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
        World->SendAllEndOfFrameUpdates();
        const auto block = bTimes || Frame < Warm ? 0 : (Frame - Warm) / kLbDrawBlock;
        for (auto capture = bTimes || Frame < Warm ? 1 : block % 2 == 0 ? kLbDrawCaptures : 0; capture > 0; --capture) View->CaptureScene();
        FlushRenderingCommands();
        if (++Frame > Warm) { Times.Add((FPlatformTime::Seconds() - start) * 1000); Draws += GNumDrawCallsRHI[0]; }
        if (!bTimes && Frame > Warm && (Frame - Warm - 1) % kLbDrawBlock >= kLbDrawSettle) BlockDraws[block % 2].Add(GNumDrawCallsRHI[0]);
        if (Frame < Warm + Frames) return false;
        Times.Sort();
        auto sum = 0.0;
        for (const auto value : Times) sum += value;
        auto mean = double(Draws) / Frames;
        if (!bTimes)
        {
            for (auto& draws : BlockDraws) draws.Sort();
            const auto others = BlockDraws[1][BlockDraws[1].Num() / 2];
            mean = double(BlockDraws[0][BlockDraws[0].Num() / 2] - others) / kLbDrawCaptures;
            // On a busy computer the engine's counter can stand still for a whole case; both kinds of frame then read the same
            // number and nothing was measured. Measure again; a capture that really draws nothing fails each time.
            if (mean <= 0 && ++Tries < 3)
            {
                Test.AddInfo(FString::Printf(TEXT("%s x %d: the counter stood still at %d, measured again"), Cases[Case].Name, Cases[Case].Count, others));
                End();
                return false;
            }
            Tries = 0;
            Test.AddInfo(FString::Printf(TEXT("%s x %d: %.1f draw calls, and %d of the editor"), Cases[Case].Name, Cases[Case].Count, mean, others));
            Test.TestTrue(*FString::Printf(TEXT("%s x %d: the capture draws"), Cases[Case].Name, Cases[Case].Count), mean > 0);
            if (Cases[Case].bParameters)
                Test.TestTrue(*FString::Printf(TEXT("%s draws as often as without parameters (%.1f, %.1f)"), Cases[Case].Name, mean, LastMean),
                    FMath::Abs(mean - LastMean) < kLbDrawTolerance);
            else if (Cases[Case].Count > 1 && FString(Cases[Case].Name).Contains(TEXT("cpu")))
                Test.TestTrue(*FString::Printf(TEXT("%s: twelve effects merge into one's draws (%.1f, %.1f)"), Cases[Case].Name, mean, LastMean),
                    FMath::Abs(mean - LastMean) < kLbDrawTolerance);
            LastMean = mean;
        }
        else if (Frames == kLbShortFrames)
            Test.AddInfo(FString::Printf(TEXT("%s x %d plays, not timed; %.1f draw calls"), Cases[Case].Name, Cases[Case].Count, mean));
        else Test.AddInfo(FString::Printf(TEXT("LIBERA-MEASURE %s x %d: %.3f ms per frame (median %.3f), %.1f draw calls"), Cases[Case].Name,
            Cases[Case].Count, sum / Times.Num(), Times[Times.Num() / 2], mean));
        End();
        return ++Case >= Cases.Num();
    }

private:
    bool Begin()
    {
        TArray<uint8> bytes;
        const auto file = FString(Cases[Case].Name) + TEXT(".lfxp");
        Package.Reset(NewObject<ULiberaSpawnableAsset>());
        if (!Test.TestTrue(*(TEXT("Read ") + file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(Root, file))) ||
            !Test.TestEqual(*(TEXT("Accept ") + file), Package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        Shown.Reset(Material(Cases[Case].bParameters));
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
        for (auto& draws : BlockDraws) draws.Reset();
        return true;
    }
    bool Add()
    {
        const auto index = Effects.Num();
        const auto side = FMath::CeilToInt32(FMath::Sqrt(double(Cases[Case].Count)));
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
        return Test.TestEqual(*FString::Printf(TEXT("Play %s: %s"), Cases[Case].Name, *effect->LastError), played, ELiberaRuntimeResult::Ok);
    }
    void End()
    {
        for (auto* effect : Effects) effect->Stop();
        Effects.Reset();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(World);
        GEngine->DestroyWorldContext(World);
        World = nullptr;
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    }
    FAutomationTestBase& Test;
    FString Root;
    TArray<FCase> Cases;
    int32 Warm = 0, Frames = 0;
    bool bTimes = true;
    double LastMean = 0;
    int32 Case = 0, Frame = 0, Tries = 0;
    uint64 Draws = 0;
    TArray<double> Times;
    TArray<int32> BlockDraws[2]; // frames with the capture, frames without
    UWorld* World = nullptr;
    UCameraComponent* Camera = nullptr;
    USceneCaptureComponent2D* View = nullptr;
    TArray<ULiberaSpawnableComponent*> Effects;
    TStrongObjectPtr<ULiberaSpawnableAsset> Package;
    TStrongObjectPtr<UMaterial> Shown;
};

bool Start(FAutomationTestBase& test, const TArray<FCase>& cases, int32 warm, int32 frames, bool times)
{
    FString directory;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory);
    // The effects' parameters need the project's shader file; a file that is there stays.
    const auto project = FPaths::Combine(FPaths::ProjectDir(), TEXT("LiberaFx/Shaders/studio.ush"));
    FString text;
    if (!FPaths::FileExists(project) && FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, TEXT("unreal/studio.ush"))))
        FFileHelper::SaveStringToFile(text, *project, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    ADD_LATENT_AUTOMATION_COMMAND(FRun(test, directory, cases, warm, frames, times));
    return true;
}

bool Ready()
{
    FString directory;
    return !GUsingNullRHI && FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialParameterBenchmark, "Libera.Runtime.Benchmark.MaterialParameters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)
bool FLiberaMaterialParameterBenchmark::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterBenchmark;
    auto cases = kLbCases;
    if (FParse::Param(FCommandLine::Get(), TEXT("LiberaMaterialParameterPlain")))
        cases.RemoveAll([](const FCase& item) { return item.bParameters; });
    // Read here, not with LiberaTestFrame.h: this file is also copied to older builds.
    const auto fullTimings = FParse::Param(FCommandLine::Get(), TEXT("LiberaTimings"));
    if (Ready()) return Start(*this, cases, fullTimings ? kLbWarm : kLbShortWarm, fullTimings ? kLbFrames : kLbShortFrames, true);
    AddWarning(TEXT("Needs a real RHI and -LiberaMaterialParameterFixtures=<dir>."));
    return true;
}

// Parameters must not cost draw calls: twelve effects draw as often with them as without, and CPU sprites and models as often
// as one effect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialParameterDrawCallTest, "Libera.Render.MaterialParameters.DrawCalls",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLiberaMaterialParameterDrawCallTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterBenchmark;
    if (Ready()) return Start(*this, kLbDrawCases, 100, kLbDrawBlock * kLbDrawBlocks, false);
    return GUsingNullRHI ? LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"))
                         : LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
}
#endif
