#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGameApiScene.h"
#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Async/Async.h"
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
#include "liberafx/engine/Package/LbSpawnablePackage.h"

// #290 (docs/design/game-api.md §3 and the scenario of §4, the rows of stage A2): the Libera Effect component's states,
// play / play again / pause / resume / restart / finish / stop, Signals and properties by name, a package that cannot
// play and one that waits for a library. The same table as Godot's game_api_smoke and Unity's LiberaGameApiVerification.
// Fixtures: StartSignalOver.lfxp (On Start -> Output Signal "born", ends by itself), RootGameIo.lfxp (Input Property "position", Input Signal "trigger" -> Output Signal "finished", Output
// Property "tint"), NestedReports.lfxp beside it, finish-cpu-rockets.lfxp and finish-launch.lfxp (Tests/FinishFixtures.cs), and
// gpu-point-set-library-soft.lfxp (one soft library slot; it plays GPU particles, so that row needs a real RHI).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGameApiTest, "Libera.Runtime.GameApi",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaGameApiTest
{
// #589: what a game does when it has loaded the asset. Before any play of it.
static void ReadsAtLoad(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    const auto readings = liberafx::packageReadings();
    asset->ReadAtLoad();
    for (auto wait = 0; wait < 5000 && liberafx::packageReadings() == readings; ++wait) FPlatformProcess::Sleep(0.001f);
    scene.Check(liberafx::packageReadings() == readings + 1, TEXT("The package is read when its asset is loaded"));
    scene.Place(asset);
    if (!scene.Play()) return;
    scene.Step(3);
    scene.Check(liberafx::packageReadings() == readings + 1, TEXT("The first start reads nothing"));
}

static void PlayAndPause(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    scene.Check(effect->GetState() == ELiberaEffectState::Idle && !effect->IsPlaying() && effect->GetEffectTime() == 0, TEXT("Idle before Play"));
    scene.Check(effect->Stop() == kLbOk && effect->Finish() == kLbOk && effect->GetState() == ELiberaEffectState::Idle,
        TEXT("Stop and Finish of an idle effect do nothing"));
    const auto readings = liberafx::packageReadings(); // #652
    scene.Check(!effect->GetGameIoPorts().IsEmpty(), TEXT("The Signals and properties are known before Play"));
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
    scene.Check(liberafx::packageReadings() <= readings + 1, TEXT("The ports, a start and a restart read the package once"));
}

// The start step publishes the Output Property "tint": it comes with the first frame, never inside Play or Restart.
static void StartStep(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    auto& changed = scene.Listener->Changed;
    auto restarted = ELiberaRuntimeResult::NotReady;
    auto inside = 0;
    scene.Listener->OnAnyProperty = [&]
    {
        if (changed.Num() != 1) return;
        restarted = effect->Restart();
        inside = changed.Num() - 1;
    };
    ON_SCOPE_EXIT { scene.Listener->OnAnyProperty = nullptr; };
    if (!scene.Play()) return;
    scene.Check(changed.IsEmpty(), TEXT("What the start step publishes does not come inside Play"));
    scene.Step();
    scene.Check(changed.Num() == 1 && inside == 0 && restarted == kLbOk, TEXT("It comes with the first step, and not inside a handler's Restart"));
    scene.Step();
    scene.Check(changed.Num() == 2 && effect->IsPlaying(), TEXT("The new play tells its own, one step later"));
}

// It sends a Signal at time 0 and has nothing else to do. An idle effect lasts one step (root-as-spawnable.md): Playing until
// the next frame, which delivers the Signal and ends it. Ended by the game before that frame, it is Ending until then.
static void OverAtOnce(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    for (const auto finish : {false, true})
    {
        scene.Place(asset);
        auto* effect = scene.Effect;
        const auto state = finish ? ELiberaEffectState::Ending : ELiberaEffectState::Playing;
        auto& heard = scene.Listener->Heard;
        auto inside = ELiberaEffectState::Idle;
        scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent&) { inside = effect->GetState(); };
        if (scene.Play())
        {
            if (finish) scene.Check(effect->Finish(0) == kLbOk, TEXT("Finish before the first frame"));
            scene.Check(effect->GetState() == state && effect->IsPlaying() && heard.IsEmpty(), TEXT("Before the first frame: no event inside the call"));
            scene.Check(effect->Play() == kLbOk && effect->GetState() == state, TEXT("Play again does nothing"));
            scene.Step();
            scene.Check(heard == TArray<FString>{TEXT("born")} && inside == ELiberaEffectState::Ending && effect->GetState() == ELiberaEffectState::Finished,
                TEXT("The next frame delivers its Signal, then it is Finished"));
            scene.Step(2);
            scene.Check(heard.Num() == 1 && effect->GetState() == ELiberaEffectState::Finished, TEXT("Once"));
            scene.Check(effect->Finish(0) == kLbOk && effect->SetPaused(true) == kLbOk && effect->GetState() == ELiberaEffectState::Finished,
                TEXT("Finish and Pause of a finished effect do nothing"));
        }
        scene.Listener->OnAnySignal = nullptr;
    }
}

