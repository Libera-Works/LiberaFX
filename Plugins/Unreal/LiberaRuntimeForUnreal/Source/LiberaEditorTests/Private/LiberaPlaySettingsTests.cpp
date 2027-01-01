#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/LiberaEffectPlayPrivate.h"
#include "Engine/Engine.h"
#include "LiberaGameTagsLibrary.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// docs/design/unreal-one-component.md, risk 3: a play reads the settings of its component. Each one is changed here while the effect plays, by
// writing the property, and the test says when it counts: in the next frame, or from the next Play. Bone slots: Libera.Runtime.BoneSlot. Skip Unseen
// Draws: Libera.Runtime.VisibilitySkip, where a view draws. What the host gets: Libera.Runtime.HostSettingsWhilePlaying. What counts as a jump of
// the owner: Libera.Runtime.JumpSettingsWhilePlaying.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPlaySettingsTest, "Libera.Runtime.SettingsWhilePlaying",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPlaySettingsTest::RunTest(const FString&)
{
    using namespace LiberaGameApiTest;
    auto folder = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), folder)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(scene.World);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(scene.World);
        GEngine->DestroyWorldContext(scene.World);
    };
    auto* fountain = scene.Read(FPaths::Combine(folder, TEXT("CpuFountain-100.lfxp")));
    auto* listens = scene.Read(FPaths::Combine(folder, TEXT("CpuPool-gameio.lfxp")));
    if (!fountain || !listens) return false;
    scene.Place(fountain);
    if (!scene.Play()) return false;
    scene.Step(5);
    auto& effect = *scene.Effect;
    auto& play = *effect.GetPlay();

    // ---- In the next frame ----
    const auto advances = [&]
    {
        const auto before = effect.GetEffectTime();
        scene.Step();
        return effect.GetEffectTime() - before;
    };
    TestEqual(TEXT("A frame of effect time"), advances(), kLbStep, 1e-4);
    effect.TimeScale = 2;
    TestEqual(TEXT("Time Scale counts in the next frame"), advances(), 2 * kLbStep, 1e-4);
    effect.TimeScale = 1;

    auto* camera = NewObject<UCameraComponent>(scene.Actor);
    camera->SetWorldLocation(FVector(1, 2, 3));
    TestFalse(TEXT("No camera without a player"), SampleLiberaGameView(play).bValid);
    effect.EffectCameraOverride = camera;
    TestTrue(TEXT("Effect Camera Override counts at once"), SampleLiberaGameView(play).Transform.GetLocation().Equals(FVector(1, 2, 3)));

    // ---- From the next Play ----
    const auto tag = TArray<FString>{TEXT("Later")};
    const auto tagged = [&] { return ULiberaGameTagsLibrary::FindEffectsByGameTags(scene.World, tag, false, {}).Num(); };
    const auto metre = [&] { return (effect.EffectLocationToWorld(FVector(1, 0, 0)) - effect.EffectLocationToWorld(FVector::ZeroVector)).Size(); };
    const auto seed = effect.GetInstanceSeed();
    const auto wanted = seed == 77 ? int64(78) : int64(77);
    effect.GameTags = tag;
    effect.HostUnitsPerMetre = 50;
    effect.bOverrideSeed = true;
    effect.Seed = wanted;
    effect.bUseRealTime = true;
    scene.World->DeltaRealTimeSeconds = 0.25;
    effect.AssetBindings.Add({TEXT("nothing"), fountain});
    TestEqual(TEXT("Another package is taken"), effect.SetPackage(listens), kLbOk);
    const auto id = effect.GetEffectId();
    TestEqual(TEXT("Use Real Time waits for the next Play"), advances(), kLbStep, 1e-4);
    TestEqual(TEXT("What plays goes on"), effect.GetEffectId(), id);
    TestEqual(TEXT("Game Tags wait"), tagged(), 0);
    TestEqual(TEXT("Host Units Per Metre waits"), metre(), 100.0, 1e-3);
    TestEqual(TEXT("The seed waits"), effect.GetInstanceSeed(), seed);
    TestEqual(TEXT("Asset Bindings wait"), play.AssetBindings.Num(), 0);
    TestEqual(TEXT("Package waits: the first effect has no such Signal"), effect.SendSignal(TEXT("trigger")), ELiberaRuntimeResult::NodeNotFound);

    if (!TestEqual(TEXT("Restart"), effect.Restart(), kLbOk)) return false;
    TestEqual(TEXT("Use Real Time counts"), advances(), 0.25, 1e-4);
    TestEqual(TEXT("Game Tags count"), tagged(), 1);
    TestEqual(TEXT("Host Units Per Metre counts"), metre(), 50.0, 1e-3);
    TestEqual(TEXT("The seed counts"), effect.GetInstanceSeed(), wanted);
    TestEqual(TEXT("Asset Bindings count"), play.AssetBindings.Num(), 1);
    TestEqual(TEXT("Package counts"), effect.SendSignal(TEXT("trigger")), kLbOk);

    // The report of the preview: asked for while it plays, it is there when the play ends.
    effect.bKeepsPreviewReport = true;
    effect.Stop();
    TestFalse(TEXT("Keeps Preview Report counts for the play that runs"), effect.GetPreviewReport().IsEmpty());
    return true;
}
#endif
