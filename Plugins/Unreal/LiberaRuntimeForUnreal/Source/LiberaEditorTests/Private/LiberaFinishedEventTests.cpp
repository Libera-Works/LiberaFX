#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "LiberaEffectActor.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

// #290: what the playback table (Libera.Runtime.PlaybackTable) cannot say of On Finished, because it needs a component or an actor: one
// that goes, handlers that destroy actors, and When Finished. The same rows as Godot's finished_event_smoke. RootGameIo.lfxp plays until
// it is stopped; StartSignalOver.lfxp sends one Signal and is over.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFinishedEventTest, "Libera.Runtime.FinishedEvent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaFinishedEventTest
{
using namespace LiberaGameApiTest;

struct FEndScene : FGameScene
{
    TArray<FString> Ends;
    TStrongObjectPtr<ULiberaFinishTestListener> Ear;

    void Listen(ULiberaEffectComponent* effect, TFunction<void(ELiberaFinishReason)> then = nullptr)
    {
        Ends.Reset();
        Ear.Reset(NewObject<ULiberaFinishTestListener>());
        Ear->OnAnySignal = [this](const FLiberaGameIoEvent&) { Ends.Add(TEXT("signal")); };
        Ear->OnAnyEnd = [this, weak = TWeakObjectPtr<ULiberaEffectComponent>(effect), then](ELiberaFinishReason reason)
        {
            Ends.Add(StaticEnum<ELiberaFinishReason>()->GetNameStringByValue(static_cast<int64>(reason)) + TEXT(" ") +
                StaticEnum<ELiberaEffectState>()->GetNameStringByValue(static_cast<int64>(weak->GetState())));
            if (then) then(reason);
        };
        effect->OnSignal.AddDynamic(Ear.Get(), &ULiberaFinishTestListener::Hear);
        effect->OnFinished.AddDynamic(Ear.Get(), &ULiberaFinishTestListener::HearEnd);
    }

    void PlaceHeard(ULiberaSpawnableAsset* asset, TFunction<void(ELiberaFinishReason)> then = nullptr)
    {
        Place(asset);
        Listen(Effect, MoveTemp(then));
    }

    // The effects of a world, which may be gone after any of them.
    void Frames(int32 count)
    {
        for (auto frame = 0; frame < count; ++frame)
        {
            auto effects = TArray<TWeakObjectPtr<ULiberaEffectComponent>>{};
            for (TObjectIterator<ULiberaEffectComponent> it; it; ++it)
                if (it->GetWorld() == World && it->IsRegistered()) effects.Add(*it);
            for (const auto& effect : effects)
                if (effect.IsValid() && effect->IsComponentTickEnabled())
                    effect->TickComponent(static_cast<float>(kLbStep), LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
            FWorldDelegates::OnWorldTickEnd.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep)); // the frame of a level without an effect
            FlushRenderingCommands();
        }
    }

    void Heard(const TCHAR* when, const TCHAR* expected) { Test.TestEqual(when, FString::Join(Ends, TEXT(", ")), FString(expected)); }
};

static void ComponentGoes(FEndScene& scene, ULiberaSpawnableAsset* endless)
{
    for (const auto actor : {false, true})
    {
        scene.PlaceHeard(endless);
        if (!scene.Play()) return;
        scene.Frames(1);
        if (actor) scene.Actor->Destroy();
        else scene.Effect->DestroyComponent();
        scene.Frames(2);
        scene.Heard(TEXT("A component that is destroyed tells nothing"), TEXT(""));
        scene.Actor = nullptr;
    }
}

// The handler destroys its own actor and that of the effect beside it, or plays again.
static void EndsInAHandler(FEndScene& scene, ULiberaSpawnableAsset* brief)
{
    {
        scene.Place(brief);
        const auto second = TWeakObjectPtr<AActor>(scene.Actor);
        auto* other = scene.Effect;
        scene.Actor = nullptr;
        scene.PlaceHeard(brief, [&scene, second](ELiberaFinishReason)
        {
            scene.Actor->Destroy();
            if (second.IsValid()) second->Destroy();
            CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        });
        const auto first = TWeakObjectPtr<AActor>(scene.Actor);
        if (!scene.Play()) return;
        scene.Check(other->Play() == kLbOk, TEXT("Play the second"));
        scene.Frames(4);
        scene.Heard(TEXT("Destroyed in the handler"), TEXT("signal, Ended Finished"));
        scene.Check(!first.IsValid() && !second.IsValid(), TEXT("Both actors are gone"));
        scene.Actor = nullptr;
    }

    scene.PlaceHeard(nullptr, [&](ELiberaFinishReason) { scene.Effect->Play(); }); // it fails again each time
    scene.Effect->Play();
    scene.Frames(3);
    scene.Test.TestEqual(TEXT("One end a frame, and the frames go on"), scene.Ends.Num(), 3);
}

static void WhenFinished(FEndScene& scene, ULiberaSpawnableAsset* endless, ULiberaSpawnableAsset* brief)
{
    scene.PlaceHeard(brief);
    scene.Check(scene.Effect->WhenFinished == ELiberaWhenFinished::Nothing, TEXT("Nothing, unless it is chosen"));
    scene.Effect->WhenFinished = ELiberaWhenFinished::Hide;
    if (!scene.Play()) return;
    scene.Frames(4);
    scene.Check(scene.Effect->bHiddenInGame, TEXT("Hide hides the component"));
    if (!scene.Play()) return;
    scene.Check(!scene.Effect->bHiddenInGame, TEXT("The next Play shows it again"));

    scene.PlaceHeard(endless);
    scene.Effect->WhenFinished = ELiberaWhenFinished::Destroy;
    if (!scene.Play()) return;
    scene.Frames(1);
    scene.Effect->Restart();
    scene.Frames(3);
    scene.Check(IsValid(scene.Effect) && scene.Effect->IsPlaying(), TEXT("A Restart does not destroy it"));
    scene.Effect->Stop();
    scene.Frames(1);
    scene.Check(!IsValid(scene.Effect) && IsValid(scene.Actor), TEXT("Destroy, after Stop too: the component, not an actor of the game"));

    auto* placed = scene.World->SpawnActor<ALiberaEffectActor>();
    placed->EffectComponent->SetPackage(brief);
    placed->EffectComponent->WhenFinished = ELiberaWhenFinished::Destroy;
    placed->EffectComponent->Play();
    scene.Frames(4);
    scene.Check(!IsValid(placed), TEXT("A Libera Effect actor goes with its effect"));
}
}

bool FLiberaFinishedEventTest::RunTest(const FString&)
{
    using namespace LiberaFinishedEventTest;
    FString gameIo;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), gameIo)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    AddExpectedError(TEXT("LIBERA FX|Libera Effect"), EAutomationExpectedErrorFlags::Contains, -1);
    auto* instance = NewObject<UGameInstance>(GEngine);
    instance->AddToRoot();
    instance->Init();
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FEndScene{{*this}};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    scene.World->SetGameInstance(instance);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(scene.World);
        instance->Shutdown();
        instance->RemoveFromRoot();
    };
    const auto endless = TStrongObjectPtr<ULiberaSpawnableAsset>(scene.Read(gameIo));
    const auto brief = TStrongObjectPtr<ULiberaSpawnableAsset>(scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("StartSignalOver.lfxp"))));
    if (!endless || !brief) return false;
    ComponentGoes(scene, endless.Get());
    EndsInAHandler(scene, brief.Get());
    WhenFinished(scene, endless.Get(), brief.Get());
    return !HasAnyErrors();
}
#endif
