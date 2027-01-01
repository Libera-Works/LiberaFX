#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// #574: Play, Send Signal and the other calls of the game do not draw. What they changed is drawn with the frame they are in, once,
// however many calls there were and however many instances live (SpriteShots.lfxp: every "hit" is an instance with one CPU sprite).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPictureOnceTest, "Libera.Runtime.PictureOnce",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPictureOnceTest
{
constexpr auto kLbOk = ELiberaRuntimeResult::Ok;

// The game's code in the last group of the frame: the effects have asked for their frame already.
struct FLastTick : FTickFunction
{
    TFunction<void()> Call;
    virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override
    {
        if (const auto call = MoveTemp(Call)) call();
    }
    virtual FString DiagnosticMessage() override { return TEXT("LiberaPictureOnceTest::FLastTick"); }
};

struct FPictureStage
{
    FAutomationTestBase& Test;
    ULiberaSpawnableAsset* Asset;
    UWorld* World = nullptr;
    UCameraComponent* Camera = nullptr;
    FLastTick Last;

    FPictureStage(FAutomationTestBase& test, ULiberaSpawnableAsset* asset) : Test(test), Asset(asset)
    {
        const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
        World->GetWorldSettings()->NotifyBeginPlay();
        auto* actor = World->SpawnActor<AActor>();
        Camera = NewObject<UCameraComponent>(actor);
        actor->SetRootComponent(Camera);
        Camera->RegisterComponent();
        actor->SetActorLocation(FVector(-1000, 0, 0));
        Last.TickGroup = Last.EndTickGroup = TG_LastDemotable;
        Last.bCanEverTick = Last.bStartWithTickEnabled = true;
        Last.RegisterTickFunction(World->PersistentLevel);
    }
    ~FPictureStage()
    {
        Last.UnRegisterTickFunction();
        LiberaTestWorld::Destroy(World);
        GEngine->DestroyWorldContext(World);
    }
    void Tick()
    {
        ++GFrameCounter; // a tick function runs once per engine frame
        World->Tick(LEVELTICK_All, 1.0f / 60);
    }
    void Flush() { World->SendAllEndOfFrameUpdates(); } // the frame goes to the renderer
    void Frame()
    {
        Tick();
        Flush();
    }
    ULiberaEffectComponent* Place()
    {
        auto* actor = World->SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = Asset;
        effect->EffectCameraOverride = Camera;
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
        return effect;
    }
    void Play(ULiberaEffectComponent& effect) { Test.TestEqual(*FString::Printf(TEXT("Play %s"), *effect.LastError), effect.Play(), kLbOk); }
    void Hit(ULiberaEffectComponent& effect, int32 count, double x = 0)
    {
        for (auto index = 0; index < count; ++index)
            Test.TestEqual(TEXT("The Signal is taken"), effect.SendSignalLocation(FString(TEXT("hit")), FVector(x, index * 50, 0)), kLbOk);
    }
    // Sprites with something in the scene that draws them.
    int32 Drawn(ULiberaEffectComponent& effect) const
    {
        auto found = TArray<FLiberaNativePrimitiveSortInfo>{};
        effect.GetNativePrimitiveSortInfo(found);
        return found.Num();
    }
    uint32 Pictures(ULiberaEffectComponent& effect) const { return effect.GetPlay()->PicturesMade; }
};
}

bool FLiberaPictureOnceTest::RunTest(const FString&)
{
    using namespace LiberaPictureOnceTest;
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), fixture))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaInstanceLimitFixture"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("Sprites need a real RHI."));
    auto bytes = TArray<uint8>{};
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestTrue(TEXT("Read SpriteShots.lfxp"), FFileHelper::LoadFileToArray(bytes, *(FPaths::GetPath(fixture) / TEXT("SpriteShots.lfxp")))) ||
        !TestEqual(TEXT("Accept it"), asset->SetPackageBytes(bytes), kLbOk)) return false;
    {
        auto scene = FPictureStage(*this, asset);

        // Directly after the calls nothing is drawn; the end of the frame draws it, once.
        auto& effect = *scene.Place();
        scene.Play(effect);
        scene.Hit(effect, 3);
        TestEqual(TEXT("The calls draw nothing"), scene.Pictures(effect), 0u);
        TestEqual(TEXT("Three instances play"), effect.GetRenderObjectCount(), 3);
        scene.Flush();
        TestEqual(TEXT("The end of the frame draws the three"), scene.Drawn(effect), 3);
        TestEqual(TEXT("In one picture"), scene.Pictures(effect), 1u);
        scene.Flush();
        TestEqual(TEXT("A second end of the same frame draws nothing anew"), scene.Pictures(effect), 1u);

        // Before the effects tick: the advance draws them, and the end of the frame has nothing left to do.
        auto before = scene.Pictures(effect);
        scene.Hit(effect, 20);
        scene.Frame();
        TestEqual(TEXT("Twenty Signals before the tick: one picture"), scene.Pictures(effect) - before, 1u);
        TestEqual(TEXT("Of all that live"), scene.Drawn(effect), 23);

        // After it, late in the frame.
        before = scene.Pictures(effect);
        scene.Last.Call = [&] { scene.Hit(effect, 20); };
        scene.Frame();
        TestEqual(TEXT("Twenty Signals late in the frame are in its picture"), scene.Drawn(effect), 43);
        TestEqual(TEXT("Which is made once"), scene.Pictures(effect) - before, 1u);

        // An effect that starts late is in the picture of that frame.
        auto& late = *scene.Place();
        scene.Last.Call = [&]
        {
            scene.Play(late);
            scene.Hit(late, 2);
        };
        scene.Frame();
        TestEqual(TEXT("It starts late in the frame and is drawn in it"), scene.Drawn(late), 2);
        TestEqual(TEXT("Once"), scene.Pictures(late), 1u);

        // Paused: nothing advances, and the calls still show.
        TestEqual(TEXT("Pause"), late.SetPaused(true), kLbOk);
        scene.Frame();
        before = scene.Pictures(late);
        scene.Frame();
        TestEqual(TEXT("A paused effect makes no new picture"), scene.Pictures(late), before);
        const auto alive = late.GetRenderObjectCount();
        scene.Hit(late, 4);
        scene.Frame();
        TestEqual(TEXT("Four Signals begin four instances while it is paused"), late.GetRenderObjectCount(), alive + 4);
        TestEqual(TEXT("They are drawn"), scene.Drawn(late), alive + 4);
        TestEqual(TEXT("In one picture"), scene.Pictures(late) - before, 1u);

        // Behind the camera: every instance is there, also if nothing is built for it yet.
        auto& behind = *scene.Place();
        scene.Play(behind);
        scene.Frame();
        before = scene.Pictures(behind);
        scene.Hit(behind, 5, -5000);
        scene.Frame();
        TestEqual(TEXT("Behind the camera: five instances"), behind.GetRenderObjectCount(), 5);
        TestEqual(TEXT("Behind the camera: one picture"), scene.Pictures(behind) - before, 1u);

        // What ends before the frame does is never drawn.
        auto& gone = *scene.Place();
        scene.Play(gone);
        scene.Hit(gone, 1);
        gone.Stop();
        scene.Flush();
        TestEqual(TEXT("Stopped in the same frame: no picture"), scene.Pictures(gone), 0u);
        scene.Play(gone);
        scene.Hit(gone, 1);
        scene.Flush();
        TestEqual(TEXT("Started again: drawn"), scene.Drawn(gone), 1);
        auto& destroyed = *scene.Place();
        scene.Play(destroyed);
        destroyed.DestroyComponent();
        scene.Frame();
    }
    return !HasAnyErrors();
}
#endif
