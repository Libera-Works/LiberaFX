#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Procedural/LiberaSpriteMaterials.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

// The passes of ours that draw straight into Unreal's scene colour (docs/design/fluid-3d.md §5.2): the Fluid 3D volume, the
// Fluid 2D surface and the GPU ribbon with the built-in look, through real scene captures.
//  - Exposure: two stops less exposure make them a quarter as bright, as everything an engine material draws. The CPU ribbon
//    (the same package, drawn by the engine's material) is the measure. With an exposure compensation of 1 (§5.3) they stay
//    as bright. So does a Procedural Material that ends in Exposure Compensation 1, and an engine material that calls the
//    material function MF_LiberaExposure (#284).
//  - Orthographic: an orthographic capture shows what a perspective one very far away shows.
// With -LiberaSceneColourPictures it also saves each effect in front of a dim, a normal and a bright wall under auto exposure.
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
    bool bOrthographic;
    bool bCompensated = false; // its exposure compensation is 1: the same light at both exposures
};

double Light(const TArray<FFloat16Color>& pixels)
{
    auto sum = 0.0;
    for (const auto& pixel : pixels) sum += pixel.R.GetFloat() + pixel.G.GetFloat() + pixel.B.GetFloat();
    return sum / (3.0 * pixels.Num());
}
}

bool FLiberaSceneColourTest::RunTest(const FString&)
{
    using namespace LiberaSceneColourTest;
    auto error = FString{};
    auto* function = LiberaSpriteMaterials::ExposureFunction(error);
    if (!TestNotNull(*(TEXT("MF_LiberaExposure: ") + error), function)) return false;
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
    const auto expose = [&](EAutoExposureMethod method, float bias)
    {
        post.AutoExposureMethod = method;
        post.AutoExposureBias = bias;
    };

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
    // The picture a player sees: Unreal's own tone curve, bloom and display colours.
    const auto display = [&](const FString& name, int32 passes)
    {
        auto* shown = NewObject<UTextureRenderTarget2D>(captureActor);
        shown->RenderTargetFormat = RTF_RGBA8;
        shown->InitAutoFormat(Size, Size);
        shown->UpdateResourceImmediate();
        const auto settings = view->PostProcessSettings;
        view->TextureTarget = shown;
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
        view->ShowFlags.SetBloom(true);
        post.bOverride_ToneCurveAmount = post.bOverride_ExpandGamut = post.bOverride_BlueCorrection = false;
        for (auto pass = 0; pass < passes; ++pass)
        {
            view->CaptureScene();
            FlushRenderingCommands();
        }
        TArray<FColor> pixels;
        shown->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
        LiberaTestCapture::Write(name, Size, MoveTemp(pixels));
        view->PostProcessSettings = settings;
        view->ShowFlags.SetBloom(false);
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
        view->TextureTarget = target;
    };
    const auto look = [&](const FEffect& effect, bool orthographic, double distance)
    {
        const auto direction = effect.Direction.GetSafeNormal();
        captureActor->SetActorLocationAndRotation(effect.Centre - direction * distance, direction.Rotation());
        view->ProjectionType = orthographic ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
        view->OrthoWidth = effect.Width;
        view->FOVAngle = FMath::RadiansToDegrees(2 * FMath::Atan(effect.Width / 2 / distance));
    };

    const FEffect effects[]{
        {TEXT("LiberaTopologyFixtures="), TEXT("trail"), 40, FVector(0, 0, 0), 600, FVector(1, 0, 0), false},
        {TEXT("LiberaTopologyFixtures="), TEXT("gpu-trail"), 40, FVector(0, 0, 0), 600, FVector(1, 0, 0), false},
        {TEXT("LiberaFluid3DSamples="), TEXT("Fluid3DSmoke"), 66, FVector(50, 50, 50), 160, FVector(.75, .5, -.4), true},
        {TEXT("LiberaFluidFixtures="), TEXT("fluid-only"), 60, FVector(0, 0, 0), 140, FVector(1, 0, 0), false},
        {TEXT("LiberaFluidFixtures="), TEXT("shallow-water-source"), 60, FVector(0, 0, 0), 600, FVector(.8, .3, -.3), true},
        {TEXT("LiberaTopologyFixtures="), TEXT("gpu-trail-compensated"), 40, FVector(0, 0, 0), 600, FVector(1, 0, 0), false, true},
        {TEXT("LiberaFluid3DSamples="), TEXT("Fluid3DSmokeCompensated"), 66, FVector(50, 50, 50), 160, FVector(.75, .5, -.4), false, true},
        // The bundled 2D smoke.
        {TEXT("LiberaFluid3DSamples="), TEXT("FluidSmoke"), 66, FVector(0, 0, 0), 140, FVector(1, 0, 0), false, true},
        // #284 a Procedural Material that ends in Exposure Compensation 0 and 1.
        {TEXT("LiberaDrawOrderFixtures="), TEXT("exposure-follows"), 3, FVector(0, 0, 0), 150, FVector(1, 0, 0), false},
        {TEXT("LiberaDrawOrderFixtures="), TEXT("exposure-free"), 3, FVector(0, 0, 0), 150, FVector(1, 0, 0), false, true},
    };
    // Two stops apart, dark enough that nothing is cut at white.
    const auto measure = [&](const FString& name, bool compensated)
    {
        expose(AEM_Manual, -2);
        const auto normal = Light(shoot(name + TEXT("-exposure-minus-2"), 4));
        expose(AEM_Manual, -4);
        const auto dark = Light(shoot(name + TEXT("-exposure-minus-4"), 4));
        const auto ratio = normal / FMath::Max(dark, 1.e-9);
        AddInfo(FString::Printf(TEXT("%s: light %.5f, two stops less exposure %.5f, ratio %.2f"), *name, normal, dark, ratio));
        TestTrue(*FString::Printf(TEXT("%s is in the picture"), *name), normal > 1.e-3);
        if (compensated)
            TestTrue(*FString::Printf(TEXT("%s is as bright at both exposures (%.3f)"), *name, ratio), FMath::IsNearlyEqual(ratio, 1.0, 0.03));
        else
            TestTrue(*FString::Printf(TEXT("%s follows the exposure: two stops are 4 times the light, not %.2f"), *name, ratio),
                FMath::IsNearlyEqual(ratio, 4.0, 0.2));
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
        measure(effect.File, effect.bCompensated);
        if (effect.bOrthographic)
        {
            expose(AEM_Manual, 0);
            look(effect, false, effect.Width * 1000);
            const auto wanted = shoot(FString(effect.File) + TEXT("-perspective-far"), 4);
            look(effect, true, distance * 10); // so far that water which lies flat does not reach the camera below the picture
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
            const auto difference = either ? sum / either : 1.0;
            AddInfo(FString::Printf(TEXT("%s: orthographic against far perspective, mean difference %.5f over %d pixels"), effect.File, difference, either));
            TestTrue(*FString::Printf(TEXT("%s looks the same in an orthographic view as from far away (%.5f)"), effect.File, difference), difference < 0.003);
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("LiberaSceneColourPictures")))
        {
            // A grey wall behind the effect, lit from the camera.
            auto* wallActor = world->SpawnActor<AActor>();
            auto* wall = NewObject<UStaticMeshComponent>(wallActor);
            wallActor->SetRootComponent(wall);
            wall->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
            wall->RegisterComponent();
            const auto direction = effect.Direction.GetSafeNormal();
            wall->SetWorldLocationAndRotation(effect.Centre + direction * effect.Width * 1.5, direction.Rotation());
            wall->SetWorldScale3D(FVector(.1, effect.Width / 20, effect.Width / 20));
            auto* sun = NewObject<UDirectionalLightComponent>(wallActor);
            sun->SetMobility(EComponentMobility::Movable);
            sun->SetWorldRotation(direction.Rotation());
            sun->RegisterComponent();
            look(effect, false, distance);
            for (const auto& [name, intensity] : {TPair<const TCHAR*, float>(TEXT("dim"), .3f), {TEXT("normal"), 3.f}, {TEXT("bright"), 30.f}})
            {
                sun->SetIntensity(intensity);
                expose(AEM_Histogram, 0);
                display(FString(effect.File) + TEXT("-wall-") + name, 200);
            }
            wallActor->Destroy();
        }
        component->Stop();
        actor->Destroy();
    }
