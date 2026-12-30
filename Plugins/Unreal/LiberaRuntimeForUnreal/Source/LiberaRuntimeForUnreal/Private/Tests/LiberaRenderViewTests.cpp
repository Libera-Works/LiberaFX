#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/LiberaRenderViewsComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaRenderViewTokens.h"
#include "TextureResource.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"

// #128 per-view drawing (docs/design/camera-views.md "Drawing per view") in Unreal.
//  - Tokens: one per view name, stable, distinct, never a real primitive id.
//  - Fixtures (-LiberaDrawOrderFixtures=<dir>, written by `CommentImageSmokeTests --draw-order-fixtures <dir>`):
//    render-view-game.lfxp (red and green quads, Render View Game) and render-view-minimap.lfxp (blue and yellow,
//    Render View "Minimap") play at one owner. Each effect reports its root Render View.
//  - With -LiberaDrawOrderPixels on a real RHI, two scene captures look at both from the same place: an untagged one
//    sees only red / green, one whose actor has a Libera Render Views component listing Minimap sees only blue /
//    yellow. Same place on purpose: a capture is identified by its render target, not its location.
//    -LiberaRenderViewOutput=<dir> saves the captures.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRenderViewTest, "Libera.Runtime.RenderViews",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaRenderViewTest
{
constexpr int32 Size = 128;

// Pixels per reference colour (normalised: the tonemapper scales brightness), ignoring the dark background.
TMap<FString, int32> Count(const TArray<FFloat16Color>& pixels)
{
    const TPair<const TCHAR*, FVector> colours[] = {{TEXT("red"), FVector(1, 0, 0)}, {TEXT("green"), FVector(0, 1, 0)},
        {TEXT("blue"), FVector(0, 0, 1)}, {TEXT("yellow"), FVector(1, 1, 0)}};
    auto counts = TMap<FString, int32>{};
    for (const auto& pixel : pixels)
    {
        const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
        if (value.GetMax() < 0.05) continue;
        const auto unit = value / value.GetMax();
        auto best = FString{};
        auto distance = TNumericLimits<double>::Max();
        for (const auto& colour : colours)
            if (FVector::DistSquared(unit, colour.Value) < distance)
            {
                distance = FVector::DistSquared(unit, colour.Value);
                best = colour.Key;
            }
        if (distance < 0.1) ++counts.FindOrAdd(best);
    }
    return counts;
}

void Save(const TArray<FFloat16Color>& pixels, const FString& name)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderViewOutput="), directory)) return;
    auto copy = pixels;
    for (auto& pixel : copy) pixel.A = FFloat16(1.0f);
    FImageUtils::SaveImageByExtension(*FPaths::Combine(directory, name + TEXT(".png")),
        FImageView(copy.GetData(), Size, Size, ERawImageFormat::RGBA16F));
}
}