// The shared simulation advances on a task while the game goes on (#256). A frame in flight completes although the game
// pauses meanwhile, so a shorter frame after the pause goes on from there.
static void PausesInFlight(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    const auto start = [&](double seconds)
    {
        scene.World->bInTick = true;
        effect->TickComponent(static_cast<float>(seconds), LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(scene.World, LEVELTICK_All, static_cast<float>(seconds));
        scene.World->bInTick = false;
    };
    const auto complete = [&]
    {
        FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Broadcast(scene.World);
        FlushRenderingCommands();
    };
    if (!scene.Play()) return;
    start(4 * kLbStep);
    scene.Check(effect->GetEffectTime() == 0, TEXT("The frame is in flight"));
    scene.Check(effect->SetPaused(true) == kLbOk && effect->IsPaused(), TEXT("Pause meanwhile"));
    complete();
    scene.Check(effect->IsPaused() && FMath::IsNearlyEqual(effect->GetEffectTime(), 4 * kLbStep, 1e-5), TEXT("The frame completes"));
    scene.Step(2);
    scene.Check(FMath::IsNearlyEqual(effect->GetEffectTime(), 4 * kLbStep, 1e-5), TEXT("Then the time stands still"));
    scene.Check(effect->SetPaused(false) == kLbOk, TEXT("Resume"));
    start(kLbStep);
    complete();
    scene.Check(effect->GetState() == ELiberaEffectState::Playing && scene.Listener->Errors.IsEmpty() &&
            FMath::IsNearlyEqual(effect->GetEffectTime(), 5 * kLbStep, 1e-5),
        *FString::Printf(TEXT("A shorter frame goes on (%s)"), *effect->LastError));
    effect->Stop();
}

// From another thread a call does nothing, returns Busy and says so in the log.
static void Threads(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    const auto elsewhere = [](TFunction<ELiberaRuntimeResult()> call) { return Async(EAsyncExecution::Thread, MoveTemp(call)).Get(); };
    for (const auto* name : {TEXT("Play"), TEXT("SendSignal"), TEXT("SetPropertyFloat"), TEXT("SetPaused"), TEXT("Stop")})
        scene.Test.AddExpectedMessage(FString::Printf(TEXT("%s was called from another thread"), name), ELogVerbosity::Warning,
            EAutomationExpectedMessageFlags::Contains, 1);
    scene.Check(elsewhere([effect] { return effect->Play(); }) == ELiberaRuntimeResult::Busy && effect->GetState() == ELiberaEffectState::Idle,
        TEXT("Play from another thread"));
    if (!scene.Play()) return;
    scene.Check(elsewhere([effect] { return effect->SendSignal(TEXT("trigger")); }) == ELiberaRuntimeResult::Busy &&
            elsewhere([effect] { return effect->SetPropertyFloat(TEXT("position"), 1); }) == ELiberaRuntimeResult::Busy &&
            elsewhere([effect] { return effect->SetPaused(true); }) == ELiberaRuntimeResult::Busy &&
            elsewhere([effect] { return effect->Stop(); }) == ELiberaRuntimeResult::Busy,
        TEXT("Other calls from another thread"));
    scene.Step();
    scene.Check(effect->IsPlaying() && !effect->IsPaused() && scene.Listener->Heard.IsEmpty() && scene.Listener->Errors.IsEmpty(),
        TEXT("They did nothing"));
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

// A place comes back as it was set, whatever the effect's origin is: the owner's place, or that of SetEffectOrigin.
// Places.lfxp: "where" (World Position), "point" (Vector3) and "frame" (Matrix), each given back as "...Out"; "relative"
// (where) and "owner" (the Owner Matrix) are numbers relative to the origin, which ConvertEffectToWorld takes.
static void Places(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    const auto ownerPlace = FTransform(FRotator(10, 130, 20), FVector(500, 200, -300));
    const auto place = FVector(120, -340, 560);
    const auto frame = FTransform(FRotator(25, -40, 70), FVector(-70, 80, 90), FVector(1, 2, 3));
    for (const auto chosen : {false, true})
    {
        scene.Place(asset);
        auto* effect = scene.Effect;
        effect->SetWorldTransform(ownerPlace);
        const auto origin = chosen ? FVector(-1000, 2000, 400) : ownerPlace.GetLocation();
        if (chosen) effect->SetEffectOrigin(origin);
        if (!scene.Play()) return;
        const auto say = [&](const TCHAR* what) { return FString::Printf(TEXT("%s, origin %s"), what, chosen ? TEXT("chosen") : TEXT("at the owner")); };
        scene.Check(effect->SetPropertyLocation(TEXT("where"), place) == kLbOk && effect->SetPropertyLocation(TEXT("point"), place) == kLbOk &&
                effect->SetPropertyTransform(TEXT("frame"), frame) == kLbOk, *say(TEXT("Set the places")));
        scene.Step(2);
        scene.Check(effect->EffectLocationToWorld(FVector::ZeroVector).Equals(origin, 1e-2), *say(TEXT("The effect's origin")));
        for (const auto* name : {TEXT("where"), TEXT("whereOut"), TEXT("point"), TEXT("pointOut")})
        {
            auto location = FVector::ZeroVector;
            scene.Check(effect->GetPropertyLocation(name, location) == kLbOk && location.Equals(place, 1e-2),
                *(say(name) + TEXT(": ") + location.ToString()));
        }
        for (const auto* name : {TEXT("frame"), TEXT("frameOut")})
        {
            auto transform = FTransform::Identity;
            scene.Check(effect->GetPropertyTransform(name, transform) == kLbOk && transform.Equals(frame, 1e-2),
                *(say(name) + TEXT(": ") + transform.ToString()));
        }
        TArray<double> values, world;
        scene.Check(effect->GetPropertyValues(TEXT("relative"), values) == kLbOk && values.Num() == 3 &&
                effect->EffectLocationToWorld(FVector(values[0], values[1], values[2])).Equals(place, 1e-2),
            *say(TEXT("Numbers relative to the origin, converted")));
        scene.Check(effect->GetPropertyValues(TEXT("owner"), values) == kLbOk &&
                effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Transform, values, world) == kLbOk && world.Num() == 16 &&
                FVector(world[3], world[7], world[11]).Equals(ownerPlace.GetLocation(), 1e-2),
            *say(TEXT("The Owner Matrix, converted")));
    }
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
    // Its handler runs in the last frame: Ending, not yet Finished. A pause there does not stay on the finished effect.
    auto last = ELiberaEffectState::Idle;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent&)
    {
        last = effect->GetState();
        effect->SetPaused(true);
    };
    for (frames = 0; effect->GetState() != ELiberaEffectState::Finished && frames < 120; ++frames) scene.Step();
    scene.Check(effect->GetState() == ELiberaEffectState::Finished && scene.Listener->Heard == TArray<FString>{TEXT("finished")},
        TEXT("It ends, and its last Output Signal arrives"));
    scene.Listener->OnAnySignal = nullptr;
    scene.Check(last == ELiberaEffectState::Ending && !effect->IsPaused(), TEXT("Ending in the last frame's handler, not paused after it"));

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

    // A handler forces instance 1 and restarts: the new play has an instance 1 of its own, whose reports arrive.
    scene.Place(asset);
    effect = scene.Effect;
    auto restarted = ELiberaRuntimeResult::NotReady;
    auto heard = 0;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent&)
    {
        ++heard;
        if (restarted != ELiberaRuntimeResult::NotReady) return;
        restarted = effect->ForceTerminateChild(outer, 1);
        if (restarted == kLbOk) restarted = effect->Restart();
    };
    if (!scene.Play()) return;
    for (auto play = 0; play < 2; ++play)
    {
        scene.Check(effect->SetPropertyFloat(TEXT("Life"), 10) == kLbOk, TEXT("How long the instances live"));
        scene.Step();
        scene.Check(effect->SendSignalFloat(TEXT("Go"), 1) == kLbOk, TEXT("One outer instance"));
        scene.Step(2);
        heard = 0;
        scene.Check(effect->SendSignal(TEXT("Ping")) == kLbOk, TEXT("Both report"));
        scene.Step();
        scene.Check(restarted == kLbOk && heard == play + 1, *FString::Printf(TEXT("Play %d: %d report(s) heard"), play, heard));
    }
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
    scene.Step(); // what the refused starts tell
    auto seen = ELiberaEffectState::Idle;
    scene.Listener->OnAnyError = [&]
    {
        seen = effect->GetState();
        effect->Stop();
    };
    scene.Check(effect->Play() != kLbOk && seen == ELiberaEffectState::Idle && effect->GetState() == ELiberaEffectState::Failed,
        TEXT("The call says it at once, and no handler runs inside it"));
    scene.Step();
    scene.Check(seen == ELiberaEffectState::Failed && effect->GetState() == ELiberaEffectState::Idle, TEXT("An Error handler reads Failed, and its Stop holds"));
    scene.Listener->OnAnyError = nullptr;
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

