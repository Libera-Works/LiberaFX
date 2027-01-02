#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "LiberaGameIoEventLibrary.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaProjectAsset.h"
#include "LiberaProjectFactory.h"
#include "LiberaRandom.h"
#include "LiberaSeedTestSource.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaRenderTargets.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/Engine.h"

// #290 (docs/design/game-api.md §9.2): the globals of a running game. GlobalSignals.lfxp and its list: Tests/GlobalGameIoTests.cs,
// WriteEngineFixture. Unity's LiberaGlobalsVerification and Godot's globals_smoke check the same.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGlobalsTest, "Libera.Runtime.Globals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaGlobalsTest
{
constexpr auto kLbStep = 1.0 / 60;
constexpr auto kLbOk = ELiberaRuntimeResult::Ok;
using FRead = ULiberaGameIoEventLibrary;

static FLiberaGlobalId Id(uint32 first) { return FLiberaGlobalId(FGuid(first << 24 | 0xb2c3d4, 0xe5f64789, 0x8abcdef0, 0x12345678)); }
static const auto kLbWind = Id(0x11), kLbPlace = Id(0x12), kLbTint = Id(0x13), kLbFrame = Id(0x14), kLbLevel = Id(0x15), kLbOn = Id(0x16), kLbTurn = Id(0x17);
static const auto kLbLightning = Id(0x21), kLbHit = Id(0x22), kLbBoom = Id(0x31), kLbTick = Id(0x32), kLbDone = Id(0x33);

// What the plugin warns of about effects and globals.
struct FLiberaWarnings : FOutputDevice
{
    TArray<FString>& Told;
    explicit FLiberaWarnings(TArray<FString>& told) : Told(told) { GLog->AddOutputDevice(this); }
    ~FLiberaWarnings() override { GLog->RemoveOutputDevice(this); }
    bool CanBeUsedOnMultipleThreads() const override { return true; } // else a line comes later, on the thread of the log
    void Serialize(const TCHAR* text, ELogVerbosity::Type verbosity, const FName&) override
    {
        if (verbosity == ELogVerbosity::Warning && FCString::Strstr(text, TEXT("LIBERA FX")) && IsInGameThread()) Told.Add(text);
    }
};

// A running game: a game instance and the level it is in.
struct FGame
{
    FAutomationTestBase& Test;
    UGameInstance* Instance = nullptr;
    UWorld* World = nullptr;
    TArray<ULiberaEffectComponent*> Effects;

    explicit FGame(FAutomationTestBase& test) : Test(test)
    {
        Instance = NewObject<UGameInstance>(GEngine);
        Instance->AddToRoot();
        Instance->Init();
        Travel();
    }
    ~FGame()
    {
        Leave();
        Instance->Shutdown();
        Instance->RemoveFromRoot();
    }
    void Leave()
    {
        Effects.Reset();
        LiberaTestWorld::Destroy(World);
        World = nullptr;
    }
    void Travel()
    {
        Leave();
        const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        World->SetGameInstance(Instance);
    }
    ULiberaGlobals* Globals() const { return ULiberaGlobals::Get(World); }
    ULiberaEffectComponent* Place(ULiberaSpawnableAsset* asset)
    {
        auto* actor = World->SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = asset;
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
        Effects.Add(effect);
        Test.TestEqual(*FString::Printf(TEXT("Play %s"), *effect->LastError), effect->Play(), kLbOk);
        return effect;
    }
    void Remove(ULiberaEffectComponent* effect)
    {
        Effects.Remove(effect);
        effect->GetOwner()->Destroy();
    }
    void Step(int32 count = 1)
    {
        for (auto index = 0; index < count; ++index)
        {
            for (auto* effect : TArray<ULiberaEffectComponent*>(Effects))
                for (auto* component : TInlineComponentArray<UActorComponent*>(effect->GetOwner()))
                    if (component->IsRegistered() && component->IsComponentTickEnabled())
                        component->TickComponent(static_cast<float>(kLbStep), LEVELTICK_All, &component->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
            FWorldDelegates::OnWorldTickEnd.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
            FlushRenderingCommands();
        }
    }
    FLiberaSignalHandler Handler(TFunction<void(const FLiberaGameIoEvent&)> body) const
    {
        auto* listener = NewObject<ULiberaFinishTestListener>(Instance);
        Kept.Emplace(listener);
        listener->OnAnySignal = MoveTemp(body);
        auto handler = FLiberaSignalHandler{};
        handler.BindUFunction(listener, GET_FUNCTION_NAME_CHECKED(ULiberaFinishTestListener, Hear));
        return handler;
    }
    mutable TArray<TStrongObjectPtr<ULiberaFinishTestListener>> Kept;
};

struct FFixture
{
    ULiberaSpawnableAsset* Asset = nullptr;
    ULiberaSpawnableAsset* Without = nullptr; // no global port
    // #416: the same effect with another Use Seed
    ULiberaSpawnableAsset* Shared = nullptr;
    ULiberaSpawnableAsset* TrulyRandom = nullptr;
    ULiberaSpawnableAsset* SharedPart = nullptr; // a seed of its own, and something in it asks the shared source
    ULiberaSpawnableAsset* TrulyRandomSystem = nullptr; // a seed of its own, a particle system set to Truly Random
    TArray<uint8> List; // the block that a game reads
    FString ListFile;
};

static double Float(const FLiberaGameIoEvent& event, const TCHAR* name)
{
    auto value = 0.0;
    return FRead::GetPropertyFloat(event, name, value) == kLbOk ? value : -1;
}

static void OnlyWhenUsed(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    game.Place(fixture.Without);
    game.Step(2);
    test.TestTrue(TEXT("A game without globals has no store"), game.Globals() && !game.Globals()->HasStore());
    game.Place(fixture.Asset);
    test.TestTrue(TEXT("The first effect with a global makes it"), game.Globals()->HasStore());
}

// #589: the asset of the project settings, imported from project.lfxsettings, gives a game its list.
static void ProjectAsset(FAutomationTestBase& test, const FFixture& fixture)
{
    const auto known = [&] { auto game = FGame(test); return game.Globals()->SetPropertyFloat(kLbLevel, 1); };
    auto* settings = GetMutableDefault<ULiberaRenderTargetSettings>();
    const auto before = settings->ProjectAsset;
    ON_SCOPE_EXIT { settings->ProjectAsset = before; };
    settings->ProjectAsset.Reset();
    test.TestEqual(TEXT("Without the asset"), known(), ELiberaRuntimeResult::NodeNotFound);
    auto cancelled = false;
    const auto asset = TStrongObjectPtr<ULiberaProjectAsset>(Cast<ULiberaProjectAsset>(NewObject<ULiberaProjectFactory>()->FactoryCreateFile(
        ULiberaProjectAsset::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, fixture.ListFile, nullptr, GWarn, cancelled)));
    if (!test.TestTrue(TEXT("Import the project settings"), asset.IsValid())) return;
    settings->ProjectAsset = asset.Get();
    test.TestEqual(TEXT("With the asset"), known(), kLbOk);
    test.AddExpectedMessage(TEXT("there is no list of globals in"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    asset->SetGlobals({}); // one of an earlier version
    test.TestEqual(TEXT("An asset without globals"), known(), ELiberaRuntimeResult::NodeNotFound);
}

static void EveryType(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    test.TestEqual(TEXT("The list"), globals.SetList(fixture.List), kLbOk);
    test.AddExpectedError(TEXT("this list of globals cannot be used"), EAutomationExpectedErrorFlags::Contains, 1);
    test.TestEqual(TEXT("Not a list"), globals.SetList({}), ELiberaRuntimeResult::InvalidArgument);
    const auto color = FLinearColor(0.25f, 0.5f, 0.75f, 1);
    const auto place = FVector(100, 200, 300);
    const auto frame = FTransform(FRotator(0, 90, 0), FVector(10, 20, 30), FVector(1, 2, 3));
    auto number = 0.0;
    test.TestTrue(TEXT("The list's initial value, without an effect"), globals.GetPropertyFloat(kLbLevel, number) == kLbOk && number == 0.5);
    test.TestTrue(TEXT("Set each type before the effect starts"), globals.SetPropertyFloat(kLbLevel, 2.5) == kLbOk && globals.SetPropertyBool(kLbOn, true) == kLbOk &&
        globals.SetPropertyColor(kLbTint, color) == kLbOk && globals.SetPropertyLocation(kLbPlace, place) == kLbOk &&
        globals.SetPropertyTransform(kLbFrame, frame) == kLbOk && globals.SetPropertyValues(kLbWind, {4, 5, 6}) == kLbOk);
    test.AddExpectedError(TEXT("has another type"), EAutomationExpectedErrorFlags::Contains, 1);
    test.TestEqual(TEXT("Another type"), globals.SetPropertyFloat(kLbWind, 1), ELiberaRuntimeResult::InvalidValueType);
    test.AddExpectedError(TEXT("the project has no global Input Property"), EAutomationExpectedErrorFlags::Contains, 1);
    test.TestTrue(TEXT("An id that the project does not have; said once"), globals.SetPropertyFloat(Id(0x77), 1) == ELiberaRuntimeResult::NodeNotFound &&
        globals.SetPropertyFloat(Id(0x77), 1) == ELiberaRuntimeResult::NodeNotFound);
    auto heard = 0;
    auto readColor = FLinearColor{};
    auto readPlace = FVector{};
    auto readFrame = FTransform{};
    auto values = TArray<double>{};
    auto on = false;
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent& event)
    {
        ++heard;
        test.TestTrue(TEXT("The event"), event.Name == TEXT("Boom") && event.GlobalId == kLbBoom && event.Values == TArray<double>{7} && event.Effect == game.Effects[0]);
        test.TestTrue(TEXT("Its Float and Bool"), Float(event, TEXT("LevelNow")) == 2.5 && FRead::GetPropertyBool(event, TEXT("OnNow"), on) == kLbOk && on);
        test.TestTrue(TEXT("Its Color"), FRead::GetPropertyColor(event, TEXT("TintNow"), readColor) == kLbOk && readColor.Equals(color));
        test.TestTrue(TEXT("Its place"), FRead::GetPropertyLocation(event, TEXT("PlaceNow"), readPlace) == kLbOk && readPlace.Equals(place, 1e-3));
        test.TestTrue(TEXT("Its transform"), FRead::GetPropertyTransform(event, TEXT("FrameNow"), readFrame) == kLbOk && readFrame.Equals(frame, 1e-3));
        test.TestTrue(TEXT("Its numbers"), FRead::GetPropertyValues(event, TEXT("WindNow"), values) == kLbOk && values == TArray<double>{4, 5, 6});
        test.TestEqual(TEXT("No such Output Property"), FRead::GetPropertyValues(event, TEXT("Nope"), values), ELiberaRuntimeResult::NodeNotFound);
    }));
    game.Place(fixture.Asset);
    game.Step();
    test.TestEqual(TEXT("Send"), globals.SendSignalFloat(kLbHit, 7), kLbOk);
    test.TestEqual(TEXT("No handler inside the game's call"), heard, 0);
    game.Step();
    test.TestEqual(TEXT("One Boom"), heard, 1);
    test.TestTrue(TEXT("Read them back"), globals.GetPropertyColor(kLbTint, readColor) == kLbOk && readColor.Equals(color) &&
        globals.GetPropertyLocation(kLbPlace, readPlace) == kLbOk && readPlace.Equals(place, 1e-3) && globals.GetPropertyTransform(kLbFrame, readFrame) == kLbOk &&
        readFrame.Equals(frame, 1e-3) && globals.GetPropertyBool(kLbOn, on) == kLbOk && on && globals.GetPropertyValues(kLbWind, values) == kLbOk && values == TArray<double>{4, 5, 6});
    test.TestTrue(TEXT("Clear"), globals.ClearProperty(kLbLevel) == kLbOk && globals.GetPropertyFloat(kLbLevel, number) == kLbOk && number == 0.5);
}

// An effect that was exported when a global had another type: it is named, and only it (#647).
static void AnotherType(FAutomationTestBase& test, const FFixture& fixture)
{
    auto json = FString{};
    if (!test.TestTrue(TEXT("Read the list"), FFileHelper::LoadFileToString(json, *fixture.ListFile))) return;
    auto root = TSharedPtr<FJsonObject>{};
    if (!test.TestTrue(TEXT("It is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json), root) && root.IsValid())) return;
    auto changed = 0;
    for (const auto& item : root->GetArrayField(TEXT("globalGameIo")))
        if (const auto& global = item->AsObject(); global->GetStringField(TEXT("name")) == TEXT("Level"))
        {
            global->SetStringField(TEXT("type"), TEXT("Vector3"));
            global->RemoveField(TEXT("initial"));
            ++changed;
        }
    if (!test.TestEqual(TEXT("The list has Level"), changed, 1)) return;
    json.Reset();
    FJsonSerializer::Serialize(root.ToSharedRef(), TJsonWriterFactory<>::Create(&json));
    const auto utf8 = FTCHARToUTF8(*json);
    auto block = TArray<uint8>{};
    auto error = FString{};
    if (!test.TestTrue(TEXT("Another list"), ConvertLiberaGlobals(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length()), block, error)))
        return test.AddError(error);
    auto game = FGame(test);
    test.TestEqual(TEXT("Use it"), game.Globals()->SetList(block), kLbOk);
    auto warnings = TArray<FString>{};
    auto heard = FLiberaWarnings(warnings);
    game.Place(fixture.Asset);
    game.Step();
    test.TestTrue(*FString::Printf(TEXT("It is said with the name and the number: %s"), *FString::Join(warnings, TEXT(" | "))),
        warnings.Num() == 1 && warnings[0].Contains(fixture.Asset->GetName()) && warnings[0].Contains(TEXT("1 of its globals")));
    test.TestEqual(TEXT("The right list again"), game.Globals()->SetList(fixture.List), kLbOk);
    warnings.Reset();
    game.Place(fixture.Shared);
    game.Step();
    test.TestTrue(*FString::Printf(TEXT("Nothing is wrong with this one: %s"), *FString::Join(warnings, TEXT(" | "))), warnings.IsEmpty());
}

// #375: a rotation and a length, set, read back and read from an event; a Signal with a length.
static void RotationAndLength(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    globals.SetList(fixture.List);
    constexpr auto rotation = ELiberaSpatialValueKind::Rotation, length = ELiberaSpatialValueKind::Length;
    const auto turn = FRotator(20, 35, 15).Quaternion();
    const auto same = [&](const TArray<double>& world) { return world.Num() == 4 && FQuat(world[0], world[1], world[2], world[3]).Equals(turn, 1e-4); };
    test.TestTrue(TEXT("Set a rotation and a length of 250 cm"), globals.SetPropertySpatial(kLbTurn, rotation, {turn.X, turn.Y, turn.Z, turn.W}) == kLbOk &&
        globals.SetPropertySpatial(kLbLevel, length, {250}) == kLbOk);
    auto heard = 0;
    auto struck = 0;
    auto world = TArray<double>{};
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent& event)
    {
        ++heard;
        test.TestTrue(TEXT("Lengths in the event, in metres"), event.Values == TArray<double>{7} && Float(event, TEXT("LevelNow")) == 2.5);
        test.TestTrue(TEXT("The length in the world"), globals.GetEventPropertyInWorld(event, TEXT("LevelNow"), length, world) == kLbOk &&
            world.Num() == 1 && FMath::IsNearlyEqual(world[0], 250, 1e-3));
        test.TestTrue(TEXT("The rotation in the world"), globals.GetEventPropertyInWorld(event, TEXT("TurnNow"), rotation, world) == kLbOk && same(world));
        test.TestEqual(TEXT("A length is no rotation"), globals.GetEventPropertyInWorld(event, TEXT("LevelNow"), rotation, world), ELiberaRuntimeResult::InvalidValueType);
    }));
    auto* effect = game.Place(fixture.Asset);
    effect->BindSignal(TEXT("Struck"), game.Handler([&](const FLiberaGameIoEvent& event)
    {
        ++struck;
        const auto* source = event.Source.Get();
        test.TestTrue(TEXT("From the effect's own event"), source && source->GetEventPropertyInWorld(event, TEXT("TurnNow"), rotation, world) == kLbOk && same(world) &&
            source->GetEventPropertyInWorld(event, TEXT("LevelNow"), length, world) == kLbOk && world.Num() == 1 && FMath::IsNearlyEqual(world[0], 250, 1e-3));
    }));
    game.Step();
    test.TestTrue(TEXT("Send a length, and a Signal"), globals.SendSignalSpatial(kLbHit, length, {700}) == kLbOk && globals.SendSignal(kLbLightning) == kLbOk);
    game.Step();
    test.TestTrue(TEXT("Each heard once"), heard == 1 && struck == 1);
    auto inside = TArray<double>{};
    auto level = 0.0;
    test.TestTrue(TEXT("Read them back"), globals.GetPropertyValues(kLbTurn, inside) == kLbOk && !same(inside) &&
        effect->ConvertEffectToWorld(rotation, inside, world) == kLbOk && same(world) && globals.GetPropertyFloat(kLbLevel, level) == kLbOk && level == 2.5);
}

