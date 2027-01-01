#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

// #290 (docs/design/game-api.md §11): Set Property before Play, and how long its value stays. The same rows as Unity's
// LiberaGameApiVerification.GameValues and Godot's game_values_smoke. InitialValues.lfxp: Heard is what the effect reads of Rate
// (0.25). BornWith.lfxp: three particles of a burst at time 0 send the Power (4) that they were born with.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGameValueTest, "Libera.Runtime.GameValues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaGameValueTest
{
using namespace LiberaGameApiTest;

static double Number(ULiberaEffectComponent& effect, const TCHAR* name)
{
    TArray<double> values;
    return effect.GetPropertyValues(name, values) == kLbOk && values.Num() == 1 ? values[0] : -1;
}

static void AtBirth(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    TArray<double> born;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event) { born.Append(event.Values); };
    ON_SCOPE_EXIT { scene.Listener->OnAnySignal = nullptr; };
    const auto heard = [&](double power, const TCHAR* what)
    {
        scene.Step();
        scene.Check(born.Num() >= 3 && !born.ContainsByPredicate([power](double value) { return value != power; }), what);
        born.Reset();
    };
    scene.Check(scene.Effect->SetPropertyFloat(TEXT("Power"), 8) == kLbOk, TEXT("Before Play"));
    if (!scene.Play()) return;
    heard(8, TEXT("A burst at time 0 has the value"));
    scene.Check(scene.Effect->Finish(0) == kLbOk, TEXT("Finish"));
    scene.Step(3);
    scene.Check(scene.Effect->GetState() == ELiberaEffectState::Finished, TEXT("Finish(0) ends it"));
    scene.Check(scene.Effect->SetPropertyFloat(TEXT("Power"), 16) == kLbOk, TEXT("Between Finish and Play"));
    born.Reset();
    if (!scene.Play()) return;
    heard(16, TEXT("The next Play has it at time 0"));
}

static void Stays(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    const auto reads = [&](double value, const TCHAR* what)
    {
        scene.Step();
        scene.Test.TestEqual(what, Number(*effect, TEXT("Heard")), value);
    };
    scene.Check(effect->SetInitialPropertyFloat(TEXT("Rate"), 0.75) == kLbOk && effect->SetPropertyFloat(TEXT("Rate"), 2) == kLbOk, TEXT("Both before Play"));
    if (!scene.Play()) return;
    reads(2, TEXT("The game's value goes before the start value"));
    scene.Check(effect->SetPropertyFloat(TEXT("Rate"), 3) == kLbOk && effect->Restart() == kLbOk, TEXT("Set while it plays, and Restart"));
    reads(3, TEXT("It stays over Restart"));
    effect->Stop();
    if (!scene.Play()) return;
    reads(3, TEXT("It stays over Stop and Play"));
    effect->Stop();
    scene.Check(effect->ClearProperty(TEXT("Rate")) == kLbOk, TEXT("Clear while nothing plays"));
    if (!scene.Play()) return;
    reads(0.75, TEXT("Cleared: the start value again"));
    scene.Check(effect->SetPropertyFloat(TEXT("Rate"), 5) == kLbOk && effect->SetPropertyBool(TEXT("Lit"), false) == kLbOk && effect->ClearProperties() == kLbOk, TEXT("Clear all"));
    reads(0.75, TEXT("Rate is cleared"));
    scene.Check(Number(*effect, TEXT("Lit")) == 1, TEXT("Lit is cleared"));

    // The plugin reuses the native effect of a stopped component; another one must not meet its values.
    scene.Check(effect->SetPropertyFloat(TEXT("Rate"), 9) == kLbOk && effect->SetPropertyLocation(TEXT("Target"), FVector(1, 2, 3)) == kLbOk && effect->Stop() == kLbOk,
        TEXT("A value, then Stop"));
    scene.Place(asset);
    effect = scene.Effect;
    if (!scene.Play()) return;
    reads(0.25, TEXT("A new component starts with the package's value"));
    effect->Stop();
}

static void Refuses(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    scene.Check(effect->SetPropertyFloat(TEXT("rate"), 1) == ELiberaRuntimeResult::NodeNotFound && effect->SetPropertyFloat(TEXT("Heard"), 1) == ELiberaRuntimeResult::NodeNotFound &&
            effect->ClearProperty(TEXT("rate")) == ELiberaRuntimeResult::NodeNotFound, TEXT("Before Play too, a wrong name is refused"));
    scene.Check(effect->SetPropertyLocation(TEXT("Rate"), FVector::OneVector) == ELiberaRuntimeResult::InvalidValueType, TEXT("And a wrong type"));
    scene.Check(effect->LastError.IsEmpty() && scene.Listener->Errors.IsEmpty(), TEXT("The log says it, and it is no error of the effect"));
    const auto where = FVector(300, -400, 500);
    scene.Check(effect->SetPropertyLocation(TEXT("Target"), where) == kLbOk, TEXT("A place in the world before Play"));
    if (!scene.Play()) return;
    scene.Step();
    auto place = FVector{};
    scene.Check(effect->GetPropertyLocation(TEXT("Target"), place) == kLbOk && place.Equals(where, 0.01), TEXT("It is that place"));

    // Without a package nobody knows the names yet. Each warning comes once, also over Restart.
    scene.Place(nullptr);
    effect = scene.Effect;
    scene.Check(effect->SetPropertyFloat(TEXT("Rate"), 2) == kLbOk && effect->SetPropertyFloat(TEXT("Size"), 1) == kLbOk && effect->SetPropertyFloat(TEXT("Nobody"), 1) == kLbOk,
        TEXT("Taken without a package"));
    scene.Test.AddExpectedMessage(TEXT("Input Property 'Size' takes a Vector2, and the value is a Float"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    scene.Test.AddExpectedMessage(TEXT("no Input Property 'Nobody'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    effect->Package = asset;
    if (!scene.Play()) return;
    scene.Step();
    scene.Check(Number(*effect, TEXT("Heard")) == 2, TEXT("What fits is given"));
    scene.Check(effect->Restart() == kLbOk, TEXT("Restart"));
}
}

bool FLiberaGameValueTest::RunTest(const FString&)
{
    using namespace LiberaGameValueTest;
    FString gameIo;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), gameIo)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), scene.World)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(scene.World); };
    const auto values = TStrongObjectPtr<ULiberaSpawnableAsset>(scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("InitialValues.lfxp"))));
    const auto born = TStrongObjectPtr<ULiberaSpawnableAsset>(scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("BornWith.lfxp"))));
    if (!values || !born) return false;
    AtBirth(scene, born.Get());
    Stays(scene, values.Get());
    Refuses(scene, values.Get());
    return !HasAnyErrors();
}
#endif
