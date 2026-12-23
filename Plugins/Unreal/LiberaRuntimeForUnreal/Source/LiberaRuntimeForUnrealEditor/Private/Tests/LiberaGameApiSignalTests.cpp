#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGameIoEventLibrary.h"
#include "Misc/ScopeExit.h"

// #290 (docs/design/game-api.md §9.1), each row of its table: handlers bound to one Signal, and the Output Properties they read.
// SignalBindings.lfxp: Tests/SignalPropertyTests.cs says what it does. Unity's LiberaGameApiVerification and Godot's
// game_api_signals_smoke check the same.
namespace LiberaGameApiTest
{
using FRead = ULiberaGameIoEventLibrary;
constexpr auto kLbNotReady = ELiberaRuntimeResult::NotReady;

// A handler with a body of its own; each listener is another handler.
static FLiberaSignalHandler Handler(FGameScene& scene, TFunction<void(const FLiberaGameIoEvent&)> body)
{
    auto* listener = NewObject<ULiberaFinishTestListener>(scene.Effect);
    listener->OnAnySignal = MoveTemp(body);
    auto handler = FLiberaSignalHandler{};
    handler.BindUFunction(listener, GET_FUNCTION_NAME_CHECKED(ULiberaFinishTestListener, Hear));
    return handler;
}

static double Float(const FLiberaGameIoEvent& event, const TCHAR* name)
{
    auto value = 0.0;
    return FRead::GetPropertyFloat(event, name, value) == kLbOk ? value : -1;
}

static void ReadsItsStep(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    TArray<double> ages;
    const auto age = [&](const FLiberaGameIoEvent& event) { ages.Add(Float(event, TEXT("Age"))); };
    // Before the package plays any name is taken; the start warns about the one that it does not have.
    scene.Test.AddExpectedError(TEXT("a handler is bound to the Signal 'Nope'"), EAutomationExpectedErrorFlags::Contains, 1);
    scene.Check(effect->BindSignal(TEXT("One"), Handler(scene, age)) == kLbOk && effect->BindSignal(TEXT("Two"), Handler(scene, age)) == kLbOk &&
            effect->BindSignal(TEXT("Nope"), Handler(scene, age)) == kLbOk, TEXT("Bind before Play"));
    scene.Check(effect->BindSignal(TEXT("One"), {}) == ELiberaRuntimeResult::InvalidArgument, TEXT("No handler"));
    if (!scene.Play()) return;
    scene.Step();
    scene.Check(ages.Num() == 2 && FMath::IsNearlyEqual(ages[0], 1 / 120.0, 1e-6) && FMath::IsNearlyEqual(ages[1], 2 / 120.0, 1e-6),
        TEXT("Two steps in one frame: each Signal reads the value of its own step"));
}

static void CallsInOrder(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    auto order = FString{};
    const auto first = Handler(scene, [&](const auto&) { order += TEXT("a"); });
    const auto late = Handler(scene, [&](const auto&) { order += TEXT("c"); });
    const auto second = Handler(scene, [&](const auto&)
    {
        order += TEXT("b");
        effect->UnbindSignal(TEXT("Pong"), first);
        effect->BindSignal(TEXT("Pong"), late);
    });
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event) { if (event.Name == TEXT("Pong")) order += TEXT("."); };
    ON_SCOPE_EXIT { scene.Listener->OnAnySignal = nullptr; };
    if (!scene.Play()) return;
    scene.Check(effect->BindSignal(TEXT("Pong"), first) == kLbOk && effect->BindSignal(TEXT("Pong"), second) == kLbOk &&
            effect->BindSignal(TEXT("Pong"), first) == kLbOk, TEXT("Two handlers, one of them bound twice"));
    scene.Test.AddExpectedError(TEXT("has no Output Signal 'pong'"), EAutomationExpectedErrorFlags::Contains, 1);
    scene.Check(effect->BindSignal(TEXT("pong"), first) == ELiberaRuntimeResult::NodeNotFound, TEXT("A name that the effect does not have"));
    scene.Check(effect->SendSignal(TEXT("Ping")) == kLbOk && order.IsEmpty(), TEXT("No handler inside the game's call"));
    scene.Step();
    scene.Check(order == TEXT("ab."), *FString::Printf(TEXT("In the order of binding, then On Signal; each once: %s"), *order));
    order.Reset();
    effect->SendSignal(TEXT("Ping"));
    scene.Step();
    scene.Check(order == TEXT("bc."), *FString::Printf(TEXT("What a handler binds and unbinds counts from the next event: %s"), *order));
    scene.Check(effect->UnbindSignal(TEXT("Pong"), first) == ELiberaRuntimeResult::NodeNotFound && effect->UnbindSignal(TEXT("Pong"), late) == kLbOk,
        TEXT("Unbind"));
    order.Reset();
    scene.Check(effect->Restart() == kLbOk && effect->SendSignal(TEXT("Ping")) == kLbOk, TEXT("Restart"));
    scene.Step();
    scene.Check(order == TEXT("b."), *FString::Printf(TEXT("A binding stays over Restart: %s"), *order));
}

