#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "MaterialDomain.h"
#include "UObject/Package.h"

// #438 the picture of a decal lies as in Unity and Godot (LiberaDecalPictureVerification, decal_box_smoke): its right side is
// the box's +X and its top the box's +Z. The picture has a colour in each quarter: red and green above, blue and white below.
//  - decal-box.lfxp: the Direct Decal of 6 x 1 x 3 m at effect x = 4, turned 30 degrees.
//  - decal-picture-gpu.lfxp: one GPU decal of the same size at the origin, not turned.
// Points near the four corners tell a turned picture, a mirrored one and swapped sides; points outside the box are black.
// Fixtures: `LiberaFx.Tests --visual-check-fixtures <dir>` (run-ue-tests.py: -LiberaVisualCheckFixtures).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaDecalPictureTest, "Libera.Runtime.DecalPicture",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaDecalPictureTest
{
constexpr int32 Width = 1024;
constexpr int32 Height = 512;

void Compile(UMaterial& material)
{
    material.PostEditChange();
    material.ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
}

void WaitForShaders()
{
    const auto deadline = FPlatformTime::Seconds() + 300;
    while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
    {
        GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
        FAssetCompilingManager::Get().ProcessAsyncTasks(true);
        FPlatformProcess::Sleep(0.01f);
    }
}

UMaterialExpressionConstant* Constant(UMaterial& material, float value)
{
    auto* node = NewObject<UMaterialExpressionConstant>(&material);
    node->R = value;
    material.GetExpressionCollection().AddExpression(node);
    return node;
}

// The ground shows nothing itself: black, rough and without a highlight.
UMaterial* MakeGround()
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->GetEditorOnlyData()->BaseColor.Connect(0, Constant(*material, 0));
    material->GetEditorOnlyData()->Specular.Connect(0, Constant(*material, 0));
    material->GetEditorOnlyData()->Roughness.Connect(0, Constant(*material, 1));
    Compile(*material);
    return material;
}

// Rows from the top, as an imported picture has them.
UTexture2D* MakePicture()
{
    constexpr auto side = 64;
    auto* texture = UTexture2D::CreateTransient(side, side, PF_B8G8R8A8);
    texture->SRGB = false;
    texture->Filter = TF_Nearest;
    texture->AddressX = texture->AddressY = TA_Clamp;
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto* pixels = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    for (auto y = 0; y < side; ++y)
        for (auto x = 0; x < side; ++x)
            pixels[y * side + x] = y < side / 2 ? (x < side / 2 ? FColor::Red : FColor::Green) : (x < side / 2 ? FColor::Blue : FColor::White);
    mip.BulkData.Unlock();
    texture->UpdateResource();
    return texture;
}

UMaterial* MakeDecal(UTexture2D& picture)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->MaterialDomain = MD_DeferredDecal;
    material->BlendMode = BLEND_Translucent;
    auto* sample = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    sample->ParameterName = TEXT("Picture");
    sample->Texture = &picture;
    sample->SamplerType = SAMPLERTYPE_LinearColor;
    material->GetExpressionCollection().AddExpression(sample);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, sample);
    material->GetEditorOnlyData()->Opacity.Connect(0, Constant(*material, 1));
    Compile(*material);
    return material;
}

// The colour of a small patch, as a letter: R, G, B, W, "-" for black and "?" for any other.
TCHAR Letter(const TArray<FFloat16Color>& image, const FIntPoint& at)
{
    auto sum = FLinearColor(0, 0, 0, 0);
    for (auto y = at.Y - 2; y <= at.Y + 2; ++y)
        for (auto x = at.X - 2; x <= at.X + 2; ++x)
            sum += image[FMath::Clamp(y, 0, Height - 1) * Width + FMath::Clamp(x, 0, Width - 1)].GetFloats();
    sum = sum / 25.f;
    const auto lit = [](float value) { return value > .5f; };
    const auto dark = [](float value) { return value < .1f; };
    if (dark(sum.R) && dark(sum.G) && dark(sum.B)) return TEXT('-');
    if (lit(sum.R) && lit(sum.G) && lit(sum.B)) return TEXT('W');
    if (lit(sum.R) && dark(sum.G) && dark(sum.B)) return TEXT('R');
    if (dark(sum.R) && lit(sum.G) && dark(sum.B)) return TEXT('G');
    if (dark(sum.R) && dark(sum.G) && lit(sum.B)) return TEXT('B');
    return TEXT('?');
}
}

