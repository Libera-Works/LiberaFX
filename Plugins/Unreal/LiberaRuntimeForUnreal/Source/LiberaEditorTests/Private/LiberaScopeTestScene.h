#pragma once

// The world, the effect and the camera of the tests that look at a package (LiberaScopeTests, LiberaPlacedPictureTests,
// LiberaConvertedPackagesTests, LiberaPostProcessBlurTests).
#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaTestShaders.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"

namespace LiberaScopeTest
{
constexpr int32 Size = 640;
constexpr double Metres = 13;

struct FScopeScene
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    AActor* Actor = nullptr;
    ULiberaSpawnableComponent* Effect = nullptr;

    explicit FScopeScene(FAutomationTestBase& test) : Test(test)
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }

    ~FScopeScene()
    {
        if (Effect) Effect->Stop();
        LiberaTestWorld::Destroy(World);
        GEngine->DestroyWorldContext(World);
    }

    // endByHand: a root with GPU particles does not end by itself.
    bool Load(const FString& directory, const TCHAR* file, bool endByHand = false)
    {
        TArray<uint8> bytes;
        if (!Test.TestTrue(*FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
            return false;
        if (endByHand) bytes[28] = 0;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!Test.TestEqual(*FString::Printf(TEXT("Accept %s"), file), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        Use(package);
        return true;
    }

    void Use(ULiberaSpawnableAsset* package)
    {
        Actor = World->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(root);
        root->RegisterComponent();
        Effect = NewObject<ULiberaSpawnableComponent>(Actor);
        Effect->bAutoPlay = false;
        Effect->bSkipUnseenDraws = false;
        Effect->Package = package;
    }

    // A place of the effect (metres) in the world.
    FVector World3(double x, double y, double z) const { return Effect->EffectToHostMatrix().TransformPosition(FVector(x, y, z)); }

    void Register()
    {
        Actor->AddInstanceComponent(Effect);
        Effect->RegisterComponent();
    }

    bool Play()
    {
        const auto played = Effect->Play();
        return Test.TestEqual(*FString::Printf(TEXT("Play: %s"), *Effect->LastError), played, ELiberaRuntimeResult::Ok);
    }

    void Step()
    {
        World->TimeSeconds += 1.0 / 60;
        Effect->TickComponent(1.0f / 60, LEVELTICK_All, &Effect->PrimaryComponentTick);
        Effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    }
};

inline void WaitForShaders()
{
    LiberaTestShaders::Wait();
}

// The receiver ground of Libera.Runtime.VisualDecalSoft: black, rough, no specular. It shows nothing itself.
inline UMaterial* MakeGround(bool white = false)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    auto* black = NewObject<UMaterialExpressionConstant3Vector>(material);
    black->Constant = white ? FLinearColor::White : FLinearColor::Black;
    auto* rough = NewObject<UMaterialExpressionConstant>(material);
    rough->R = 1;
    auto* specular = NewObject<UMaterialExpressionConstant>(material);
    specular->R = 0;
    for (auto* expression : {static_cast<UMaterialExpression*>(black), static_cast<UMaterialExpression*>(rough), static_cast<UMaterialExpression*>(specular)})
        material->GetExpressionCollection().AddExpression(expression);
    material->GetEditorOnlyData()->BaseColor.Connect(0, black);
    material->GetEditorOnlyData()->Roughness.Connect(0, rough);
    material->GetEditorOnlyData()->Specular.Connect(0, specular);
    material->PostEditChange();
    material->ForceRecompileForRendering();
    return material;
}

// A sun and the camera of a picture.
struct FScopeView
{
    USceneCaptureComponent2D* View = nullptr;
    UTextureRenderTarget2D* Target = nullptr;
    FVector Eye = FVector::ZeroVector;
    int32 Pixels = Size; // a side

    // The camera of the scene's effect at `eye`, which has to be known before the effect registers, a sun straight above and
    // the picture of that camera: a perspective, over black.
    void Open(FScopeScene& scene, const FVector& eye, const FRotator& rotation)
    {
        Eye = eye;
        auto* camera = NewObject<UCameraComponent>(scene.Actor);
        camera->SetUsingAbsoluteLocation(true);
        camera->SetUsingAbsoluteRotation(true);
        camera->RegisterComponent();
        camera->SetWorldLocationAndRotation(eye, rotation);
        scene.Effect->EffectCameraOverride = camera;
        scene.Register();
        Open(*scene.World, eye, rotation);
    }

    void Open(UWorld& world, const FVector& eye, const FRotator& rotation)
    {
        Sun(world);
        OpenView(world, eye, rotation);
    }

    static void Sun(UWorld& world)
    {
        auto* sun = world.SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-90, 0, 0));
        sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        sun->GetLightComponent()->SetIntensity(UE_PI);
        sun->GetLightComponent()->SetCastShadows(false);
    }

    void OpenView(UWorld& world, const FVector& eye, const FRotator& rotation)
    {
        Eye = eye;
        auto* capture = world.SpawnActor<ASceneCapture2D>();
        capture->SetActorLocationAndRotation(eye, rotation);
        View = capture->GetCaptureComponent2D();
        Target = NewObject<UTextureRenderTarget2D>(capture);
        Target->ClearColor = FLinearColor::Black;
        Target->InitCustomFormat(Pixels, Pixels, PF_FloatRGBA, true);
        Target->UpdateResourceImmediate();
        View->TextureTarget = Target;
        View->bCaptureEveryFrame = false;
        View->bCaptureOnMovement = false;
        View->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR; // runs the post-process chain, where GPU ribbons are drawn
        View->ShowFlags.SetTemporalAA(false);
        View->ShowFlags.SetAntiAliasing(false);
        View->ShowFlags.SetEyeAdaptation(false);
        View->ShowFlags.SetMotionBlur(false);
        View->ShowFlags.SetBloom(false);
        View->ShowFlags.SetFog(false);
        View->ShowFlags.SetAtmosphere(false);
        auto& post = View->PostProcessSettings;
        post.bOverride_AutoExposureMethod = true;
        post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
        post.bOverride_AutoExposureBias = true;
        post.AutoExposureBias = 0;
        post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        post.AutoExposureApplyPhysicalCameraExposure = false;
        View->PostProcessBlendWeight = 1;
    }

    // A black ground seen from straight above the owner.
    void Make(FScopeScene& scene, UStaticMesh* plane, double metres)
    {
        const auto unitsPerMetre = (scene.World3(1, 0, 0) - scene.World3(0, 0, 0)).Size();
        const auto eye = scene.World3(0, 10, 0);
        Open(scene, eye, (scene.World3(0, 0, 0) - eye).Rotation());
        View->ProjectionType = ECameraProjectionMode::Orthographic;
        View->OrthoWidth = metres * unitsPerMetre;
        Ground(*scene.World, plane, scene.World3(0, 0, 0), unitsPerMetre);
    }

    static void Ground(UWorld& world, UStaticMesh* plane, const FVector& at, double unitsPerMetre, bool white = false)
    {
        auto* ground = world.SpawnActor<AStaticMeshActor>(at, FRotator::ZeroRotator);
        ground->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        ground->GetStaticMeshComponent()->SetStaticMesh(plane);
        ground->SetActorScale3D(FVector(30 * unitsPerMetre / 100));
        ground->GetStaticMeshComponent()->SetMaterial(0, MakeGround(white));
    }

    // The picture, twice: the first capture after a shader finished compiling may still use the fallback.
    bool Take(FScopeScene& scene, const TCHAR* label, TArray<FFloat16Color>& pixels)
    {
        return scene.Test.TestTrue(TEXT("Read the picture"), Take(*scene.World, label, pixels));
    }

    bool Take(UWorld& world, const TCHAR* label, TArray<FFloat16Color>& pixels)
    {
        for (auto pass = 0; pass < 2; ++pass)
        {
            world.SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            View->CaptureScene();
            FlushRenderingCommands();
            WaitForShaders();
        }
        if (!Target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) || pixels.Num() != Pixels * Pixels) return false;
        LiberaTestCapture::Save(label, Pixels, pixels);
        return true;
    }

    // The pixel that shows a place.
    FIntPoint At(const FVector& place) const
    {
        const auto local = View->GetComponentQuat().UnrotateVector(place - Eye);
        const auto scale = Size / View->OrthoWidth;
        return {FMath::RoundToInt32(Size / 2 + local.Y * scale), FMath::RoundToInt32(Size / 2 - local.Z * scale)};
    }
};
}
#endif