#if WITH_EDITOR
    const auto wall = FEffect{TEXT(""), TEXT("engine-material"), 0, FVector::ZeroVector, 150, FVector(1, 0, 0), false};
    look(wall, false, wall.Width * 2);
    for (const auto compensation : {0.f, 1.f})
    {
        auto* material = NewObject<UMaterial>(GetTransientPackage());
        material->SetShadingModel(MSM_Unlit);
        const auto add = [&](UMaterialExpression* expression)
        {
            expression->Material = material;
            material->GetExpressionCollection().AddExpression(expression);
        };
        auto* light = NewObject<UMaterialExpressionConstant3Vector>(material);
        light->Constant = FLinearColor(.2f, .1f, .05f);
        add(light);
        auto* strength = NewObject<UMaterialExpressionConstant>(material);
        strength->R = compensation;
        add(strength);
        auto* call = NewObject<UMaterialExpressionMaterialFunctionCall>(material);
        add(call);
        TestTrue(TEXT("The function is called"), call->SetMaterialFunction(function));
        if (!TestEqual(TEXT("Light and Compensation"), call->FunctionInputs.Num(), 2)) return false;
        call->FunctionInputs[0].Input.Connect(0, light);
        call->FunctionInputs[1].Input.Connect(0, strength);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, call);
        material->PostEditChange();
        auto* actor = world->SpawnActor<AActor>();
        auto* cube = NewObject<UStaticMeshComponent>(actor);
        actor->SetRootComponent(cube);
        cube->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        cube->SetMaterial(0, material);
        cube->RegisterComponent();
        measure(compensation > 0 ? TEXT("engine-material-compensated") : TEXT("engine-material"), compensation > 0);
        actor->Destroy();
    }
#endif
    return !HasAnyErrors();
}
#endif