static void Handlers(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    globals.SetList(fixture.List);
    auto ages = TArray<double>{};
    auto order = FString{};
    auto kept = FLiberaGameIoEvent{};
    const auto tick = game.Handler([&](const FLiberaGameIoEvent& event) { ages.Add(Float(event, TEXT("Age"))); });
    test.AddExpectedError(TEXT("the project has no global Output Signal"), EAutomationExpectedErrorFlags::Contains, 1);
    test.TestEqual(TEXT("A wrong id"), globals.BindSignal(Id(0x78), tick), ELiberaRuntimeResult::NodeNotFound);
    test.TestEqual(TEXT("No handler"), globals.BindSignal(kLbTick, {}), ELiberaRuntimeResult::InvalidArgument);
    test.TestTrue(TEXT("Bound twice"), globals.BindSignal(kLbTick, tick) == kLbOk && globals.BindSignal(kLbTick, tick) == kLbOk);
    auto* one = game.Place(fixture.Asset);
    game.Step();
    test.TestTrue(TEXT("Two steps in one frame, each with its own value"), ages.Num() == 2 && FMath::IsNearlyEqual(ages[0], 1 / 120.0, 1e-6) &&
        FMath::IsNearlyEqual(ages[1], 2 / 120.0, 1e-6));

    const auto late = game.Handler([&](const auto&) { order += TEXT("c"); });
    const auto first = game.Handler([&](const auto&) { order += TEXT("a"); });
    const auto second = game.Handler([&](const FLiberaGameIoEvent& event)
    {
        order += TEXT("b");
        kept = event;
        globals.UnbindSignal(kLbBoom, first);
        globals.BindSignal(kLbBoom, late);
        // Its properties stay over the end of the effect, inside the handler.
        if (event.Effect) event.Effect->Stop();
        test.TestTrue(TEXT("Readable after Stop in the handler"), Float(event, TEXT("LevelNow")) == 0.5);
    });
    const auto any = game.Handler([&](const FLiberaGameIoEvent& event) { if (event.GlobalId == kLbBoom) order += TEXT("."); });
    auto dynamic = FScriptDelegate{};
    dynamic.BindUFunction(const_cast<UObject*>(any.GetUObject()), any.GetFunctionName());
    globals.OnSignal.Add(dynamic);
    globals.BindSignal(kLbBoom, first);
    globals.BindSignal(kLbBoom, second);
    globals.SendSignalFloat(kLbHit, 1);
    game.Step();
    test.TestEqual(TEXT("In the order of binding, then On Signal"), order, FString(TEXT("ab.")));
    auto value = 0.0;
    test.TestEqual(TEXT("Nothing after the handler"), FRead::GetPropertyFloat(kept, TEXT("LevelNow"), value), ELiberaRuntimeResult::NotReady);
    order.Reset();
    test.TestEqual(TEXT("Restart"), one->Restart(), kLbOk);
    globals.SendSignalFloat(kLbHit, 1);
    game.Step();
    test.TestEqual(TEXT("Bindings stay over a restart, and change from the next event"), order, FString(TEXT("bc.")));
    test.TestTrue(TEXT("Unbind"), globals.UnbindSignal(kLbBoom, late) == kLbOk && globals.UnbindSignal(kLbBoom, late) == ELiberaRuntimeResult::NodeNotFound);
}

