#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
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
#include "Render/LiberaPostProcess.h"
#include "Render/LiberaPostProcessViewBlocks.h"
#include "RenderingThread.h"
#include "Engine/Scene.h"

// #112 Post Process in a real Unreal world: an effect with two Post Process Screens 10 m in front of the camera.
// Its flash Screen fades between 5 and 15 m (weight .5 there) and an Override vignette .5 sits below it; the
// merged block goes into the view's final post-process settings. Fixture: `CommentImageSmokeTests
// --post-process-fixtures <new dir>` (post-process.lfxp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPostProcessTest, "Libera.Runtime.PostProcess",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLiberaPostProcessTest::RunTest(const FString &)
{
    // The settings mapping needs no fixture.
    {
        FPostProcessSettings settings;
        const auto exposure = settings.AutoExposureBias;
        float block[16] = {1, -.5f, 0, 0, 0, 0, .25f, .01f, .5f, 0, 0, 0, .5f, .5f, 1, 0};
        ApplyLiberaPostProcess(settings, block);
        TestTrue(TEXT("Exposure adds"), FMath::IsNearlyEqual(settings.AutoExposureBias, exposure + 1));
        TestTrue(TEXT("Saturation scales"), FMath::IsNearlyEqual(settings.ColorSaturation.W, .5));
        TestTrue(TEXT("Vignette takes the larger"), settings.VignetteIntensity >= .25f);
        TestTrue(TEXT("Aberration in percent"), settings.SceneFringeIntensity >= 1.0f - 1e-4f);
        TestTrue(TEXT("Flash adds as a colour offset"), FMath::IsNearlyEqual(settings.ColorOffset.X, .5));
    }

    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPostProcessFixtures="), directory))
    {
        AddWarning(TEXT("Post Process fixtures not supplied; pass -LiberaPostProcessFixtures=<dir> to execute this test."));
        return true;
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read post-process.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("post-process.lfxp")))))
        return false;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { world->DestroyWorld(false); };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    // The default effect axes and units (100 per metre): the actor is 10 m along the camera's forward (+X).
    actor->SetActorLocation(FVector(1000, 0, 0));
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(TEXT("Play"), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    for (auto step = 0; step < 30; ++step)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    auto *subsystem = world->GetSubsystem<ULiberaPostProcessSubsystem>();
    if (!TestNotNull(TEXT("Post Process subsystem"), subsystem)) return false;
    float block[16];
    // 90 degrees vertical, 16:9, 10 cm near (#124 host projection).
    const auto perspective = FVector4d(0, FMath::DegreesToRadians(90.0), 16.0 / 9.0, 10);
    if (!TestTrue(TEXT("The Screens take part"), subsystem->MergeForCamera(FVector::ZeroVector, FRotator::ZeroRotator,
            perspective, block)))
        return false;
    AddInfo(FString::Printf(TEXT("Post Process exposure %f vignette %f flash %f blur %f,%f (time %f)"), block[0], block[6], block[8],
        block[12], block[13], effect->TimeSeconds));
    TestTrue(TEXT("Exposure 1 at weight .5"), FMath::IsNearlyEqual(block[0], .5f, 1e-3f));
    TestTrue(TEXT("Override vignette .5"), FMath::IsNearlyEqual(block[6], .5f, 1e-3f));
    TestTrue(TEXT("Flash follows time at weight .5"), FMath::IsNearlyEqual(block[8], static_cast<float>(effect->TimeSeconds) * .5f, 2e-2f));
    TestTrue(TEXT("Blur centre on the effect"), FMath::IsNearlyEqual(block[12], .5f, 1e-3f) && FMath::IsNearlyEqual(block[13], .5f, 1e-3f));
    TestFalse(TEXT("Facing away, the flash fades off screen"), subsystem->MergeForCamera(FVector::ZeroVector, FRotator(0, 180, 0),
        perspective, block) && block[0] > 1e-3f);
    effect->Stop();
    return !HasAnyErrors();
}
// #112 Post Process: the per-view block SetupView submits on the game thread reaches the render-thread store the
// Libera pass reads (radial blur, distortion), and an inactive view drops it. No fixture, no rendering.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPostProcessViewBlocksTest, "Libera.Runtime.PostProcessViewBlocks",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLiberaPostProcessViewBlocksTest::RunTest(const FString &)
{
    auto blocks = MakeShared<FLiberaPostProcessViewBlocks, ESPMode::ThreadSafe>();
    float block[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, .75f, .25f, .6f, 0, 0};
    auto read = [&blocks](uint32 viewKey, float out[16])
    {
        auto found = false;
        ENQUEUE_RENDER_COMMAND(LiberaPostProcessViewBlocksTest)([blocks, viewKey, out, &found](FRHICommandListImmediate &)
        {
            found = blocks->Find(viewKey, out);
        });
        FlushRenderingCommands();
        return found;
    };
    blocks->Submit(7, true, block);
    float seen[16] = {};
    if (TestTrue(TEXT("The active block reaches the render thread"), read(7, seen)))
    {
        TestTrue(TEXT("Radial blur strength"), FMath::IsNearlyEqual(seen[11], .75f));
        TestTrue(TEXT("Radial blur centre"), FMath::IsNearlyEqual(seen[12], .25f) && FMath::IsNearlyEqual(seen[13], .6f));
    }
    TestFalse(TEXT("Other views see nothing"), read(8, seen));
    blocks->Submit(0, true, block);
    TestFalse(TEXT("Views without a view state are not tracked"), read(0, seen));
    blocks->Submit(7, false, block);
    TestFalse(TEXT("An inactive view drops its block"), read(7, seen));
    return !HasAnyErrors();
}
#endif