bool FLiberaDecalPictureTest::RunTest(const FString&)
{
    using namespace LiberaDecalPictureTest;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVisualCheckFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The picture check needs a real RHI."));
    }
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    auto* groundMaterial = MakeGround();
    auto* picture = MakePicture();
    auto* decalMaterial = MakeDecal(*picture);
    const TStrongObjectPtr<UMaterial> keepGround(groundMaterial), keepDecal(decalMaterial);
    const TStrongObjectPtr<UTexture2D> keepPicture(picture);
    WaitForShaders();

    struct FCase
    {
        const TCHAR* File;
        const TCHAR* Name;
        double X, Turn; // the box's middle on effect x, its turn about Y in degrees
    };
    for (const auto& item : {FCase{TEXT("decal-box.lfxp"), TEXT("decal-picture-direct"), 4, 30},
             FCase{TEXT("decal-picture-gpu.lfxp"), TEXT("decal-picture-gpu"), 0, 0}})
    {
        TArray<uint8> bytes;
        if (!TestTrue(FString::Printf(TEXT("Read %s"), item.File), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, item.File))))
            return false;
        bytes[28] = 0; // Root GPU particles need a manually ended root.
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString::Printf(TEXT("Accept %s"), item.File), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        ON_SCOPE_EXIT
        {
            LiberaTestWorld::Destroy(world);
            GEngine->DestroyWorldContext(world);
        };
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->AssetBindings.Add({TEXT("/Game/LiberaTests/DecalBox.DecalBox"), decalMaterial});
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto toHost = effect->EffectToHostMatrix();
        const auto world3 = [&](double x, double y, double z) { return toHost.TransformPosition(FVector(x, y, z)); };
        const auto metre = (world3(1, 0, 0) - world3(0, 0, 0)).Size();

        auto* ground = world->SpawnActor<AStaticMeshActor>(world3(0, 0, 0), FRotator::ZeroRotator);
        ground->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        ground->GetStaticMeshComponent()->SetStaticMesh(plane);
        ground->SetActorScale3D(FVector(30 * metre / 100));
        ground->GetStaticMeshComponent()->SetMaterial(0, groundMaterial);

        // From above, effect +Z up in the picture: 10 x 5 m around the box.
        auto* capture = world->SpawnActor<ASceneCapture2D>();
        auto* view = capture->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(capture);
        target->ClearColor = FLinearColor::Black;
        target->InitCustomFormat(Width, Height, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        view->ProjectionType = ECameraProjectionMode::Orthographic;
        view->OrthoWidth = 10 * metre;
        view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
        view->ShowFlags.SetTemporalAA(false);
        view->ShowFlags.SetAntiAliasing(false);
        view->ShowFlags.SetEyeAdaptation(false);
        view->ShowFlags.SetBloom(false);
        view->ShowFlags.SetFog(false);
        view->ShowFlags.SetAtmosphere(false);
        auto& post = view->PostProcessSettings;
        post.bOverride_AutoExposureMethod = true;
        post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
        post.bOverride_AutoExposureBias = true;
        post.AutoExposureBias = 0;
        post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        post.AutoExposureApplyPhysicalCameraExposure = false;
        const auto eye = world3(item.X, 10, 0);
        const auto rotation = FRotationMatrix::MakeFromXZ(world3(0, -1, 0) - world3(0, 0, 0), world3(0, 0, 1) - world3(0, 0, 0)).Rotator();
        capture->SetActorLocationAndRotation(eye, rotation);
        camera->SetWorldLocationAndRotation(eye, rotation);

        const auto played = effect->Play();
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), item.File, *effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
        ON_SCOPE_EXIT { effect->Stop(); };
        for (auto frame = 0; frame < 30; ++frame) // GPU rows are read back some frames late
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            ENQUEUE_RENDER_COMMAND(LiberaDecalPictureFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
            LiberaTestFrame::End();
        }
        WaitForShaders();
        TArray<FFloat16Color> image;
        for (auto pass = 0; pass < 2; ++pass) // the first capture after a shader finished compiling may still use the fallback
        {
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            view->CaptureScene();
            FlushRenderingCommands();
            WaitForShaders();
        }
        if (!TestTrue(TEXT("Read the capture"), target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(image) &&
                image.Num() == Width * Height))
            return false;
        LiberaTestCapture::Save(item.Name, Width, image);

        // u to the right and v up in the picture, 0 to 1, as the box lies in the effect.
        const auto cosine = FMath::Cos(FMath::DegreesToRadians(item.Turn)), sine = FMath::Sin(FMath::DegreesToRadians(item.Turn));
        const auto letter = [&](double u, double v)
        {
            const auto x = (u - .5) * 6, z = (v - .5) * 3;
            const auto local = view->GetComponentQuat().UnrotateVector(world3(item.X + x * cosine - z * sine, 0, x * sine + z * cosine) - eye);
            const auto scale = Width / view->OrthoWidth;
            return Letter(image, {FMath::RoundToInt32(Width / 2 + local.Y * scale), FMath::RoundToInt32(Height / 2 - local.Z * scale)});
        };
        FString corners, middles, outside;
        for (const auto& [u, v] : {TPair<double, double>(.06, .92), {.94, .92}, {.06, .08}, {.94, .08}}) corners.AppendChar(letter(u, v));
        for (const auto& [u, v] : {TPair<double, double>(.4, .6), {.6, .6}, {.4, .4}, {.6, .4}}) middles.AppendChar(letter(u, v));
        for (const auto& [u, v] : {TPair<double, double>(-.05, .5), {1.05, .5}, {.5, -.1}, {.5, 1.1}}) outside.AppendChar(letter(u, v));
        AddInfo(FString::Printf(TEXT("%s: corners %s, near the middle %s, outside %s"), item.Name, *corners, *middles, *outside));
        TestEqual(FString::Printf(TEXT("%s: top left, top right, bottom left, bottom right"), item.Name), corners, FString(TEXT("RGBW")));
        TestEqual(FString::Printf(TEXT("%s: the same near the middle"), item.Name), middles, FString(TEXT("RGBW")));
        TestEqual(FString::Printf(TEXT("%s: nothing outside the 6 x 3 m box"), item.Name), outside, FString(TEXT("----")));
    }
    return true;
}
#endif