static void SeveralEffects(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    globals.SetList(fixture.List);
    auto senders = TArray<const ULiberaEffectComponent*>{};
    auto struck = 0, own = 0;
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent& event) { senders.Add(event.Effect); }));
    auto* one = game.Place(fixture.Asset);
    auto* two = game.Place(fixture.Asset);
    for (auto* effect : {one, two})
        effect->BindSignal(TEXT("Struck"), game.Handler([&, effect](const FLiberaGameIoEvent& event)
        {
            ++struck;
            own += event.Effect == effect && !event.GlobalId.IsValid();
        }));
    game.Step();
    globals.SendSignalFloat(kLbHit, 1);
    globals.SendSignal(kLbLightning);
    game.Step();
    test.TestTrue(TEXT("Both hear it once, and each is the sender of its answer"), senders == TArray<const ULiberaEffectComponent*>{one, two});
    test.TestTrue(TEXT("An effect's own event names its effect and no global"), struck == 2 && own == 2);

    // What an effect sent before it was destroyed.
    auto done = 0, withEffect = 0;
    globals.BindSignal(kLbDone, game.Handler([&](const FLiberaGameIoEvent& event) { ++done; withEffect += event.Effect != nullptr; }));
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent&) { if (two) game.Remove(two); two = nullptr; }));
    senders.Reset();
    globals.SendSignalFloat(kLbHit, 2);
    game.Step();
    test.TestTrue(TEXT("The Signals of an effect that a handler destroyed go with it"),
        senders == TArray<const ULiberaEffectComponent*>{one});
    test.TestEqual(TEXT("Finish"), one->Finish(), kLbOk);
    game.Step(3);
    test.TestTrue(TEXT("What the end of an effect sends"), done == 1 && withEffect == 1);
}

