#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Assets/LiberaTextureAssets.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "MaterialShared.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Render/LiberaWaterExtent.h"
#include "ShaderCompiler.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "TextureResource.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h"

// #175 box 7 visual check in Unreal Engine, same expectations as Godot's visual_decal_soft_smoke and Unity's
// LiberaVisualDecalSoftVerification (docs/design/visual-checks.md). The DecalSoftVisualCheck fixture in an empty black
// world (#282: the scene of every engine's check): a black receiver ground (albedo 0, no specular: the decal lands on
// it and the soft sprites fade at its depth, and it shows nothing itself), one directional light straight down, with the
// default effect axes (effect Y up = host Z, 100 units per metre):
//  - Top-down (orthographic SceneCapture, Scene Color HDR): the Direct Decal (2 x 0.5 m box, the shipped default decal
//    material M_LiberaDecal: Decal Color x shape) lies along a flat Box model of the same footprint (both turned 30
//    degrees about Y) and is long and narrow like it.
//  - Side view (Scene Color HDR): twin sprites cut the ground; the one with Depth Fade (soft) is fainter than the hard
//    one near the ground and matches it 0.8 m up.
//  - #219 the same with the built-in sprite material (M_LiberaSprite_Alpha: Soft distance 0.6 m against off) at effect
//    z = +6, seen from the other side, and a built-in sprite with Camera fade (start 0, length 20 m): fainter everywhere.
//  - #223 top-down (Scene Color HDR): two Direct Ribbon rings with the built-in M_LiberaRibbon at effect z = +10, Tint
//    (4, 2, 1) and (0.5, 0.5, 0.5). The first is 8, 4 and 2 times the second in red, green and blue: HDR ribbon colours
//    are not clamped to white.
//  - #226 the sort row at effect y = 20, seen from +z: each sorted particle pair (Exact, Cells, Buckets; CPU and GPU)
//    shows its near blue sprite over the far red one, the unsorted pairs the other way round.
//  - #240 the same row: CPU and GPU sprites of Size 1.5 both draw 1.5 m wide.
//  - #470 the water: hidden by a post before it, not over a sprite before it, a sprite in it fades, one behind it is hidden.
//    The same in the first picture of a new view, in the first one after that view has grown, and in that of a small view after it.
// Fixtures: `CommentImageSmokeTests --visual-check-fixtures <dir>` (run-ue-tests.py: -LiberaVisualCheckFixtures);
// -LiberaVisualCheckOutput=<dir> saves the captures as PNG files.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaVisualDecalSoftTest, "Libera.Runtime.VisualDecalSoft",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaVisualDecalSoftTest
{
constexpr int32 Width = 1152;
constexpr int32 Height = 648;

struct FFootprint
{
    int32 Count = 0;
    double Angle = 0;
    double Elongation = 0;
};

// Pixels in columns [x0, x1) that differ from the ground: count, principal-axis angle (degrees, y up) and elongation.
FFootprint Footprint(const TArray<FFloat16Color>& image, int32 x0, int32 x1, const FLinearColor& ground)
{
    double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
    for (auto y = 0; y < Height; ++y)
        for (auto x = FMath::Max(0, x0); x < FMath::Min(Width, x1); ++x)
        {
            const auto& pixel = image[y * Width + x];
            if (FMath::Abs(pixel.R.GetFloat() - ground.R) + FMath::Abs(pixel.G.GetFloat() - ground.G) +
                FMath::Abs(pixel.B.GetFloat() - ground.B) < .15f)
                continue;
            const double fx = x, fy = -y;
            n++; sx += fx; sy += fy; sxx += fx * fx; syy += fy * fy; sxy += fx * fy;
        }
    if (n == 0) return {};
    const auto mx = sx / n, my = sy / n;
    const auto cxx = sxx / n - mx * mx, cyy = syy / n - my * my, cxy = sxy / n - mx * my;
    const auto spread = FMath::Sqrt(FMath::Max((cxx - cyy) * (cxx - cyy) / 4 + cxy * cxy, 0.0));
    const auto longAxis = (cxx + cyy) / 2 + spread;
    const auto shortAxis = FMath::Max((cxx + cyy) / 2 - spread, 1e-6);
    return {static_cast<int32>(n), .5 * FMath::Atan2(2 * cxy, cxx - cyy) * 180 / UE_DOUBLE_PI, FMath::Sqrt(longAxis / shortAxis)};
}

// A capture's pixel of a world point: Unreal cameras look along +X with +Y right and +Z up.
FIntPoint Project(const USceneCaptureComponent2D& view, const FVector& point)
{
    const auto local = view.GetComponentQuat().UnrotateVector(point - view.GetComponentLocation());
    const auto scale = view.ProjectionType == ECameraProjectionMode::Orthographic
        ? Width / view.OrthoWidth
        : Width / 2 / FMath::Tan(FMath::DegreesToRadians(view.FOVAngle) / 2) / local.X;
    return {static_cast<int32>(FMath::RoundToInt(Width / 2 + local.Y * scale)), static_cast<int32>(FMath::RoundToInt(Height / 2 - local.Z * scale))};
}

// The mean colour of a (2 * radius + 1)^2 pixel patch.
FLinearColor Patch(const TArray<FFloat16Color>& image, const FIntPoint& at, int32 radius = 3)
{
    auto sum = FLinearColor(0, 0, 0, 0);
    auto n = 0;
    for (auto y = at.Y - radius; y <= at.Y + radius; ++y)
        for (auto x = at.X - radius; x <= at.X + radius; ++x)
        {
            sum += image[FMath::Clamp(y, 0, Height - 1) * Width + FMath::Clamp(x, 0, Width - 1)].GetFloats();
            ++n;
        }
    return sum / static_cast<float>(n);
}

// #240 the width in pixels of the sprite covering row at.Y around at.X: the run of pixels that differ from the
// background colour by more than 0.05 (summed over R, G, B), walking left and right from at.
int32 RunWidth(const TArray<FFloat16Color>& image, const FIntPoint& at, const FLinearColor& background)
{
    const auto y = FMath::Clamp(at.Y, 0, Height - 1);
    const auto covered = [&](int32 x)
    {
        const auto pixel = image[y * Width + x].GetFloats();
        return FMath::Abs(pixel.R - background.R) + FMath::Abs(pixel.G - background.G) + FMath::Abs(pixel.B - background.B) > .05f;
    };
    auto left = FMath::Clamp(at.X, 0, Width - 1), right = left;
    if (!covered(left)) return 0;
    while (left > 0 && covered(left - 1)) --left;
    while (right < Width - 1 && covered(right + 1)) ++right;
    return right - left + 1;
}

float Luminance(const TArray<FFloat16Color>& image, const FIntPoint& at)
{
    const auto& pixel = image[FMath::Clamp(at.Y, 0, Height - 1) * Width + FMath::Clamp(at.X, 0, Width - 1)];
    return .2126f * pixel.R.GetFloat() + .7152f * pixel.G.GetFloat() + .0722f * pixel.B.GetFloat();
}

// Saves a view (linear, written as sRGB). scale multiplies it first: the HDR preview of every engine is linear / 4 (#282).
void Save(const TArray<FFloat16Color>& source, const TCHAR* name, float scale = 1)
{
    auto pixels = source;
    if (scale != 1)
        for (auto& pixel : pixels) pixel = FFloat16Color(pixel.GetFloats() * scale);
    LiberaTestCapture::Save(name, Width, pixels);
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckOutput="), directory)) return;
    auto copy = pixels;
    for (auto& pixel : copy) pixel.A = FFloat16(1.0f);
    FImageUtils::SaveImageByExtension(*FPaths::Combine(directory, FString(name) + TEXT(".png")),
        FImageView(copy.GetData(), Width, Height, ERawImageFormat::RGBA16F));
}

// The receiver ground: a black (albedo 0), rough, default-lit material with Specular 0. Deferred decals write into its
// GBuffer and it writes depth for the soft sprites, but it shows nothing itself (#282: an empty black world, so each
// engine's own shading of a lit ground stays out of the comparison).
UMaterial* MakeGround()
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    auto* gray = NewObject<UMaterialExpressionConstant3Vector>(material);
    gray->Constant = FLinearColor(0, 0, 0);
    auto* rough = NewObject<UMaterialExpressionConstant>(material);
    rough->R = 1;
    material->GetExpressionCollection().AddExpression(gray);
    material->GetExpressionCollection().AddExpression(rough);
    material->GetEditorOnlyData()->BaseColor.Connect(0, gray);
    material->GetEditorOnlyData()->Roughness.Connect(0, rough);
    auto* specular = NewObject<UMaterialExpressionConstant>(material);
    specular->R = 0;
    material->GetExpressionCollection().AddExpression(specular);
    material->GetEditorOnlyData()->Specular.Connect(0, specular);
    material->PostEditChange();
    return material;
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
}

