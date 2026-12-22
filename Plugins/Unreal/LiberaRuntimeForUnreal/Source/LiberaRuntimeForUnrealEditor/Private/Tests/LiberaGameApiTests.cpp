#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectComponent.h"
#include "LiberaFinishTestListener.h"
#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "RenderingThread.h"

// #290 (docs/design/game-api.md §3 and the scenario of §4, the rows of stage A2): the Libera Effect component's states,
// play / play again / pause / resume / restart / finish / stop, Signals and properties by name, a package that cannot
// play and one that waits for a library. The same table as Godot's game_api_smoke and Unity's LiberaGameApiVerification.
// Fixtures: RootGameIo.lfxp (Input Property "position", Input Signal "trigger" -> Output Signal "finished", Output
// Property "tint"), NestedReports.lfxp beside it, finish-cpu-rockets.lfxp and finish-launch.lfxp (Tests/FinishFixtures.cs), and
// gpu-point-set-library-soft.lfxp (one soft library slot; it plays GPU particles, so that row needs a real RHI).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGameApiTest, "Libera.Runtime.GameApi",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaGameApiTest
{
constexpr auto kLbStep = 1.0 / 60;
constexpr auto kLbOk = ELiberaRuntimeResult::Ok;

struct FGameScene
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    AActor* Actor = nullptr;
    ULiberaEffectComponent* Effect = nullptr;
    ULiberaFinishTestListener* Listener = nullptr;

    bool Check(bool condition, const TCHAR* what) { return Test.TestTrue(what, condition); }

    ULiberaSpawnableAsset* Read(const FString& file, bool manualEnd = false)
    {
        TArray<uint8> bytes;
        if (!Test.TestTrue(*FString::Printf(TEXT("Read %s"), *file), FFileHelper::LoadFileToArray(bytes, *file))) return nullptr;
        if (manualEnd) bytes[28] = 0; // root GPU particles need a manually ended root, as in the Point Set GPU test
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        return Test.TestEqual(TEXT("Accept the package"), asset->SetPackageBytes(bytes), kLbOk) ? asset : nullptr;
    }

    void Place(ULiberaSpawnableAsset* asset)
    {
        if (Actor) Actor->Destroy();
        Actor = World->SpawnActor<AActor>();
        Effect = NewObject<ULiberaEffectComponent>(Actor);
        Effect->bAutoPlay = false;
        Effect->bUseSharedSimulation = false; // the test gives every step
        Effect->Package = asset;
        Listener = NewObject<ULiberaFinishTestListener>(Actor);
        Effect->OnSignal.AddDynamic(Listener, &ULiberaFinishTestListener::Hear);
        Effect->OnPropertyChanged.AddDynamic(Listener, &ULiberaFinishTestListener::HearProperty);
        Effect->OnError.AddDynamic(Listener, &ULiberaFinishTestListener::HearError);
        Actor->SetRootComponent(Effect);
        Effect->RegisterComponent();
    }

    bool Play() { return Test.TestEqual(*FString::Printf(TEXT("Play %s"), *Effect->LastError), Effect->Play(), kLbOk); }

    void Step(int32 count = 1)
    {
        for (auto index = 0; index < count; ++index)
        {
            // As the engine: a component whose tick is off gets none.
            if (Effect->IsComponentTickEnabled())
                Effect->TickComponent(static_cast<float>(kLbStep), LEVELTICK_All, &Effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
            FlushRenderingCommands();
        }
    }
};

static void PlayAndPause(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    scene.Check(effect->GetState() == ELiberaEffectState::Idle && !effect->IsPlaying() && effect->GetEffectTime() == 0, TEXT("Idle before Play"));
    scene.Check(effect->Stop() == kLbOk && effect->Finish() == kLbOk && effect->GetState() == ELiberaEffectState::Idle,
        TEXT("Stop and Finish of an idle effect do nothing"));
    effect->SetPaused(true);
    scene.Check(!effect->IsPaused(), TEXT("An idle effect cannot be paused"));
    scene.Check(effect->SendSignal(TEXT("trigger")) == ELiberaRuntimeResult::NotReady, TEXT("An idle effect takes no Signal"));
    if (!scene.Play()) return;
    scene.Check(effect->GetState() == ELiberaEffectState::Playing && effect->IsPlaying(), TEXT("Playing"));
    scene.Step(3);
    const auto time = effect->GetEffectTime();
    scene.Check(FMath::IsNearlyEqual(time, 3 * kLbStep, 1e-5), TEXT("The effect time in seconds"));
    scene.Check(effect->Play() == kLbOk && effect->GetEffectTime() == time, TEXT("Play on a playing effect does nothing"));
    effect->SetPaused(true);
    scene.Step(2);
    scene.Check(effect->IsPaused() && effect->IsPlaying() && effect->GetState() == ELiberaEffectState::Playing && effect->GetEffectTime() == time,
        TEXT("Paused is not a state; the time stands still"));
    scene.Check(effect->Play() == kLbOk && !effect->IsPaused() && effect->GetEffectTime() == time, TEXT("Play goes on when paused"));
    scene.Check(effect->SetTimeScale(2) == kLbOk && effect->SetTimeScale(-1) == ELiberaRuntimeResult::InvalidArgument && effect->TimeScale == 2,
        TEXT("A time scale is checked"));
    scene.Step();
    scene.Check(FMath::IsNearlyEqual(effect->GetEffectTime() - time, 2 * kLbStep, 1e-5), TEXT("Twice as fast"));
    scene.Check(effect->Restart() == kLbOk && effect->GetState() == ELiberaEffectState::Playing && effect->GetEffectTime() == 0,
        TEXT("Restart plays from 0"));
}

static void Names(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    const auto ports = effect->GetGameIoPorts();
    const auto port = [&](const TCHAR* name) { return ports.FindByPredicate([&](const FLiberaGameIoPort& item) { return item.Name == name; }); };
    const auto* position = port(TEXT("position"));
    const auto* trigger = port(TEXT("trigger"));
    const auto* tint = port(TEXT("tint"));
    const auto* finished = port(TEXT("finished"));
    scene.Check(ports.Num() == 4 && position && trigger && tint && finished && position->Width == 3 && trigger->Width == 0 &&
            position->Kind == ELiberaGameIoEventKind::InputProperty && trigger->Kind == ELiberaGameIoEventKind::InputSignal &&
            tint->Kind == ELiberaGameIoEventKind::OutputProperty && tint->bIsColor && finished->Kind == ELiberaGameIoEventKind::OutputSignal,
        TEXT("The Signals and Properties of the package, before Play"));
    TArray<double> before, values;
    scene.Check(effect->GetPropertyValues(TEXT("position"), before) == ELiberaRuntimeResult::NotReady, TEXT("No values before Play"));
    if (!scene.Play()) return;
    scene.Step();
    auto color = FLinearColor{};
    scene.Check(effect->GetPropertyValues(TEXT("position"), before) == kLbOk && before.Num() == 3, TEXT("Read an Input Property"));
    scene.Check(effect->GetPropertyColor(TEXT("tint"), color) == kLbOk, TEXT("Read an Output Property"));
    scene.Check(effect->SetPropertyLocation(TEXT("position"), FVector(100, 200, 300)) == kLbOk, TEXT("Set a location"));
    scene.Step();
    auto location = FVector::ZeroVector;
    scene.Check(effect->GetPropertyLocation(TEXT("position"), location) == kLbOk && location.Equals(FVector(100, 200, 300), 1e-3),
        TEXT("Read the location back, in world centimetres"));
    scene.Check(effect->ClearProperty(TEXT("position")) == kLbOk, TEXT("Clear it"));
    scene.Step();
    scene.Check(effect->GetPropertyValues(TEXT("position"), values) == kLbOk && values == before, TEXT("Cleared: the package's value again"));
    auto number = 0.0;
    scene.Check(effect->GetPropertyFloat(TEXT("position"), number) == ELiberaRuntimeResult::InvalidValueType, TEXT("A property has its width"));
    scene.Check(effect->GetPropertyFloat(TEXT("no such"), number) == ELiberaRuntimeResult::NodeNotFound, TEXT("No property of that name"));
    scene.Check(effect->SetPropertyFloat(TEXT("no such"), 1) != kLbOk && effect->SetPropertyFloat(TEXT("position"), 1) != kLbOk &&
            effect->ClearProperty(TEXT("no such")) != kLbOk && effect->SendSignal(TEXT("no such")) != kLbOk && effect->IsPlaying(),
        TEXT("An unknown name or a wrong value is refused, and the effect goes on"));
    scene.Listener->Heard.Reset();
    scene.Check(effect->SendSignal(TEXT("trigger")) == kLbOk && scene.Listener->Heard.IsEmpty(),
        TEXT("The answer to a Signal does not come inside the call"));
    scene.Step();
    scene.Check(scene.Listener->Heard == TArray<FString>{TEXT("finished")}, TEXT("It comes with the next step"));
}

static void Stops(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    if (!scene.Play()) return;
    scene.Step();
    scene.Check(effect->Stop() == kLbOk && effect->GetState() == ELiberaEffectState::Idle && !effect->IsPlaying() && effect->GetEffectTime() == 0,
        TEXT("Stop: Idle at once"));
    scene.Check(effect->Stop() == kLbOk, TEXT("Stop again"));
    if (!scene.Play()) return;
    scene.Check(effect->Stop(TEXT("no such")) == kLbOk && effect->GetState() == ELiberaEffectState::Idle,
        TEXT("Stop with a Signal nobody listens to is a stop"));
    if (!scene.Play()) return;
    scene.Listener->Heard.Reset();
    scene.Check(effect->Stop(TEXT("trigger")) == kLbOk && effect->IsPlaying(), TEXT("Stop with a Signal leaves the end to the effect"));
    scene.Step();
    scene.Check(scene.Listener->Heard.Num() == 1, TEXT("The effect got it"));
}

static void Finishes(FGameScene& scene, ULiberaSpawnableAsset* rockets, ULiberaSpawnableAsset* launch)
{
    scene.Place(rockets);
    auto* effect = scene.Effect;
    if (!scene.Play()) return;
    scene.Step(6);
    scene.Check(effect->Finish() == kLbOk && effect->GetState() == ELiberaEffectState::Ending && effect->IsPlaying(),
        TEXT("Finish: Ending while particles live"));
    auto frames = 0;
    for (; effect->IsPlaying() && frames < 600; ++frames) scene.Step();
    scene.Check(frames > 1 && effect->GetState() == ELiberaEffectState::Finished, TEXT("Finished once they are gone"));
    scene.Check(effect->GetEffectTime() > 6 * kLbStep, TEXT("The last time can be read"));
    scene.Check(effect->Finish() == kLbOk && effect->GetState() == ELiberaEffectState::Finished, TEXT("Finish again does nothing"));
    if (!scene.Play()) return;
    scene.Check(effect->GetState() == ELiberaEffectState::Playing && effect->GetEffectTime() == 0, TEXT("A finished effect plays from 0"));
    scene.Step(6);
    scene.Check(effect->Finish(0) == kLbOk, TEXT("Finish now"));
    scene.Step();
    scene.Check(effect->GetState() == ELiberaEffectState::Finished, TEXT("Finished with the next step"));

    // A Signal of the game ends this one: the Output Signal of its end comes although nothing advances after it.
    scene.Place(launch);
    effect = scene.Effect;
    if (!scene.Play()) return;
    scene.Step(60);
    scene.Check(effect->SendSignal(TEXT("hit")) == kLbOk && effect->IsPlaying(), TEXT("The effect takes the Signal"));
    for (frames = 0; effect->GetState() != ELiberaEffectState::Finished && frames < 120; ++frames) scene.Step();
    scene.Check(effect->GetState() == ELiberaEffectState::Finished && scene.Listener->Heard == TArray<FString>{TEXT("finished")},
        TEXT("It ends, and its last Output Signal arrives"));

    // What Finish causes does not come inside the call either.
    scene.Place(launch);
    effect = scene.Effect;
    if (!scene.Play()) return;
    scene.Step(6);
    scene.Listener->Heard.Reset();
    scene.Check(effect->Finish(0) == kLbOk && scene.Listener->Heard.IsEmpty(), TEXT("Finish calls no handler inside the call"));
}

// Two outer instances, each with one inside it, report on Ping. The handler of the first report forces the other outer
// instance: its report and that of the instance inside it are taken back, whatever their order.
static void ForcesAGroup(FGameScene& scene, const FString& directory)
{
    auto* asset = scene.Read(FPaths::Combine(directory, TEXT("NestedReports.lfxp")));
    TArray<uint8> id;
    if (!asset || !scene.Check(FFileHelper::LoadFileToArray(id, *FPaths::Combine(directory, TEXT("NestedReports.container"))) && id.Num() == 16,
                      TEXT("Read the id of the outer group"))) return;
    FGuid outer;
    scene.Check(FGuid::ParseExact(BytesToHex(id.GetData(), id.Num()), EGuidFormats::Digits, outer), TEXT("The id of the outer group"));
    scene.Place(asset);
    auto* effect = scene.Effect;
    TArray<int64> values;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event)
    {
        values.Add(event.Values.IsEmpty() ? 0 : static_cast<int64>(event.Values[0]));
        if (values.Num() == 1)
            scene.Check(effect->ForceTerminateChild(outer, 3 - values[0]) == kLbOk, TEXT("A handler forces the other outer instance"));
    };
    ON_SCOPE_EXIT { scene.Listener->OnAnySignal = nullptr; };
    if (!scene.Play()) return;
    scene.Check(effect->SetPropertyFloat(TEXT("Life"), 10) == kLbOk, TEXT("How long the instances live"));
    scene.Step();
    scene.Check(effect->SendSignalFloat(TEXT("Go"), 1) == kLbOk && effect->SendSignalFloat(TEXT("Go"), 2) == kLbOk, TEXT("Two outer instances"));
    scene.Step(2);
    scene.Check(values.IsEmpty() && effect->SendSignal(TEXT("Ping")) == kLbOk, TEXT("All four report"));
    scene.Step();
    scene.Check(values.Num() == 2 && values[0] == values[1], TEXT("Only the first outer instance and the one inside it are heard"));
    scene.Step();
    scene.Check(values.Num() == 2 && effect->IsPlaying(), TEXT("The effect goes on"));
}