// What the game sends while no effect plays is not kept for one that starts later.
static void FramesWithoutEffects(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    globals.SetList(fixture.List);
    auto booms = TArray<double>{};
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent& event) { booms.Append(event.Values); }));
    auto* before = game.Place(fixture.Asset);
    game.Step();
    game.Remove(before);
    globals.SetPropertyFloat(kLbLevel, 9);
    globals.SendSignalFloat(kLbHit, 1);
    game.Step(2);
    auto* effect = game.Place(fixture.Asset);
    globals.SendSignalFloat(kLbHit, 2);
    game.Step(2);
    auto level = 0.0;
    test.TestTrue(TEXT("Only what was sent since it plays, but the value that holds"),
        booms == TArray<double>{2} && effect->GetPropertyFloat(TEXT("LevelNow"), level) == kLbOk && level == 9);
    // Nor for a paused one.
    effect->SetPaused(true);
    globals.SendSignalFloat(kLbHit, 3);
    game.Step(2);
    effect->SetPaused(false);
    globals.SendSignalFloat(kLbHit, 4);
    game.Step(2);
    test.TestTrue(TEXT("What was sent in a pause is not heard after it"), booms == TArray<double>{2, 4});
}

static void LevelsAndGames(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto other = FGame(test); // as a second Play In Editor client
    auto level = 0.0;
    auto here = 0, there = 0;
    for (auto* each : {&game, &other}) each->Globals()->SetList(fixture.List);
    game.Globals()->BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent& event) { ++here; level = Float(event, TEXT("LevelNow")); }));
    other.Globals()->BindSignal(kLbBoom, other.Handler([&](const FLiberaGameIoEvent&) { ++there; }));
    test.TestTrue(TEXT("Each game has its own"), game.Globals() != other.Globals());
    game.Globals()->SetPropertyFloat(kLbLevel, 9);
    for (auto* each : {&game, &other})
    {
        each->Place(fixture.Asset);
        each->Step();
    }
    game.Globals()->SendSignalFloat(kLbHit, 1);
    game.Step();
    other.Step();
    auto theirs = 0.0;
    test.TestTrue(TEXT("Nothing of one game reaches the other"), here == 1 && there == 0 && level == 9 &&
        other.Globals()->GetPropertyFloat(kLbLevel, theirs) == kLbOk && theirs == 0.5);
    level = 0;
    game.Travel();
    game.Place(fixture.Asset);
    game.Step();
    game.Globals()->SendSignalFloat(kLbHit, 1);
    game.Step();
    test.TestTrue(TEXT("Values and bindings stay over a level change"), here == 2 && level == 9);

    // The editor and its previews have none.
    auto* preview = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    test.TestNull(TEXT("A preview has no globals of a game"), ULiberaGlobals::Get(preview));
    LiberaTestWorld::Destroy(preview);
}

