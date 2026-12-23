#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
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
#include "Samples/LiberaClipSample.h"
#include "ShaderCompiler.h"
#include "UObject/StrongObjectPtr.h"

// #287: the sample for effects in animations plays: a trail in the range of the swing, dust at every step, and nothing is left of
// them afterwards. With pictures (LIBERAFX_TEST_CAPTURE_DIR) it saves what a viewer sees.
// Fixtures: SwordTrail.lfxp and FootstepDust.lfxp of `LiberaFx.Tests --particle-sample-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipSampleTest, "Libera.Runtime.ClipSample",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipSampleShippedTest, "Libera.Runtime.ClipSampleShipped",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaClipSampleTests_detail
{
using FKept = TArray<TStrongObjectPtr<UObject>>;

static bool play(FAutomationTestBase& test, const FLiberaClipSample& sample, const ULiberaSpawnableAsset* trail, const ULiberaSpawnableAsset* dust, const TCHAR* pictureName)
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        FlushRenderingCommands();
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();
    USkeletalMeshComponent* fighter = nullptr;
    USkeletalMeshComponent* walker = nullptr;
    sample.Place(*world, fighter, walker);

    // A ribbon starts only where a player has a camera.
    const FVector eye(0, 520, 400);
    const auto look = (FVector(0, 0, 95) - eye).Rotation();
    auto* viewer = world->SpawnActor<APlayerController>();
    if (!test.TestTrue(TEXT("A player with a camera"), viewer && viewer->PlayerCameraManager)) return false;
    viewer->SetViewTarget(world->SpawnActor<ACameraActor>(eye, look));
    FMinimalViewInfo seen;
    seen.Location = eye;
    seen.Rotation = look;
    seen.FOV = 55;
    viewer->PlayerCameraManager->SetCameraCachePOV(seen);

    const auto pictures = !LiberaTestCapture::Folder().IsEmpty() && !GUsingNullRHI;
    USceneCaptureComponent2D* view = nullptr;
    UTextureRenderTarget2D* target = nullptr;
    if (pictures)
    {
        view = world->SpawnActor<ASceneCapture2D>(eye, look)->GetCaptureComponent2D();
        target = NewObject<UTextureRenderTarget2D>(view);
        target->InitCustomFormat(1280, 720, PF_B8G8R8A8, false);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = view->bCaptureOnMovement = false;
        view->bAlwaysPersistRenderingState = true;
        view->FOVAngle = 55;
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
        view->PostProcessSettings.bOverride_AutoExposureMethod = true;
        view->PostProcessSettings.AutoExposureMethod = AEM_Manual;
        view->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        view->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
        view->PostProcessSettings.bOverride_AutoExposureBias = true;
        view->PostProcessSettings.AutoExposureBias = 0;
        view->ShowFlags.SetMotionBlur(false);
        view->ShowFlags.SetTemporalAA(false);
    }
    const auto count = [&](const ULiberaSpawnableAsset* asset)
    {
        auto found = 0;
        for (TActorIterator<AActor> actor(world); actor; ++actor)
        {
            TArray<ULiberaEffectComponent*> effects;
            actor->GetComponents(effects);
            for (const auto* effect : effects) found += effect->Package == asset;
        }
        return found;
    };
    const auto shoot = [&](const FString& name)
    {
        view->CaptureScene();
        FlushRenderingCommands();
        TArray<FColor> pixels;
        target->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
        LiberaTestCapture::Save(name, target, pixels);
    };
    // A step as a viewer sees it: a foot of the played character stops going ahead, once after each time it was behind the body.
    struct FFoot { const TCHAR* Bone; double Before; bool bWasBehind; };
    FFoot feet[] = {{TEXT("ball_l"), 0, true}, {TEXT("ball_r"), 0, true}};
    TArray<int32> steps, births;
    TSet<const ULiberaEffectComponent*> dustBefore;
    const auto newDust = [&]
    {
        auto born = 0;
        TSet<const ULiberaEffectComponent*> now;
        for (TActorIterator<AActor> actor(world); actor; ++actor)
        {
            TArray<ULiberaEffectComponent*> effects;
            actor->GetComponents(effects);
            for (const auto* effect : effects)
                if (effect->Package == dust)
                {
                    now.Add(effect);
                    born += !dustBefore.Contains(effect);
                }
        }
        dustBefore = MoveTemp(now);
        return born;
    };
    auto trails = 0, trailBefore = 0, without = 0;
    const auto rounds = FMath::CeilToInt32(sample.SwingMontage->GetPlayLength() * 60);
    for (auto frame = 0; frame < rounds * 3; ++frame)
    {
        ++GFrameCounter;
        world->Tick(LEVELTICK_All, 1.0f / 60);
        world->SendAllEndOfFrameUpdates();
        const auto trailNow = count(trail);
        trails += FMath::Max(0, trailNow - trailBefore);
        without += trailNow == 0;
        trailBefore = trailNow;
        for (auto born = newDust(); born > 0; --born) births.Add(frame);
        for (auto& foot : feet)
        {
            const auto ahead = walker->GetSocketTransform(foot.Bone, RTS_Component).GetLocation().Y
                - walker->GetSocketTransform(TEXT("pelvis"), RTS_Component).GetLocation().Y;
            if (foot.bWasBehind && ahead > 0 && ahead < foot.Before)
            {
                steps.Add(frame);
                foot.bWasBehind = false;
            }
            foot.bWasBehind |= ahead < 0;
            foot.Before = ahead;
        }
        if (!pictures) continue;
        LiberaTestFrame::End();
        if (frame == 5 || frame == rounds) // the first pictures start the shaders
        {
            view->CaptureScene();
            FlushRenderingCommands();
            if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
            FAssetCompilingManager::Get().FinishAllCompilation();
        }
        if (frame >= rounds * 2 && frame % 2 == 0) shoot(FString::Printf(TEXT("%s_%03d"), pictureName, frame - rounds * 2));
    }
    test.AddInfo(FString::Printf(TEXT("%d trails, %d steps, %d frames without a trail"), trails, steps.Num(), without));
    test.TestEqual(TEXT("one trail in each swing"), trails, 3);
    // The swing is our own: a bone that it does not turn has no track, which could only be a copy of an animation of the engine.
    const auto* model = sample.Swing->GetDataModel();
    test.TestEqual(TEXT("tracks of the swing"), model->GetNumBoneTracks(), 15);
    for (const auto* bone : {TEXT("head"), TEXT("neck_01"), TEXT("clavicle_r"), TEXT("index_01_r")})
        test.TestFalse(FString(TEXT("no track of ")) + bone, model->IsValidBoneTrackName(bone));
    const auto countNear = [](const TArray<int32>& all, int32 frame)
    {
        auto found = 0;
        for (const auto at : all) found += FMath::Abs(at - frame) <= 6;
        return found;
    };
    // Dust that belongs to a step just before the first or just after the last frame has no step here, and the other way around.
    const auto inside = [&](int32 frame) { return frame > 6 && frame < rounds * 3 - 7; };
    test.TestTrue(TEXT("the walk has steps"), steps.Num() >= 6);
    for (const auto step : steps)
        if (inside(step)) test.TestEqual(FString::Printf(TEXT("dust at the step of frame %d"), step), countNear(births, step), 1);
    for (const auto birth : births)
        if (inside(birth)) test.TestEqual(FString::Printf(TEXT("a step at the dust of frame %d"), birth), countNear(steps, birth), 1);
    test.TestTrue(TEXT("no trail between the swings"), without > rounds);

    // The walk goes on at 30 frames a second, with one long frame across the end of each loop: no step's dust is lost or doubled.
    const auto length = sample.WalkMontage->GetPlayLength();
    const auto* playing = walker->GetSingleNodeInstance();
    if (!test.TestNotNull(TEXT("the walk plays"), playing)) return false;
    auto born = 0, marked = 0, hitches = 0;
    for (auto frame = 0; hitches < 3 && frame < 1000; ++frame)
    {
        const auto from = playing->GetCurrentTime();
        const auto hitch = from + 1.0f / 30 >= length - 0.05f;
        const auto time = hitch ? 0.25f : 1.0f / 30;
        hitches += hitch;
        for (const auto& event : sample.WalkMontage->Notifies)
            for (const auto at : {event.GetTriggerTime(), event.GetTriggerTime() + length}) marked += at > from && at <= from + time;
        ++GFrameCounter;
        world->Tick(LEVELTICK_All, time);
        world->SendAllEndOfFrameUpdates();
        born += newDust();
    }
    test.TestEqual(TEXT("loops with a long frame at their end"), hitches, 3);
    test.TestEqual(TEXT("dust for each mark of the walk, at 30 frames a second with long frames"), born, marked);
    test.TestTrue(TEXT("marks passed"), marked >= 2 * sample.WalkMontage->Notifies.Num());
    return !test.HasAnyErrors();
}
}