static void ReadsEveryType(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    const auto color = FLinearColor(0.25f, 0.5f, 0.75f, 1);
    const auto place = FVector(100, 200, 300);
    const auto frame = FTransform(FRotator(0, 90, 0), FVector(10, 20, 30), FVector(1, 2, 3));
    auto called = false;
    auto kept = FLiberaGameIoEvent{};
    const auto handler = Handler(scene, [&](const FLiberaGameIoEvent& event)
    {
        called = true;
        kept = event;
        auto on = false;
        auto readColor = FLinearColor{};
        auto readPlace = FVector{};
        auto readFrame = FTransform{};
        auto values = TArray<double>{};
        auto number = 0.0;
        scene.Check(Float(event, TEXT("levelOut")) == 2.5, TEXT("A Float"));
        scene.Check(FRead::GetPropertyBool(event, TEXT("onOut"), on) == kLbOk && on, TEXT("A Bool"));
        scene.Check(FRead::GetPropertyColor(event, TEXT("tintOut"), readColor) == kLbOk && readColor.Equals(color), TEXT("A Color"));
        scene.Check(FRead::GetPropertyLocation(event, TEXT("placeOut"), readPlace) == kLbOk && readPlace.Equals(place, 1e-3), TEXT("A place"));
        scene.Check(FRead::GetPropertyTransform(event, TEXT("frameOut"), readFrame) == kLbOk && readFrame.Equals(frame, 1e-3), TEXT("A Matrix"));
        scene.Check(FRead::GetPropertyValues(event, TEXT("tintOut"), values) == kLbOk && values.Num() == 4, TEXT("The numbers"));
        scene.Check(FRead::GetPropertyFloat(event, TEXT("tintOut"), number) == ELiberaRuntimeResult::InvalidValueType, TEXT("Another type"));
        scene.Check(FRead::GetPropertyFloat(event, TEXT("Nope"), number) == ELiberaRuntimeResult::NodeNotFound, TEXT("No such Output Property"));
    });
    if (!scene.Play()) return;
    scene.Check(effect->BindSignal(TEXT("Pong"), handler) == kLbOk && effect->SetPropertyFloat(TEXT("level"), 2.5) == kLbOk &&
            effect->SetPropertyBool(TEXT("on"), true) == kLbOk && effect->SetPropertyColor(TEXT("tint"), color) == kLbOk &&
            effect->SetPropertyLocation(TEXT("place"), place) == kLbOk && effect->SetPropertyTransform(TEXT("frame"), frame) == kLbOk, TEXT("Set each type"));
    scene.Step();
    effect->SendSignal(TEXT("Ping"));
    scene.Step();
    auto number = 0.0;
    scene.Check(called && FRead::GetPropertyFloat(kept, TEXT("levelOut"), number) == kLbNotReady, TEXT("Nothing after the handler has returned"));
    const auto old = kept; // the handler keeps the next event too
    effect->SendSignal(TEXT("Ping"));
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event)
    {
        auto value = 0.0;
        scene.Check(FRead::GetPropertyFloat(old, TEXT("levelOut"), value) == kLbNotReady, TEXT("An old event reads nothing in a later handler"));
        scene.Check(Float(event, TEXT("levelOut")) == 2.5, TEXT("On Signal reads them too"));
    };
    scene.Step();
    scene.Listener->OnAnySignal = nullptr;
}