bool FLiberaRenderViewTest::RunTest(const FString&)
{
    using namespace LiberaRenderViewTest;
    const auto game = LiberaRenderViews::Token(FName(TEXT("Game")));
    const auto minimap = LiberaRenderViews::Token(FName(TEXT("Minimap")));
    TestTrue(TEXT("Tokens are valid and distinct"), game.IsValid() && minimap.IsValid() && !(game == minimap));
    TestTrue(TEXT("A token is stable per name"), LiberaRenderViews::Token(FName(TEXT("Minimap"))) == minimap);
    TestTrue(TEXT("None reads as Game"), LiberaRenderViews::Token(NAME_None) == game);

    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to check real packages."));
        return !HasAnyErrors();
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    TArray<ULiberaSpawnableComponent*> effects;
    ON_SCOPE_EXIT
    {
        for (auto* effect : effects) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    const auto load = [&](const TCHAR* file) -> ULiberaSpawnableAsset*
    {
        TArray<uint8> bytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
            return nullptr;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        return TestEqual(*FString::Printf(TEXT("Accept %s"), file), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)
            ? package : nullptr;
    };
    auto* gamePackage = load(TEXT("render-view-game.lfxp"));
    auto* minimapPackage = load(TEXT("render-view-minimap.lfxp"));
    if (!gamePackage || !minimapPackage) return false;

    // Both captures stand 6 m in front of the owner, looking at it; the effects face the Game camera there.
    const auto origin = FVector(200, 100, 50);
    const auto eye = origin + FVector(-600, 0, 0);
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    const auto tick = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            for (auto* effect : effects)
            {
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                effect->UpdateOwnerPresentation();
            }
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
    const auto capture = [&](bool tagged) -> USceneCaptureComponent2D*
    {
        auto* actor = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
        if (tagged)
        {
            auto* views = NewObject<ULiberaRenderViewsComponent>(actor);
            views->Views.Add(FName(TEXT("Minimap")));
            actor->AddInstanceComponent(views);
            views->RegisterComponent();
        }
        auto* view = actor->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(actor);
        target->ClearColor = FLinearColor::Black;
        target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        view->FOVAngle = 40;
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
        view->ShowFlags.SetTemporalAA(false);
        view->ShowFlags.SetAntiAliasing(false);
        view->ShowFlags.SetEyeAdaptation(false);
        view->ShowFlags.SetMotionBlur(false);
        view->ShowFlags.SetBloom(false);
        view->ShowFlags.SetFog(false);
        view->ShowFlags.SetAtmosphere(false);
        view->ShowFlags.SetLensFlares(false);
        view->ShowFlags.SetGrain(false);
        return view;
    };
    auto* untaggedView = capture(false);
    auto* minimapView = capture(true);
    for (auto* package : {gamePackage, minimapPackage})
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(origin);
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        effects.Add(effect);
    }
    tick(3);
    TestEqual(TEXT("render-view-game.lfxp draws into Game"), effects[0]->GetRootRenderView(), FName(TEXT("Game")));
    TestEqual(TEXT("render-view-minimap.lfxp draws into Minimap"), effects[1]->GetRootRenderView(), FName(TEXT("Minimap")));
    TestTrue(TEXT("The Minimap scope's camera is the tagged capture"),
        LiberaRenderViewSetup::TaggedCamera(world, FName(TEXT("Minimap"))) == minimapView);

    if (GUsingNullRHI || !FParse::Param(FCommandLine::Get(), TEXT("LiberaDrawOrderPixels")))
    {
        AddInfo(TEXT("Pixels not checked (-LiberaDrawOrderPixels on a real RHI)."));
        return !HasAnyErrors();
    }
    const auto read = [&](USceneCaptureComponent2D* view, const TCHAR* name)
    {
        tick(3);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        TArray<FFloat16Color> pixels;
        for (auto frame = 0; frame < 6; ++frame)
        {
            view->CaptureScene();
            FlushRenderingCommands();
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
                tick(1);
            }
        }
        view->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        LiberaTestCapture::Save(name, view->TextureTarget.Get(), pixels);
        Save(pixels, name);
        const auto counts = Count(pixels);
        AddInfo(FString::Printf(TEXT("%s: red %d, green %d, blue %d, yellow %d"), name, counts.FindRef(TEXT("red")),
            counts.FindRef(TEXT("green")), counts.FindRef(TEXT("blue")), counts.FindRef(TEXT("yellow"))));
        return counts;
    };
    const auto untagged = read(untaggedView, TEXT("untagged"));
    TestTrue(TEXT("The untagged capture draws the Game effect"), untagged.FindRef(TEXT("red")) + untagged.FindRef(TEXT("green")) > 20);
    // Blue only: the soft red and green sprites blend to yellow where their edges overlap, so yellow pixels here do not
    // mean the Minimap effect drew (blue and yellow blend to white, so the Minimap capture's check below can use both).
    TestEqual(TEXT("The untagged capture draws nothing of the Minimap effect"), untagged.FindRef(TEXT("blue")), 0);
    const auto tagged = read(minimapView, TEXT("minimap"));
    TestTrue(TEXT("The Minimap capture draws the Minimap effect"), tagged.FindRef(TEXT("blue")) + tagged.FindRef(TEXT("yellow")) > 20);
    TestEqual(TEXT("The Minimap capture draws nothing of the Game effect"),
        tagged.FindRef(TEXT("red")) + tagged.FindRef(TEXT("green")), 0);
    return !HasAnyErrors();
}
#endif