static void Fails(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(nullptr);
    auto* effect = scene.Effect;
    scene.Check(effect->Play() == ELiberaRuntimeResult::NotReady && effect->GetState() == ELiberaEffectState::Failed && !effect->LastError.IsEmpty(),
        TEXT("Without a package: Failed, and it says why"));
    scene.Check(effect->GetGameIoPorts().IsEmpty(), TEXT("No Signals and Properties without a package"));
    effect->Package = NewObject<ULiberaSpawnableAsset>();
    scene.Check(effect->Play() != kLbOk && effect->GetState() == ELiberaEffectState::Failed && !effect->LastError.IsEmpty(), TEXT("An empty package: Failed"));
    effect->Package = asset;
    scene.Check(scene.Play() && effect->GetState() == ELiberaEffectState::Playing && effect->LastError.IsEmpty(), TEXT("Another package plays"));
}

static void WaitsForLibrary(FGameScene& scene, const FString& directory)
{
    auto* asset = scene.Read(FPaths::Combine(directory, TEXT("gpu-point-set-library-soft.lfxp")), true);
    if (!asset) return;
    scene.Place(asset);
    auto* effect = scene.Effect;
    scene.Check(effect->Play() == kLbOk && effect->GetState() == ELiberaEffectState::Loading && !effect->IsPlaying(),
        TEXT("Loading while the library is not bound"));
    scene.Check(effect->LastError.Contains(TEXT("'Shapes' (")), TEXT("LastError names the library"));
    scene.Check(effect->SendSignal(TEXT("any")) != kLbOk, TEXT("A Signal while loading is not kept"));
    scene.Check(effect->Stop() == kLbOk && effect->GetState() == ELiberaEffectState::Idle, TEXT("Stop cancels the wait"));
    scene.Check(effect->Play() == kLbOk, TEXT("Wait again"));
    scene.Step(2);
    scene.Check(effect->GetState() == ELiberaEffectState::Loading, TEXT("Still Loading"));
    TArray<uint8> bytes;
    FString error;
    auto* library = NewObject<ULiberaLibraryAsset>();
    library->AddToRoot();
    if (scene.Check(FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-point-set-library-small.lfxpts"))) &&
                library->SetLibraryBytes(bytes) == kLbOk && asset->SetSoftLibrary(0, library, error), TEXT("Bind the library")))
    {
        scene.Step(2);
        scene.Check(effect->GetState() == ELiberaEffectState::Playing, *FString::Printf(TEXT("It starts once the library is bound (%s)"), *effect->LastError));
    }
    effect->Stop();
    library->RemoveFromRoot();
}
}

bool FLiberaGameApiTest::RunTest(const FString&)
{
    using namespace LiberaGameApiTest;
    FString gameIo, finish, pointSet;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), gameIo)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFinishFixtures="), finish)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFinishFixtures"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), pointSet)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), scene.World)) return false;
    ON_SCOPE_EXIT { scene.World->DestroyWorld(false); };
    auto* asset = scene.Read(gameIo);
    auto* rockets = scene.Read(FPaths::Combine(finish, TEXT("finish-cpu-rockets.lfxp")));
    auto* launch = scene.Read(FPaths::Combine(finish, TEXT("finish-launch.lfxp")));
    if (!asset || !rockets || !launch) return false;
    PlayAndPause(scene, asset);
    Names(scene, asset);
    Stops(scene, asset);
    Finishes(scene, rockets, launch);
    ForcesAGroup(scene, FPaths::GetPath(gameIo));
    Fails(scene, asset);
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The effect that waits for a library has GPU particles."));
    WaitsForLibrary(scene, pointSet);
    return !HasAnyErrors();
}
#endif
