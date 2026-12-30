#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaLodViews.h"
#include "Transport/LiberaQualityContext.h"
#include "TextureResource.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"

// #262 (docs/design/instance-matrix.md): each Spawnable instance sorts, centres its bounds and measures its LOD distance
// at its own Instance Matrix, never at the owner. Fixture (-LiberaDrawOrderFixtures=<dir>, `CommentImageSmokeTests
// --draw-order-fixtures <dir>`): instance-lod.lfxp, "Here" (red 1 m sprite, pin unconnected: the effect's world origin)
// and "There" (green 4 m sprite at effect (3, 0, 30)), both drawn only closer than 20 m. The owner stands away from
// the world origin.
//  - The scene bounds of every sorted primitive are centred on its instance's anchor: Here's at the world origin, There's
//    at its Instance Matrix position (neither at the owner).
//  - With -LiberaDrawOrderPixels on a real RHI: a capture 5 m in front of Here sees red and no green, one 5 m in front
//    of There sees green (from the owner it would be farther than 20 m).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaInstanceMatrixTest, "Libera.Runtime.InstanceMatrix",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaInstanceMatrixTest
{
constexpr int32 Size = 128;

void Count(const TArray<FFloat16Color>& pixels, int32& red, int32& green)
{
    red = green = 0;
    for (const auto& pixel : pixels)
    {
        const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
        if (value.GetMax() < 0.05) continue;
        const auto unit = value / value.GetMax();
        if (FVector::DistSquared(unit, FVector(1, 0, 0)) < 0.1) ++red;
        else if (FVector::DistSquared(unit, FVector(0, 1, 0)) < 0.1) ++green;
    }
}
}

bool FLiberaInstanceMatrixTest::RunTest(const FString&)
{
    using namespace LiberaInstanceMatrixTest;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    const auto previousTier = GetLiberaQualityTier();
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ULiberaSpawnableComponent* effect = nullptr;
    ON_SCOPE_EXIT
    {
        SetLiberaQualityTier(previousTier);
        if (effect) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read instance-lod.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("instance-lod.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept instance-lod.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    SetLiberaQualityTier(2);

    // The owner stands 8 m away from the world origin: no instance may use its position.
    const auto ownerAt = FVector(-300, 800, 120);
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(ownerAt);
    effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    const auto tick = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::End();
        }
        const auto deadline = FPlatformTime::Seconds() + 300;
        while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
        {
            GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
            FPlatformProcess::Sleep(0.01f);
        }
    };
    tick(4);

    // There's anchor: effect (3, 0, 30) in host world through the component's basis.
    double effectThere[3]{3, 0, 30};
    double hostThere[3]{};
    if (!TestEqual(TEXT("Convert There's position"), liberafx::convertCoordinates(effect->EffectCoordinateBasis(),
            liberafx::SpatialValueKind::Position, true, effectThere, 3, hostThere), liberafx::Result::Ok)) return false;
    const auto here = FVector::ZeroVector;
    const auto there = FVector(hostThere[0], hostThere[1], hostThere[2]);
    auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
    effect->GetNativePrimitiveSortInfo(primitives);
    auto atHere = 0, atThere = 0, atOwner = 0;
    for (const auto& primitive : primitives)
    {
        if (!primitive.bHasProxy) continue;
        const auto centre = primitive.SceneBounds.Origin;
        AddInfo(FString::Printf(TEXT("%s bounds centre %s"), *primitive.Kind, *centre.ToString()));
        if (centre.Equals(here, 1.0)) ++atHere;
        else if (centre.Equals(there, 1.0)) ++atThere;
        else if (centre.Equals(ownerAt, 1.0)) ++atOwner;
    }
    TestEqual(TEXT("One sprite's bounds are centred on Here (the world origin)"), atHere, 1);
    TestEqual(TEXT("One sprite's bounds are centred on There's Instance Matrix"), atThere, 1);
    TestEqual(TEXT("No instance is centred on the owner"), atOwner, 0);

    if (GUsingNullRHI || !FParse::Param(FCommandLine::Get(), TEXT("LiberaDrawOrderPixels")))
    {
        AddInfo(TEXT("Pixels not checked (-LiberaDrawOrderPixels on a real RHI)."));
        return !HasAnyErrors();
    }
    // A capture 5 m in front of a point, looking along +X at it (4.4 m tall field at 5 m).
    const auto capture = [&](const FVector& target) -> USceneCaptureComponent2D*
    {
        auto* holder = world->SpawnActor<ASceneCapture2D>(target + FVector(-500, 0, 0), FRotator::ZeroRotator);
        auto* view = holder->GetCaptureComponent2D();
        auto* texture = NewObject<UTextureRenderTarget2D>(holder);
        texture->ClearColor = FLinearColor::Black;
        texture->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
        texture->UpdateResourceImmediate();
        view->TextureTarget = texture;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        view->bAlwaysPersistRenderingState = true;
        view->FOVAngle = static_cast<float>(FMath::RadiansToDegrees(2 * FMath::Atan(2.2 / 5.0)));
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
        view->ShowFlags.SetTemporalAA(false);
        view->ShowFlags.SetAntiAliasing(false);
        view->ShowFlags.SetEyeAdaptation(false);
        view->ShowFlags.SetMotionBlur(false);
        view->ShowFlags.SetBloom(false);
        view->ShowFlags.SetFog(false);
        view->ShowFlags.SetAtmosphere(false);
        return view;
    };
    auto* hereView = capture(here);
    auto* thereView = capture(there);
    const auto read = [&](USceneCaptureComponent2D* view, int32& red, int32& green)
    {
        tick(3);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        TArray<FFloat16Color> pixels;
        for (auto frame = 0; frame < 6; ++frame)
        {
            view->CaptureScene();
            FlushRenderingCommands();
            // An entry no view drew last frame is not built (#236/#254): tick so this view's band decides the build.
            tick(1);
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
                tick(1);
            }
        }
        view->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        LiberaTestCapture::Save(TEXT("view"), view->TextureTarget.Get(), pixels);
        Count(pixels, red, green);
    };
    auto hereRed = 0, hereGreen = 0, thereRed = 0, thereGreen = 0;
    read(hereView, hereRed, hereGreen);
    read(thereView, thereRed, thereGreen);
    AddInfo(FString::Printf(TEXT("here: red %d green %d; there: red %d green %d"), hereRed, hereGreen, thereRed, thereGreen));
    TestTrue(TEXT("5 m from Here: red draws"), hereRed > 20);
    TestEqual(TEXT("5 m from Here: There (35 m from its instance) does not draw"), hereGreen, 0);
    TestTrue(TEXT("5 m from There: green draws (LOD measured from its Instance Matrix)"), thereGreen > 20);
    return !HasAnyErrors();
}
#endif