// #416 (docs/design/game-seed.md §4): who takes a seed of the game, and which. The numbers are the same in every engine.
static void Seeds(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto* random = ULiberaRandom::Get(game.World);
    if (!test.TestNotNull(TEXT("A game has a shared source"), random)) return;
    const auto seedOf = [&](ULiberaSpawnableAsset* asset) { return game.Place(asset)->GetInstanceSeed(); };
    test.TestEqual(TEXT("A game that sets no seed starts from a fixed one"), seedOf(fixture.Shared), int64(0x916461b9));
    test.TestEqual(TEXT("Not a seed"), random->SetGameSeed(-1), ELiberaRuntimeResult::InvalidArgument);
    const auto start = [&] { test.TestEqual(TEXT("Set the seed"), random->SetGameSeed(5), kLbOk); };
    start();
    auto* fire = game.Place(fixture.Shared);
    test.TestEqual(TEXT("The first"), fire->GetInstanceSeed(), int64(0xe6b4526e));
    test.TestEqual(TEXT("Use Seed takes none"), seedOf(fixture.Without), int64(0));
    test.TestTrue(TEXT("Truly Random takes none"), seedOf(fixture.TrulyRandom) != seedOf(fixture.TrulyRandom));
    test.TestEqual(TEXT("Playing already"), fire->Play(), kLbOk);
    test.TestEqual(TEXT("It keeps its seed"), fire->GetInstanceSeed(), int64(0xe6b4526e));
    auto* placed = game.Place(fixture.Shared);
    test.TestEqual(TEXT("The second"), placed->GetInstanceSeed(), int64(0xb8b7745a));
    test.TestTrue(TEXT("Override Seed"), placed->SetSeed(77) == kLbOk && placed->bOverrideSeed && placed->Restart() == kLbOk && placed->GetInstanceSeed() == 77);
    test.TestTrue(TEXT("It took none, and without it the next one"), placed->ClearSeed() == kLbOk && placed->Restart() == kLbOk && placed->GetInstanceSeed() == 0xa7c8ec6f);
    auto state = random->GetState();
    test.TestTrue(TEXT("The state"), state.GameSeed == 5 && state.Counter == 3 && state.RepeatedCounter == 0);
    state.Counter = 1;
    test.TestTrue(TEXT("Go on from a state"), random->SetState(state) == kLbOk && seedOf(fixture.Shared) == 0xb8b7745a);
    random->SetRepeatEverything(true);
    start();
    test.TestEqual(TEXT("Truly Random repeats"), seedOf(fixture.TrulyRandom), int64(0x1912aa83));
    test.TestEqual(TEXT("and still takes none"), seedOf(fixture.Shared), int64(0xe6b4526e));
    // One number for the play, none with a typed seed.
    start();
    auto* mixed = game.Place(fixture.TrulyRandomSystem);
    const auto once = [&] { const auto now = random->GetState(); return now.GameSeed == 5 && now.Counter == 0 && now.RepeatedCounter == 1; };
    test.TestTrue(TEXT("A truly random system in an effect with a seed"), mixed->GetInstanceSeed() == 0 && once());
    test.TestTrue(TEXT("Override Seed stands in for its number"), mixed->SetSeed(77) == kLbOk && mixed->Restart() == kLbOk && mixed->GetInstanceSeed() == 77 && once());
    // An effect with a seed of its own in which a Random node is Shared: one number for the play, none with a typed seed.
    start();
    auto* part = game.Place(fixture.SharedPart);
    test.TestTrue(TEXT("A shared part takes one"), part->GetInstanceSeed() == 0 && random->GetState().Counter == 1);
    test.TestTrue(TEXT("and none with a typed seed"), part->SetSeed(77) == kLbOk && part->Restart() == kLbOk && random->GetState().Counter == 1);
    // A generator of the game stands in for the shared source, which goes on where it was.
    start();
    auto* given = NewObject<ULiberaSeedTestSource>();
    auto source = FLiberaSeedSource{};
    source.BindUFunction(given, TEXT("Next"));
    random->SetSource(source);
    test.TestTrue(TEXT("The generator of the game"), seedOf(fixture.Shared) == 1234 && seedOf(fixture.Without) == 0 && given->Asked == 1 &&
        random->GetState().Counter == 0);
    auto inner = ELiberaRuntimeResult::Ok;
    given->Inside = [&] { if (given->Asked == 2) inner = fire->Restart(); };
    test.TestTrue(TEXT("A play inside it is refused"), seedOf(fixture.Shared) == 1234 && inner == ELiberaRuntimeResult::Busy && given->Asked == 2);
    test.AddExpectedError(TEXT("gave no seed"), EAutomationExpectedErrorFlags::Contains, 1);
    given->Given = -1;
    test.TestTrue(TEXT("No seed: the shared source, told once"), seedOf(fixture.Shared) == 0xe6b4526e && seedOf(fixture.Shared) == 0xb8b7745a);
    random->ClearSource();
    test.TestTrue(TEXT("Back to the shared source"), seedOf(fixture.Shared) == 0xa7c8ec6f && given->Asked == 4);
    auto* preview = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    test.TestTrue(TEXT("A preview has no source of a game"), !ULiberaRandom::Get(preview) && ULiberaRandom::NextShared(preview) == 0);
    LiberaTestWorld::Destroy(preview);
}

