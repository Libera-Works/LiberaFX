#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

// The passes of ours that draw straight into Unreal's scene colour (docs/design/fluid-3d.md §5), through real scene captures:
// an orthographic capture of the Fluid 3D volume and of the Fluid 2D water shows what a perspective one very far away shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSceneColourTest, "Libera.Runtime.SceneColour",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaSceneColourTest
{
constexpr int32 Size = 160;

struct FEffect
{
    const TCHAR* Argument;
    const TCHAR* File;
    int32 Frames;
    FVector Centre; // in Unreal units from the effect's origin
    double Width;
    FVector Direction; // the camera looks along it
};
}

bool FLiberaSceneColourTest::RunTest(const FString&)
{
    using namespace LiberaSceneColourTest;
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The scene captures need a GPU."));
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        FlushRenderingCommands();
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };

    auto* captureActor = world->SpawnActor<ASceneCapture2D>();
    auto* view = captureActor->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->bAlwaysPersistRenderingState = true; // the exposure is part of the view's state, as in a game's view
    view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetMotionBlur(false);
    view->ShowFlags.SetBloom(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    view->ShowFlags.SetLensFlares(false);
    view->ShowFlags.SetGrain(false);
    view->PostProcessBlendWeight = 1;
    auto& post = view->PostProcessSettings;
    post.bOverride_VignetteIntensity = true;
    post.VignetteIntensity = 0;
    // No tone curve: the picture is the light times the exposure.
    post.bOverride_ToneCurveAmount = true;
    post.ToneCurveAmount = 0;
    post.bOverride_ExpandGamut = true;
    post.ExpandGamut = 0;
    post.bOverride_BlueCorrection = true;
    post.BlueCorrection = 0;
    post.bOverride_LocalExposureHighlightContrastScale = true;
    post.LocalExposureHighlightContrastScale = 1;
    post.bOverride_LocalExposureShadowContrastScale = true;
    post.LocalExposureShadowContrastScale = 1;
    post.bOverride_AutoExposureMethod = true;
    post.bOverride_AutoExposureBias = true;
    post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    post.AutoExposureApplyPhysicalCameraExposure = false;
    post.AutoExposureMethod = AEM_Manual;
    post.AutoExposureBias = 0;

    const auto shoot = [&](const FString& name, int32 passes)
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        for (auto pass = 0; pass < passes; ++pass)
        {
            view->CaptureScene();
            FlushRenderingCommands();
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
            }
        }
        TArray<FFloat16Color> pixels;
        target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        LiberaTestCapture::Save(name, target, pixels);
        return pixels;
    };
    // The effects face this camera; it stands where the first picture is taken from.
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    const auto look = [&](const FEffect& effect, bool orthographic, double distance)
    {
        const auto direction = effect.Direction.GetSafeNormal();
        captureActor->SetActorLocationAndRotation(effect.Centre - direction * distance, direction.Rotation());
        view->ProjectionType = orthographic ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
        view->OrthoWidth = effect.Width;
        view->FOVAngle = FMath::RadiansToDegrees(2 * FMath::Atan(effect.Width / 2 / distance));
    };

    const FEffect effects[]{
        {TEXT("LiberaFluid3DSamples="), TEXT("Fluid3DSmoke"), 66, FVector(50, 50, 50), 160, FVector(.75, .5, -.4)},
        {TEXT("LiberaFluidFixtures="), TEXT("shallow-water-source"), 60, FVector(0, 0, 0), 600, FVector(.8, .3, -.3)},
    };
    for (const auto& effect : effects)
    {
        FString directory;
        if (!FParse::Value(FCommandLine::Get(), effect.Argument, directory) || directory.IsEmpty())
            return LiberaTestSkip::MissingArgument(*this, *FString(effect.Argument).LeftChop(1));
        TArray<uint8> bytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), effect.File),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(effect.File) + TEXT(".lfxp"))))) return false;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(*FString::Printf(TEXT("Accept %s"), effect.File), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        const auto distance = effect.Width * 2;
        look(effect, false, distance);
        camera->SetWorldTransform(captureActor->GetActorTransform());
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        component->EffectCameraOverride = camera;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), effect.File, *component->LastError), component->Play(), ELiberaRuntimeResult::Ok)) return false;
        for (auto frame = 0; frame < effect.Frames; ++frame)
        {
            component->TickComponent(1.0f / 30, LEVELTICK_All, &component->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 30);
            LiberaTestFrame::EndAndWaitForGpu();
        }
        look(effect, false, effect.Width * 1000);
        const auto wanted = shoot(FString(effect.File) + TEXT("-perspective-far"), 4);
        look(effect, true, distance);
        const auto shown = shoot(FString(effect.File) + TEXT("-orthographic"), 4);
        auto sum = 0.0;
        auto either = 0;
        for (auto index = 0; index < wanted.Num(); ++index)
        {
            const auto a = wanted[index].GetFloats(), b = shown[index].GetFloats();
            if (FMath::Max(a.GetMax(), b.GetMax()) < 0.01f && FMath::Max3(a.R, a.G, a.B) < 0.01f) continue;
            ++either;
            sum += FMath::Max3(FMath::Abs(a.R - b.R), FMath::Abs(a.G - b.G), FMath::Abs(a.B - b.B));
        }
        TestTrue(*FString::Printf(TEXT("%s is in the picture"), effect.File), either > 1000);
        const auto difference = either ? sum / either : 1.0;
        AddInfo(FString::Printf(TEXT("%s: orthographic against far perspective, mean difference %.5f over %d pixels"), effect.File, difference, either));
        TestTrue(*FString::Printf(TEXT("%s looks the same in an orthographic view as from far away (%.5f)"), effect.File, difference), difference < 0.003);
        component->Stop();
        actor->Destroy();
    }
    return !HasAnyErrors();
}
#endif