bool FLiberaClipSampleTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaReferenceFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaReferenceFixtures"));
    LiberaClipSampleTests_detail::FKept kept;
    const auto package = [&](const TCHAR* name)
    {
        TArray<uint8> bytes;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        kept.Emplace(asset);
        TestTrue(FString(TEXT("Read ")) + name, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, name)));
        TestEqual(FString(TEXT("Accept ")) + name, asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok);
        return asset;
    };
    auto* trail = package(TEXT("SwordTrail.lfxp"));
    auto* dust = package(TEXT("FootstepDust.lfxp"));
    FLiberaClipSample sample;
    if (HasAnyErrors() || !TestTrue(TEXT("The engine's character"), sample.Make([](const TCHAR*) { return GetTransientPackage(); }, trail, dust)))
        return false;
    for (UObject* object : TArray<UObject*>{sample.Mesh, sample.Swing, sample.SwingMontage, sample.WalkMontage, sample.Ground}) kept.Emplace(object);
    return LiberaClipSampleTests_detail::play(*this, sample, trail, dust, TEXT("clips"));
}

// The same with the assets that the plugin ships. When they are out of date: Tools/Write-UnrealClipSample.py.
bool FLiberaClipSampleShippedTest::RunTest(const FString&)
{
    FLiberaClipSample sample;
    ULiberaSpawnableAsset* trail = nullptr;
    ULiberaSpawnableAsset* dust = nullptr;
    if (!TestTrue(TEXT("The shipped assets load"), sample.Load(trail, dust))) return false;
    LiberaClipSampleTests_detail::FKept kept;
    for (UObject* object : TArray<UObject*>{sample.Mesh, sample.Swing, sample.SwingMontage, sample.WalkMontage, sample.Ground, trail, dust}) kept.Emplace(object);

    const auto path = FString(FLiberaClipSample::Folder) + FLiberaClipSample::Level;
    auto* package = LoadPackage(nullptr, *path, LOAD_None);
    const auto* level = package ? UWorld::FindWorldInPackage(package) : nullptr;
    if (!TestNotNull(TEXT("The shipped level"), level)) return false;
    TArray<const UObject*> played;
    for (const auto& actor : level->PersistentLevel->Actors)
        if (const auto* body = actor ? actor->FindComponentByClass<USkeletalMeshComponent>() : nullptr) played.Add(body->AnimationData.AnimToPlay);
    TestTrue(TEXT("Its characters play the two montages"), played.Num() == 2 && played.Contains(sample.SwingMontage) && played.Contains(sample.WalkMontage));
    return LiberaClipSampleTests_detail::play(*this, sample, trail, dust, TEXT("shipped"));
}
#endif