// #352, #574: an effect that goes takes its Signals with it, also when its level goes: here in a handler of the frame that sent them.
static void LevelGoesInAHandler(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    globals.SetList(fixture.List);
    auto heard = 0;
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent&) { if (++heard == 1) game.Travel(); }));
    game.Place(fixture.Asset);
    game.Place(fixture.Asset);
    game.Step();
    globals.SendSignalFloat(kLbHit, 1);
    game.Step();
    test.TestEqual(TEXT("The second effect's Signal went with its level"), heard, 1);
    game.Place(fixture.Asset);
    game.Step();
    globals.SendSignalFloat(kLbHit, 2);
    game.Step();
    test.TestEqual(TEXT("The next level is heard"), heard, 2);
}

// #352 (docs/design/sound.md §2): the State Signal. The rules are Core's (StateSignalTests.cpp); here: what Unreal adds.
static void StateSignals(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto& globals = *game.Globals();
    globals.SetList(fixture.List);
    auto heard = FString{};
    auto id = int64{};
    auto found = static_cast<const ULiberaEffectComponent*>(nullptr);
    auto* effect = game.Place(fixture.Asset);
    game.Step();
    test.TestTrue(TEXT("It has an id before somebody listens"), effect->GetEffectId() != 0 && globals.FindEffect(effect->GetEffectId()) == effect);
    const auto listener = TStrongObjectPtr<ULiberaFinishTestListener>(NewObject<ULiberaFinishTestListener>(game.Instance));
    listener->OnAnyState = [&](int64 play, int64 instance, ELiberaStateSignalType type, ELiberaGoneReason reason)
    {
        static const TCHAR* const types[]{TEXT("gone"), TEXT("hidden"), TEXT("shown"), TEXT("paused"), TEXT("resumed")};
        static const TCHAR* const reasons[]{TEXT(""), TEXT(" ended"), TEXT(" stopped"), TEXT(" owner"), TEXT(" failed"), TEXT(" off")};
        heard += FString::Printf(TEXT("%s%s; "), types[static_cast<int32>(type)], reasons[static_cast<int32>(reason)]);
        found = globals.FindEffect(play);
        test.TestTrue(TEXT("The id is that of the Play"), play == id && instance == 0);
    };
    globals.OnStateSignal.AddDynamic(listener.Get(), &ULiberaFinishTestListener::HearState);
    globals.BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent& event)
    {
        heard += TEXT("Boom; ");
        test.TestTrue(TEXT("A global Signal has the id"), event.EffectId == id && event.InstanceNumber == 0);
    }));
    effect->BindSignal(TEXT("Struck"), game.Handler([&](const FLiberaGameIoEvent& event)
    {
        heard += TEXT("Struck; ");
        test.TestTrue(TEXT("An own Signal has the id"), event.EffectId == id);
    }));
    const auto expect = [&](const TCHAR* what, const TCHAR* text, int32 steps = 1)
    {
        heard.Reset();
        game.Step(steps);
        test.TestEqual(what, heard, FString(text));
    };
    id = effect->GetEffectId();
    expect(TEXT("Nothing happened"), TEXT(""));
    effect->GetOwner()->SetActorHiddenInGame(true);
    globals.SendSignalFloat(kLbHit, 1);
    globals.SendSignal(kLbLightning);
    expect(TEXT("The actor is hidden: before its Signals"), TEXT("hidden; Struck; Boom; "));
    test.TestTrue(TEXT("The effect of a state"), found == effect);
    effect->GetOwner()->SetActorHiddenInGame(false);
    expect(TEXT("And shown"), TEXT("shown; "));
    effect->SetPaused(true);
    expect(TEXT("Paused"), TEXT("paused; "), 2);
    effect->SetPaused(false);
    expect(TEXT("Resumed"), TEXT("resumed; "));
    effect->SetPaused(true);
    effect->SetPaused(false);
    expect(TEXT("There and back in one frame"), TEXT(""));
    effect->Stop();
    test.TestTrue(TEXT("No id and no effect after Stop"), effect->GetEffectId() == 0 && !globals.FindEffect(id));
    expect(TEXT("Stopped"), TEXT("gone stopped; "), 2);
    test.TestNull(TEXT("Without the effect"), found);
    test.TestEqual(TEXT("Play again"), effect->Play(), kLbOk);
    test.TestTrue(TEXT("With a new id"), effect->GetEffectId() > id);
    id = effect->GetEffectId();
    expect(TEXT("A new Play says nothing"), TEXT(""));
    effect->Finish();
    expect(TEXT("Ended by itself"), TEXT("gone ended; "), 4);
    test.TestEqual(TEXT("Restart"), effect->Restart(), kLbOk);
    id = effect->GetEffectId();
    game.Step();
    game.Remove(effect);
    expect(TEXT("Its actor is destroyed"), TEXT("gone owner; "), 2);

    effect = game.Place(fixture.Asset);
    id = effect->GetEffectId();
    game.Step();
    game.Travel();
    expect(TEXT("Its level is gone"), TEXT("gone owner; "), 2);
}