// #416: a game gives the component another package while the one before waits for a library. It waits on; Restart takes the new one.
static void AnotherEffectWhileWaiting(FGameScene& scene, const FString& directory, ULiberaSpawnableAsset* other)
{
    TArray<uint8> bytes;
    if (!scene.Check(FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-point-set-library-soft.lfxp"))), TEXT("Read the effect that waits"))) return;
    bytes[28] = 0; // as FGameScene::Read
    bytes[22] |= 1; // Truly Random (LbSpawnablePackage.h): this world has no game instance, so the shared source always gives 0
    auto* waiting = NewObject<ULiberaSpawnableAsset>();
    if (!scene.Check(waiting->SetPackageBytes(bytes) == kLbOk, TEXT("Accept the effect that waits"))) return;
    scene.Place(nullptr);
    auto* component = NewObject<ULiberaEffectComponent>(scene.Actor);
    component->bAutoPlay = false;
    component->Package = waiting;
    component->RegisterComponent();
    (void)component->Play();
    scene.Check(component->GetState() == ELiberaEffectState::Loading, TEXT("Its library is not bound"));
    const auto waited = component->GetInstanceSeed();
    component->Package = other;
    const auto step = [&] { for (auto frame = 0; frame < 2; ++frame) component->TickComponent(static_cast<float>(kLbStep), LEVELTICK_All, &component->PrimaryComponentTick); };
    step();
    scene.Check(component->GetState() == ELiberaEffectState::Loading && component->GetInstanceSeed() == waited, TEXT("The one before waits on, with its seed"));
    scene.Check(component->Restart() == kLbOk, TEXT("Restart takes the other effect"));
    step();
    scene.Check(component->IsPlaying(), *FString::Printf(TEXT("The other effect plays (%s)"), *component->LastError));
    const auto played = component->GetInstanceSeed();
    scene.Check(component->Restart() == kLbOk && waited != 0 && played != waited && played == component->GetInstanceSeed(),
        *FString::Printf(TEXT("Its own seed is %lld; it played with %lld, and the one before waited with %lld"), component->GetInstanceSeed(), played, waited));
    component->Stop();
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
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(scene.World); };
    auto* asset = scene.Read(gameIo);
    auto* rockets = scene.Read(FPaths::Combine(finish, TEXT("finish-cpu-rockets.lfxp")));
    auto* launch = scene.Read(FPaths::Combine(finish, TEXT("finish-launch.lfxp")));
    if (!asset || !rockets || !launch) return false;
    ReadsAtLoad(scene, asset);
    PlayAndPause(scene, asset);
    StartStep(scene, asset);
    if (auto* over = scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("StartSignalOver.lfxp")))) OverAtOnce(scene, over);
    PausesInFlight(scene, asset);
    Threads(scene, asset);
    Names(scene, asset);
    TakesNames(scene, asset);
    if (auto* places = scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("Places.lfxp")))) Places(scene, places);
    Stops(scene, asset);
    Finishes(scene, rockets, launch);
    ForcesAGroup(scene, FPaths::GetPath(gameIo));
    if (auto* signals = scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("SignalBindings.lfxp")))) BindsSignals(scene, signals);
    if (auto* particles = scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("ParticleSignals.lfxp")))) HearsParticles(scene, particles);
    Fails(scene, asset);
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The effect that waits for a library has GPU particles."));
    WaitsForLibrary(scene, pointSet);
    AnotherEffectWhileWaiting(scene, pointSet, asset);
    return !HasAnyErrors();
}
#endif