static void StopsAndRestarts(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    auto calls = 0;
    auto after = -1.0, second = -1.0;
    if (!scene.Play()) return;
    effect->SetPropertyFloat(TEXT("level"), 4);
    scene.Step();
    const auto stops = Handler(scene, [&](const FLiberaGameIoEvent& event)
    {
        ++calls;
        scene.Check(effect->Stop() == kLbOk && effect->GetState() == ELiberaEffectState::Idle, TEXT("Stop in a handler"));
        after = Float(event, TEXT("levelOut"));
    });
    const auto reads = Handler(scene, [&](const FLiberaGameIoEvent& event) { second = Float(event, TEXT("levelOut")); });
    effect->BindSignal(TEXT("Pong"), stops);
    effect->BindSignal(TEXT("Pong"), reads);
    effect->SendSignal(TEXT("Ping"));
    effect->SendSignal(TEXT("Ping"));
    scene.Step();
    scene.Check(calls == 1, TEXT("The Signal that still waited is dropped"));
    scene.Check(after == 4 && second == 4, *FString::Printf(TEXT("After Stop the event still has its values: %g, %g"), after, second));

    // Restart in the handler: the event belongs to the play before.
    effect->UnbindSignal(TEXT("Pong"), stops);
    effect->UnbindSignal(TEXT("Pong"), reads);
    auto result = kLbOk;
    const auto restarts = Handler(scene, [&](const FLiberaGameIoEvent& event)
    {
        ++calls;
        auto value = 0.0;
        scene.Check(effect->Restart() == kLbOk, TEXT("Restart in a handler"));
        result = FRead::GetPropertyFloat(event, TEXT("levelOut"), value);
    });
    if (!scene.Play()) return;
    effect->BindSignal(TEXT("Pong"), restarts);
    effect->SendSignal(TEXT("Ping"));
    scene.Step();
    scene.Check(calls == 2 && result == kLbNotReady && effect->IsPlaying(), TEXT("After Restart the event has nothing to read"));
    scene.Step();
}

static void HearsInstances(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    TArray<double> heats;
    auto instances = true;
    if (!scene.Play()) return;
    scene.Check(effect->BindSignal(TEXT("Report"), Handler(scene, [&](const FLiberaGameIoEvent& event)
    {
        heats.Add(Float(event, TEXT("Heat")));
        instances = instances && event.InstanceId != 0;
    })) == kLbOk, TEXT("The Signal of a Spawnable Group"));
    effect->SendSignalFloat(TEXT("Go"), 7);
    effect->SendSignalFloat(TEXT("Go"), 8);
    scene.Step(2);
    effect->SendSignal(TEXT("Ask"));
    scene.Step();
    scene.Check(heats == TArray<double>{7, 8} && instances, TEXT("Each instance's Signal reads its own value"));

    // A changed Output Property has no others with it.
    auto result = kLbOk;
    scene.Listener->OnAnyPropertyEvent = [&](const FLiberaGameIoEvent& event)
    {
        auto value = 0.0;
        result = FRead::GetPropertyFloat(event, TEXT("Age"), value);
    };
    scene.Step();
    scene.Listener->OnAnyPropertyEvent = nullptr;
    scene.Check(result == kLbNotReady, TEXT("The event of a property brings none"));

    // The effect goes in a handler: no crash, and the handlers after it are not called.
    auto others = 0;
    effect->BindSignal(TEXT("Pong"), Handler(scene, [&](const auto&) { scene.Actor->Destroy(); }));
    effect->BindSignal(TEXT("Pong"), Handler(scene, [&](const auto&) { ++others; }));
    effect->SendSignal(TEXT("Ping"));
    scene.Step();
    scene.Check(others == 0, TEXT("Destroying the effect in a handler ends its events"));
    scene.Actor = nullptr;
}

// #402, ParticleSignals.lfxp (Tests/ParticleSignalTests.cs): three particles send in one step, each from its own place.
void HearsParticles(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    TArray<FLiberaGameIoEvent> heard;
    scene.Effect->BindSignal(TEXT("Hit"), Handler(scene, [&](const FLiberaGameIoEvent& event) { heard.Add(event); }));
    if (!scene.Play()) return;
    scene.Step(3);
    heard.Sort([](const auto& a, const auto& b) { return a.Values[0] < b.Values[0]; });
    scene.Check(heard.Num() == 3, *FString::Printf(TEXT("Three Signals of particles: %d"), heard.Num()));
    for (auto index = 0; index < heard.Num(); ++index)
        scene.Check(FMath::IsNearlyEqual(heard[index].Values[0], 2.0 * (index + 1)) &&
                FMath::IsNearlyEqual(FVector::Dist(heard[index].Position, heard[0].Position), 100.0 * index, 0.1),
            *FString::Printf(TEXT("Each has the value and the place of its particle: %f at %s"), heard[index].Values[0], *heard[index].Position.ToString()));
}

void BindsSignals(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    ReadsItsStep(scene, asset);
    CallsInOrder(scene, asset);
    ReadsEveryType(scene, asset);
    StopsAndRestarts(scene, asset);
    HearsInstances(scene, asset);
}
}
#endif