bool FLiberaVisualDecalSoftTest::RunTest(const FString&)
{
    using namespace LiberaVisualDecalSoftTest;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVisualCheckFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The visual check needs a real RHI."));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read visual-check.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("visual-check.lfxp")))))
        return false;
    auto* folder = CreatePackage(*(TEXT("/Temp/LiberaVisualDecalSoft") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    auto* package = NewObject<ULiberaSpawnableAsset>(folder);
    if (!TestEqual(TEXT("Accept visual-check.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT
    {
        for (const auto& row : package->TextureAssets)
            if (row.Asset) row.Asset->ClearFlags(RF_Public | RF_Standalone);
    };
    if (!LiberaTestRenderer::GpuParts())
    {
        // #391: Mobile shows a Procedural Texture only from the file that the import makes.
        LiberaTextureAssets::Update(*package);
        FAssetCompilingManager::Get().FinishAllCompilation();
        TestTrue(TEXT("The import makes the files of the textures"), package->TextureAssets.Num() > 0);
    }

    auto* groundMaterial = MakeGround();
    for (auto* compiling : {groundMaterial})
    {
        compiling->ForceRecompileForRendering();
        auto* resource = compiling->GetMaterialResource(LiberaTestRenderer::Platform());
        const auto deadline = FPlatformTime::Seconds() + 120;
        while (resource && !resource->IsGameThreadShaderMapComplete() && FPlatformTime::Seconds() < deadline)
        {
            resource->FinishCompilation();
            FAssetCompilingManager::Get().ProcessAsyncTasks(true);
            if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, true);
            FPlatformProcess::Sleep(0.05f);
            resource = compiling->GetMaterialResource(LiberaTestRenderer::Platform());
        }
        if (!TestTrue(TEXT("Ground material compiles"), resource && resource->IsGameThreadShaderMapComplete())) return false;
    }
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;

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
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto toHost = effect->EffectToHostMatrix();
    const auto world3 = [&](double x, double y, double z) { return toHost.TransformPosition(FVector(x, y, z)); };
    const auto unitsPerMetre = (world3(1, 0, 0) - world3(0, 0, 0)).Size();

    // A 30 x 30 m ground at effect y = 0 (the engine plane is 1 x 1 m at scale 1 with 100 units per metre).
    auto* ground = world->SpawnActor<AStaticMeshActor>(world3(0, 0, 0), FRotator::ZeroRotator);
    ground->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    ground->GetStaticMeshComponent()->SetStaticMesh(plane);
    ground->SetActorScale3D(FVector(30 * unitsPerMetre / 100));
    ground->GetStaticMeshComponent()->SetMaterial(0, groundMaterial);

    // #282 the light of every engine's check: one directional light straight down and nothing else (no sky light, no
    // ambient). Pi lux on a Lambert surface shows its albedo (the decal and the marker are lit by it).
    auto* sun = world->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-90, 0, 0));
    sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    sun->GetLightComponent()->SetIntensity(UE_PI);
    sun->GetLightComponent()->SetCastShadows(false);

    auto* capture = world->SpawnActor<ASceneCapture2D>();
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(Width, Height, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetEyeAdaptation(false);
    view->ShowFlags.SetMotionBlur(false);
    view->ShowFlags.SetBloom(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);

    const auto played = effect->Play();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT { effect->Stop(); };
    const auto look = [&](const FVector& eye, const FRotator& rotation, int32 frames)
    {
        capture->SetActorLocationAndRotation(eye, rotation);
        camera->SetWorldLocationAndRotation(eye, rotation);
        for (auto frame = 0; frame < frames; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::End();
            WaitForShaders(); // in the loop, #518: the editor shows a decal when its shaders are there
        }
    };
    const auto shoot = [&](TArray<FFloat16Color>& pixels) -> bool
    {
        // Twice: the first capture after a shader finished compiling may still use the fallback.
        for (auto pass = 0; pass < 2; ++pass)
        {
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            view->CaptureScene();
            FlushRenderingCommands();
            WaitForShaders();
        }
        return target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) && pixels.Num() == Width * Height;
    };

    // Top-down, orthographic, 16 x 9 m, in scene colour (#282: lit, as in Unity and Godot).
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = 16 * unitsPerMetre;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    look(world3(0, 10, 0), (world3(0, 0, 0) - world3(0, 10, 0)).Rotation(), 30);
    // Manual exposure (EV100 0, no physical camera exposure): Scene Color HDR then holds the lit and emissive values
    // as they are, as Unity's and Godot's captures do.
    auto& post = view->PostProcessSettings;
    post.bOverride_AutoExposureMethod = true;
    post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
    post.bOverride_AutoExposureBias = true;
    post.AutoExposureBias = 0;
    post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    post.AutoExposureApplyPhysicalCameraExposure = false;
    view->PostProcessBlendWeight = 1;
    look(world3(0, 10, 0), (world3(0, 0, 0) - world3(0, 10, 0)).Rotation(), 2);
    TArray<FFloat16Color> top;
    if (!TestTrue(TEXT("Capture top-down"), shoot(top))) return false;
    Save(top, TEXT("visual-top"));
    const auto groundColour = top[2 * Width + 2].GetFloats();
    const auto decalAt = Project(*view, world3(-2.5, 0, 0)).X;
    const auto split = (decalAt + Project(*view, world3(2.5, 0, 0)).X) / 2;
    const auto decal = decalAt < split ? Footprint(top, 0, split, groundColour) : Footprint(top, split, Width, groundColour);
    const auto marker = decalAt < split ? Footprint(top, split, Width, groundColour) : Footprint(top, 0, split, groundColour);
    AddInfo(FString::Printf(TEXT("ground %s; decal %d px %.1f deg x%.2f; marker %d px %.1f deg x%.2f"), *groundColour.ToString(),
        decal.Count, decal.Angle, decal.Elongation, marker.Count, marker.Angle, marker.Elongation));
    TestTrue(TEXT("The decal draws with the default material"), decal.Count > 200);
    TestTrue(TEXT("The marker model draws"), marker.Count > 200);
    TestTrue(TEXT("The decal lies along the marker"), FMath::Abs(marker.Angle) > 15 && FMath::Abs(decal.Angle - marker.Angle) < 8);
    TestTrue(TEXT("The decal is long and narrow like its box"), decal.Elongation > 2);

    // Side view: twin sprites cutting the ground.
    view->ProjectionType = ECameraProjectionMode::Perspective;
    // #282: 60 degrees vertical at 16:9, as Unity's and Godot's side views (Unreal's angle is horizontal).
    view->FOVAngle = FMath::RadiansToDegrees(2 * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(30.0)) * Width / Height));
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    look(world3(0, 1.2, 2), (world3(0, .4, -6) - world3(0, 1.2, 2)).Rotation(), 10);
    TArray<FFloat16Color> side;
    if (!TestTrue(TEXT("Capture the side view"), shoot(side))) return false;
    Save(side, TEXT("visual-side"));
    const auto lift = [&](double x, double y)
    {
        return Luminance(side, Project(*view, world3(x, y, -6))) - Luminance(side, Project(*view, world3(0, y, -6)));
    };
    const auto nearSoft = lift(-1.5, .03), nearHard = lift(1.5, .03), highSoft = lift(-1.5, .8), highHard = lift(1.5, .8);
    AddInfo(FString::Printf(TEXT("sprite lift near ground soft %.3f hard %.3f; 0.8 m up soft %.3f hard %.3f"), nearSoft, nearHard,
        highSoft, highHard));
    TestTrue(TEXT("The hard sprite shows"), nearHard > .05f && highHard > .05f);
    TestTrue(TEXT("The soft sprite fades where it meets the ground"), nearSoft < .6f * nearHard);
    TestTrue(TEXT("Away from the ground the soft sprite matches the hard one"), highSoft > .8f * highHard);

    // #219 the built-in sprite material, from the other side.
    look(world3(0, 1.2, -2), (world3(0, .4, 6) - world3(0, 1.2, -2)).Rotation(), 10);
    TArray<FFloat16Color> builtIn;
    if (!TestTrue(TEXT("Capture the built-in side view"), shoot(builtIn))) return false;
    Save(builtIn, TEXT("visual-side-builtin"));
    const auto builtInLift = [&](double x, double y)
    {
        return Luminance(builtIn, Project(*view, world3(x, y, 6))) - Luminance(builtIn, Project(*view, world3(0, y, 6)));
    };
    const auto bNearSoft = builtInLift(-1.5, .03), bNearHard = builtInLift(1.5, .03), bHighSoft = builtInLift(-1.5, .8),
        bHighHard = builtInLift(1.5, .8), bHighFade = builtInLift(4.5, .8);
    AddInfo(FString::Printf(TEXT("built-in lift near ground soft %.3f hard %.3f; 0.8 m up soft %.3f hard %.3f; camera fade %.3f"),
        bNearSoft, bNearHard, bHighSoft, bHighHard, bHighFade));
    TestTrue(TEXT("The built-in hard sprite shows"), bNearHard > .05f && bHighHard > .05f);
    TestTrue(TEXT("The built-in soft sprite fades where it meets the ground"), bNearSoft < .6f * bNearHard);
    TestTrue(TEXT("Away from the ground the built-in soft sprite matches the hard one"), bHighSoft > .8f * bHighHard);
    TestTrue(TEXT("The built-in camera fade sprite is fainter than the hard one but still shows"),
        bHighFade > .1f * bHighHard && bHighFade < .85f * bHighHard);

    // #223 HDR ribbon colours: two rings seen from above, on the four points of each rim.
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = 8 * unitsPerMetre;
    look(world3(0, 10, 10), (world3(0, .5, 10) - world3(0, 10, 10)).Rotation(), 10);
    TArray<FFloat16Color> rings;
    if (!TestTrue(TEXT("Capture the ribbon rings"), shoot(rings))) return false;
    Save(rings, TEXT("visual-ribbon-hdr"), .25f);
    const auto rim = [&](double x)
    {
        auto sum = FLinearColor(0, 0, 0, 0);
        for (const auto& [dx, dz] : {TPair<double, double>(1, 0), {-1, 0}, {0, 1}, {0, -1}})
            sum += Patch(rings, Project(*view, world3(x + dx, .5, 10 + dz)));
        return sum / 4.f;
    };
    const auto hdr = rim(-1.5), gray = rim(1.5);
    AddInfo(FString::Printf(TEXT("ribbon rings: HDR %s, gray %s"), *hdr.ToString(), *gray.ToString()));
    TestTrue(TEXT("The gray ribbon shows, neutral"), gray.R > .05f && FMath::Abs(gray.G - gray.R) < .1f * gray.R &&
        FMath::Abs(gray.B - gray.R) < .1f * gray.R);
    TestTrue(TEXT("The HDR ribbon is 8, 4 and 2 times the gray one (not clamped to white)"),
        hdr.R > 6.5f * gray.R && hdr.R < 9.5f * gray.R && hdr.G > 3.2f * gray.G && hdr.G < 4.8f * gray.G &&
        hdr.B > 1.6f * gray.B && hdr.B < 2.4f * gray.B);

    // #226 the sort row (ParticleSamples.VisualCheckSortRow): pairs at effect y = 20, a blue sprite at z = +1 born first
    // and a red one at z = -1, seen from +z. Sorted (Exact, Cells, Buckets; CPU and GPU) the near blue one is drawn over
    // the far red one; in simulation order the red one covers it.
    struct FSortPair
    {
        double X;
        bool bSorted;
        const TCHAR* Label;
    };
    const FSortPair pairs[]{{-7, false, TEXT("CPU None")}, {-5, true, TEXT("CPU Exact")}, {-3, true, TEXT("CPU Cells")},
        {-1, true, TEXT("CPU Buckets")}, {1, false, TEXT("GPU None")}, {3, true, TEXT("GPU Exact")}, {5, true, TEXT("GPU Cells")},
        {7, true, TEXT("GPU Buckets")}};
    view->OrthoWidth = 11.0 * Width / Height * unitsPerMetre; // #282: 11 m tall, as Unity's and Godot's sort view
    look(world3(0, 20, 12), (world3(0, 20, 0) - world3(0, 20, 12)).Rotation(), 10);
    TArray<FFloat16Color> sortRow;
    if (!TestTrue(TEXT("Capture the sort row"), shoot(sortRow))) return false;
    Save(sortRow, TEXT("visual-sort"));
    auto sortedMin = TNumericLimits<float>::Max(), sortedMax = TNumericLimits<float>::Lowest(), unsortedMax = TNumericLimits<float>::Lowest();
    const auto gpuParts = LiberaTestRenderer::GpuParts(); // #391: Mobile leaves the GPU sprites and the water out
    for (const auto& pair : pairs)
    {
        const auto colour = Patch(sortRow, Project(*view, world3(pair.X, 20, 0)));
        const auto margin = colour.B - colour.R;
        AddInfo(FString::Printf(TEXT("sort %s: %s blue - red %.3f"), pair.Label, *colour.ToString(), margin));
        if (!gpuParts && pair.X > 0)
        {
            TestTrue(FString::Printf(TEXT("%s is left out"), pair.Label), FMath::Max3(colour.R, colour.G, colour.B) < .001f);
            continue;
        }
        if (pair.bSorted)
        {
            sortedMin = FMath::Min(sortedMin, margin);
            sortedMax = FMath::Max(sortedMax, margin);
        }
        else
            unsortedMax = FMath::Max(unsortedMax, margin);
    }
    TestTrue(TEXT("Unsorted pairs draw the far red sprite over the near blue one"), unsortedMax < 0);
    TestTrue(TEXT("Sorted pairs (Exact, Cells, Buckets; CPU and GPU) draw the near blue sprite over the far red one"),
        sortedMin > 0 && sortedMin > unsortedMax + .2f);
    TestTrue(TEXT("Every sort method gives the same colour"), sortedMax - sortedMin < .05f * FMath::Max(1.f, sortedMax));

    // #240 CPU and GPU Size mean the same: every pair is two 1.5 m sprites on one line of sight, so its footprint is
    // 1.5 m wide on the CPU and on the GPU. The background is read halfway between two pairs.
    const auto expected = FMath::Abs(Project(*view, world3(.75, 20, 0)).X - Project(*view, world3(-.75, 20, 0)).X);
    const auto background = Patch(sortRow, Project(*view, world3(0, 20, 0)), 1);
    auto cpuWidth = 0, gpuWidth = 0;
    for (const auto& pair : pairs)
    {
        if (!gpuParts && pair.X > 0) continue;
        const auto width = RunWidth(sortRow, Project(*view, world3(pair.X, 20, 0)), background);
        AddInfo(FString::Printf(TEXT("sprite size %s: %d px (1.5 m is %d px)"), pair.Label, width, expected));
        TestTrue(FString::Printf(TEXT("%s: Size 1.5 draws 1.5 m wide (%d px, expected %d)"), pair.Label, width, expected),
            FMath::Abs(width - expected) <= FMath::Max(3, expected / 10));
        (pair.X < 0 ? cpuWidth : gpuWidth) = FMath::Max(pair.X < 0 ? cpuWidth : gpuWidth, width);
    }
    if (gpuParts)
        TestTrue(FString::Printf(TEXT("CPU and GPU sprites of the same Size are equally wide (CPU %d px, GPU %d px)"), cpuWidth, gpuWidth),
            FMath::Abs(cpuWidth - gpuWidth) <= 2);

    // #470 still water in a box, a white sprite before it, one 15 cm deep in it, one behind it, and a black post before it.
    // Then a camera that sees no water, at a sprite as far away as the water's end was.
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Engine cube"), cube)) return false;
    auto* block = world->SpawnActor<AStaticMeshActor>(world3(-40.4, .25, -.1), FRotator::ZeroRotator);
    block->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    block->GetStaticMeshComponent()->SetStaticMesh(cube);
    block->SetActorScale3D(FVector(.1 * unitsPerMetre / 100));
    block->GetStaticMeshComponent()->SetMaterial(0, groundMaterial);
    view->ProjectionType = ECameraProjectionMode::Perspective;
    TArray<FFloat16Color> image;
    look(world3(-40, .25, -2), (world3(-40, .25, 0) - world3(-40, .25, -2)).Rotation(), 5);
    if (!TestTrue(TEXT("Capture the water"), shoot(image))) return false;
    Save(image, TEXT("visual-water"));
    const auto light = [&](double x, double z) { return Luminance(image, Project(*view, world3(x, .25, z))); };
    const auto water = light(-40.125, 0), solid = light(-40.4, -.15);
    const auto part = [&](double x, double z) { return (light(x, z) - water) / (1 - water); };
    const auto before = part(-40.25, -.1), inside = part(-40, .15), behind = part(-39.75, 1.2);
    look(world3(-30, .25, -2), (world3(-30, .25, 0) - world3(-30, .25, -2)).Rotation(), 5);
    if (!TestTrue(TEXT("Capture without water"), shoot(image))) return false;
    Save(image, TEXT("visual-water-none"));
    const auto distant = light(-30, 1);
    AddInfo(FString::Printf(TEXT("water %.3f, post before it %.3f; sprite before it %.3f, in it %.3f, behind it %.3f; without water %.3f"),
        water, solid, before, inside, behind, distant));
    if (!gpuParts)
        return TestTrue(TEXT("The water is left out, and no sprite fades by it"),
            water < .001f && FMath::Min3(before, inside, behind) > .9f && distant > .9f) && !HasAnyErrors();
    TestTrue(TEXT("The water shows"), water > .02f);
    TestTrue(TEXT("A solid thing hides the water behind it"), solid < .2f * water);
    TestTrue(TEXT("The water does not cover a sprite before it"), before > .9f);
    TestTrue(TEXT("A sprite in the water fades by the water before it"), inside > .2f && inside < .55f);
    TestTrue(TEXT("Half a metre of water and more hide a sprite"), behind < .05f);
    TestTrue(TEXT("A camera without water fades nothing"), distant > .9f);

    // A view that nobody has drawn, the same one grown, and a small new one while the engine's textures are still as large as the grown
    // one: the sprites fade in its first picture, without a tick in between.
    look(world3(-40, .25, -2), (world3(-40, .25, 0) - world3(-40, .25, -2)).Rotation(), 5);
    auto* freshCapture = world->SpawnActor<ASceneCapture2D>(view->GetComponentLocation(), view->GetComponentRotation());
    auto* fresh = freshCapture->GetCaptureComponent2D();
    fresh->ShowFlags = view->ShowFlags;
    fresh->CaptureSource = view->CaptureSource;
    fresh->FOVAngle = view->FOVAngle;
    fresh->bCaptureEveryFrame = fresh->bCaptureOnMovement = false;
    auto* freshTarget = NewObject<UTextureRenderTarget2D>(freshCapture);
    freshTarget->ClearColor = FLinearColor::Black;
    freshTarget->InitCustomFormat(Width, Height, PF_FloatRGBA, true);
    freshTarget->UpdateResourceImmediate();
    fresh->TextureTarget = freshTarget;
    struct FCase { const TCHAR* Name; const TCHAR* Picture; int32 Scale; bool bNew; };
    for (const auto& [name, picture, scale, isNew] : {FCase{TEXT("new view"), TEXT("visual-water-new-view"), 1, true},
        FCase{TEXT("grown view"), TEXT("visual-water-grown-view"), 2, false}, FCase{TEXT("small view after a large one"), TEXT("visual-water-small-view"), 1, true}})
    {
        if (isNew) LiberaWaterExtent::None(); // as before any view has shown water
        freshTarget->ResizeTarget(Width * scale, Height * scale);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        const auto* extent = LiberaWaterExtent::Texture();
        if (!TestNotNull(TEXT("The picture of the water's extent"), extent)) return false;
        TestTrue(FString::Printf(TEXT("%s: the picture of the water's extent is still too small"), name), extent->SizeX < Width * scale / 2);
        fresh->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FFloat16Color>{};
        if (!TestTrue(TEXT("Read the first picture"), freshTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) &&
                pixels.Num() == Width * scale * Height * scale)) return false;
        for (auto y = 0; y < Height; ++y)
            for (auto x = 0; x < Width; ++x) image[y * Width + x] = pixels[y * scale * Width * scale + x * scale];
        Save(image, picture);
        const auto clear = light(-40.125, 0);
        const auto dimmed = (light(-40, .15) - clear) / (1 - clear), hidden = (light(-39.75, 1.2) - clear) / (1 - clear);
        TestTrue(FString::Printf(TEXT("%s, first picture: water %.3f, sprite in it %.3f, behind it %.3f"), name, clear, dimmed, hidden),
            clear > .02f && dimmed > .2f && dimmed < .55f && hidden < .05f);
    }
    return true;
}
#endif