static void Threads(FAutomationTestBase& test, const FFixture& fixture)
{
    auto game = FGame(test);
    auto* globals = game.Globals();
    globals->SetList(fixture.List);
    auto booms = 0;
    globals->BindSignal(kLbBoom, game.Handler([&](const FLiberaGameIoEvent&) { ++booms; }));
    game.Place(fixture.Asset);
    constexpr auto Count = 200;
    std::atomic<int32> failed{0};
    auto calls = Async(EAsyncExecution::Thread, [&]
    {
        for (auto index = 0; index < Count; ++index)
            if (globals->SetPropertyFloat(kLbLevel, index) != kLbOk || globals->SendSignalFloat(kLbHit, index) != kLbOk) ++failed;
    });
    while (!calls.IsReady()) game.Step();
    game.Step(2);
    auto level = 0.0;
    test.TestTrue(*FString::Printf(TEXT("Calls from another thread while effects advance (%d heard, %d failed)"), booms, failed.load()),
        failed == 0 && booms == Count && globals->GetPropertyFloat(kLbLevel, level) == kLbOk && level == Count - 1);
}
}

bool FLiberaGlobalsTest::RunTest(const FString&)
{
    using namespace LiberaGlobalsTest;
    FString gameIo;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), gameIo)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    const auto folder = FPaths::GetPath(gameIo);
    auto reader = LiberaGameApiTest::FGameScene{*this};
    auto fixture = FFixture{};
    fixture.ListFile = FPaths::Combine(folder, TEXT("GlobalSignals.lfxsettings"));
    auto json = TArray<uint8>{};
    auto error = FString{};
    const auto asset = TStrongObjectPtr<ULiberaSpawnableAsset>(reader.Read(FPaths::Combine(folder, TEXT("GlobalSignals.lfxp"))));
    const auto without = TStrongObjectPtr<ULiberaSpawnableAsset>(reader.Read(FPaths::Combine(folder, TEXT("SignalBindings.lfxp"))));
    const auto system = TStrongObjectPtr<ULiberaSpawnableAsset>(reader.Read(FPaths::Combine(folder, TEXT("TrulyRandomSystem.lfxp"))));
    if (!asset || !without || !system || !TestTrue(TEXT("Read the list"), FFileHelper::LoadFileToArray(json, *fixture.ListFile)) ||
        !TestTrue(TEXT("Convert the list"), ConvertLiberaGlobals(json, fixture.List, error)))
        return false;
    fixture.Asset = asset.Get();
    fixture.Without = without.Get();
    fixture.TrulyRandomSystem = system.Get();
    const auto withFlags = [&](uint8 low, uint8 high)
    {
        auto bytes = TArray<uint8>{};
        FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, TEXT("SignalBindings.lfxp")));
        bytes[21] |= low;
        bytes[22] |= high; // the header flags that say where the seed comes from (LbSpawnablePackage.h)
        auto made = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
        TestEqual(TEXT("Accept the package with another Use Seed"), made->SetPackageBytes(bytes), kLbOk);
        return made;
    };
    const auto sharedSeed = withFlags(0x80, 2);
    const auto sharedPart = withFlags(0, 2);
    const auto trulyRandom = withFlags(0, 1);
    fixture.Shared = sharedSeed.Get();
    fixture.SharedPart = sharedPart.Get();
    fixture.TrulyRandom = trulyRandom.Get();
    OnlyWhenUsed(*this, fixture);
    ProjectAsset(*this, fixture);
    EveryType(*this, fixture);
    AnotherType(*this, fixture);
    RotationAndLength(*this, fixture);
    Handlers(*this, fixture);
    SeveralEffects(*this, fixture);
    FramesWithoutEffects(*this, fixture);
    LevelsAndGames(*this, fixture);
    Seeds(*this, fixture);
    StateSignals(*this, fixture);
    LevelGoesInAHandler(*this, fixture);
    Threads(*this, fixture);
    return !HasAnyErrors();
}
#endif
