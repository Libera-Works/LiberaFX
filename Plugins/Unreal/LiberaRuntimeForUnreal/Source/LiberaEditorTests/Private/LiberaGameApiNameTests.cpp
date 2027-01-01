#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaName.h"
#include "LiberaEffectComponent.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

// #593: a name that the game keeps with its number does what its text does. The same rows as Unity's NamesByNumber.
namespace LiberaGameApiTest
{
// Each way a text gets into the struct makes the number, and only the text is saved.
static void MakesTheNumber(FGameScene& scene)
{
    const auto place = FLiberaName(TEXT("position"));
    scene.Check(place.GetText() == TEXT("position") && place.GetId() != 0 && place == FLiberaName(FString(TEXT("position"))) &&
            !(place == FLiberaName(TEXT("Position"))), TEXT("A name and its number"));
    scene.Check(FLiberaName(TEXT("a")).GetId() == 0xaf63dc4c8601ec8cull, TEXT("The number is the one of the other engines"));
    scene.Check(FLiberaName{} == FLiberaName(TEXT("")) && FLiberaName{}.GetId() == 0 && FLiberaName{}.GetText().IsEmpty(), TEXT("No name is an empty text"));
    auto* type = FLiberaName::StaticStruct();
    auto text = FString{};
    type->ExportText(text, &place, nullptr, nullptr, PPF_None, nullptr);
    scene.Check(text == TEXT("(Text=\"position\")"), *FString::Printf(TEXT("Only the text is written: %s"), *text));
    auto read = FLiberaName(TEXT("before"));
    scene.Check(type->ImportText(*text, &read, nullptr, PPF_None, GLog, TEXT("LiberaName")) && read == place, TEXT("Read from text"));
    TArray<uint8> bytes;
    auto saved = place;
    auto writer = FMemoryWriter(bytes);
    type->SerializeItem(writer, &saved, nullptr);
    auto loaded = FLiberaName(TEXT("before"));
    auto reader = FMemoryReader(bytes);
    type->SerializeItem(reader, &loaded, nullptr);
    scene.Check(loaded == place && loaded.GetText() == TEXT("position"), TEXT("Loaded from a file"));
    TArray<uint8> sent;
    auto success = false;
    auto sender = FMemoryWriter(sent);
    scene.Check(saved.NetSerialize(sender, nullptr, success) && success, TEXT("Sent to another computer"));
    auto received = FLiberaName(TEXT("before"));
    auto receiver = FMemoryReader(sent);
    scene.Check(received.NetSerialize(receiver, nullptr, success) && success && received == place, TEXT("And received"));
}

void TakesNames(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    MakesTheNumber(scene);
    const auto place = FLiberaName(TEXT("position"));
    const auto trigger = FLiberaName(TEXT("trigger"));
    const auto finished = FLiberaName(TEXT("finished"));
    const auto unknown = FLiberaName(TEXT("no such"));
    const auto none = FLiberaName{};
    constexpr auto kLbNotFound = ELiberaRuntimeResult::NodeNotFound;
    scene.Place(asset);
    auto* effect = scene.Effect;
    const auto at = [&](const FVector& expected, const TCHAR* what)
    {
        auto location = FVector::ZeroVector;
        scene.Check(effect->GetPropertyLocation(place, location) == kLbOk && location.Equals(expected, 1e-3), what);
    };
    scene.Test.AddExpectedMessage(TEXT("Set Property: The effect has no Input Property 'no such'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
    scene.Check(effect->SetPropertyLocation(place, FVector(100, 200, 300)) == kLbOk && effect->SetPropertyFloat(unknown, 1) == kLbNotFound, TEXT("Before Play"));
    scene.Check(effect->LastError.IsEmpty(), TEXT("A wrong call is no error of the effect"));
    scene.Check(effect->SetPropertyFloat(none, 1) == effect->SetPropertyFloat(TEXT(""), 1), TEXT("No name before Play is an empty text"));
    if (!scene.Play()) return;
    scene.Step();
    at(FVector(100, 200, 300), TEXT("The value waited"));
    scene.Check(effect->SetPropertyLocation(place, FVector(400, 500, 600)) == kLbOk, TEXT("Set by number"));
    at(FVector(400, 500, 600), TEXT("And read"));
    scene.Check(effect->SetPropertyLocation(TEXT("position"), FVector(700, 800, 900)) == kLbOk, TEXT("Set by text"));
    at(FVector(700, 800, 900), TEXT("The text and the number are one property"));
    scene.Check(effect->ClearProperty(place) == kLbOk, TEXT("Clear by number"));
    auto cleared = FVector::ZeroVector;
    scene.Check(effect->GetPropertyLocation(TEXT("position"), cleared) == kLbOk && !cleared.Equals(FVector(700, 800, 900), 1), TEXT("It is cleared for the text too"));
    auto number = 0.0;
    scene.Check(effect->SetPropertyFloat(unknown, 1) == kLbNotFound && effect->ClearProperty(unknown) == kLbNotFound && effect->SendSignal(unknown) == kLbNotFound &&
            effect->GetPropertyFloat(unknown, number) == kLbNotFound, TEXT("No such name"));
    scene.Check(effect->SetPropertyFloat(none, 1) == effect->SetPropertyFloat(TEXT(""), 1) && effect->ClearProperty(none) == effect->ClearProperty(TEXT("")) &&
            effect->SendSignal(none) == effect->SendSignal(TEXT("")) && effect->GetPropertyFloat(none, number) == effect->GetPropertyFloat(TEXT(""), number),
        TEXT("No name is an empty text in each call"));
    auto heard = 0;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event) { heard += event.NameId == finished.GetId() && event.Name == TEXT("finished"); };
    ON_SCOPE_EXIT { scene.Listener->OnAnySignal = nullptr; };
    scene.Check(effect->SendSignal(trigger) == kLbOk, TEXT("Send by number"));
    scene.Step();
    scene.Check(heard == 1, TEXT("The event has the name and its number"));
    // The nodes of Blueprint.
    scene.Check(ULiberaNameLibrary::SetPropertyLocationByName(effect, place, FVector(1, 2, 3)) == kLbOk &&
            ULiberaNameLibrary::SendSignalByName(effect, ULiberaNameLibrary::MakeLiberaName(TEXT("trigger"))) == kLbOk &&
            ULiberaNameLibrary::SendSignalByName(nullptr, trigger) == ELiberaRuntimeResult::InvalidArgument, TEXT("Blueprint's nodes"));
    at(FVector(1, 2, 3), TEXT("The node set it"));
    scene.Step();
    scene.Check(heard == 2, TEXT("The node sent it"));
    scene.Check(effect->Stop(trigger) == kLbOk && effect->IsPlaying(), TEXT("Stop with a Signal by number leaves the end to the effect"));
    scene.Check(effect->Stop(none) == kLbOk && !effect->IsPlaying(), TEXT("No name stops at once"));
}
}
#endif
