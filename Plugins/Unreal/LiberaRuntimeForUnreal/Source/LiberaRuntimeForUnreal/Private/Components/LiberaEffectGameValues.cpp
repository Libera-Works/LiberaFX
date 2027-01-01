// #290 (docs/design/game-api.md §11): what the game gave the Input Properties. The values belong to the component, not to one
// play: they wait for Play, and stay until Clear Property.
#include "LiberaEffectComponent.h"

#include "Assets/LiberaAssetOverride.h"
#include "Components/LiberaGameThread.h"
#include "LiberaSpawnableAsset.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectPlay.h"
#include "LiberaEffectPlayPrivate.h"
#include "Transport/LiberaNativeState.h"
#include "liberafx/engine/Host/LbGameCall.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <vector>

namespace LiberaGameValuesDetail
{
static std::vector<liberafx::PackageGameIoPort> Ports(const ULiberaSpawnableAsset* package)
{
    auto ports = std::vector<liberafx::PackageGameIoPort>{};
    if (!package) return ports;
    const auto played = LiberaPlayedPackage(*package);
    if (liberafx::readPackageGameIo(played.Bytes.GetData(), played.Bytes.Num(), ports) != liberafx::Result::Ok) ports.clear();
    return ports;
}

static liberafx::GameCall Call(liberafx::GameCallKind what, const FLiberaNameRef& name, const FTCHARToUTF8& text, TConstArrayView<double> values,
    const TOptional<ELiberaSpatialValueKind>& kind)
{
    auto call = liberafx::GameCall{what, liberafx::NameId::of(name.Id), {text.Get(), static_cast<std::size_t>(text.Length())}, values.GetData(),
        static_cast<std::size_t>(values.Num())};
    if (kind) call.space = static_cast<liberafx::SpatialValueKind>(*kind);
    return call;
}

static liberafx::Result Give(liberafx::SpawnableHost& host, const FLiberaGameValue& value)
{
    const auto name = liberafx::NameId::of(value.Name.GetId());
    const auto count = static_cast<std::size_t>(value.Values.Num());
    return value.Kind ? host.setGameSpatialProperty(name, static_cast<liberafx::SpatialValueKind>(*value.Kind), value.Values.GetData(), count)
        : host.setGameProperty(name, value.Values.GetData(), count);
}
}

bool ULiberaEffectComponent::TakesProperties() const
{
    if (!Package || !PackagePlayback) return false;
    const auto state = PackagePlayback->GetState();
    return state == ELiberaEffectState::Playing || state == ELiberaEffectState::Ending;
}

// What Core says to a call of the game (#647): CheckCall before a play; AnswerCall returns the result, and the log says what the call got
// wrong, each mistake once per play. Without a package the value waits for one.
auto ULiberaEffectComponent::CheckCall(liberafx::GameCallKind What, FLiberaNameRef Name, TConstArrayView<double> Values,
    const TOptional<ELiberaSpatialValueKind>& Kind) const -> ELiberaRuntimeResult
{
    const auto text = FTCHARToUTF8(Name.Text);
    return ToLiberaResult(liberafx::checkGameCall(LiberaGameValuesDetail::Ports(Package), LiberaGameValuesDetail::Call(What, Name, text, Values, Kind)));
}

auto ULiberaEffectComponent::AnswerCall(liberafx::GameCallKind What, FLiberaNameRef Name, TConstArrayView<double> Values,
    const TOptional<ELiberaSpatialValueKind>& Kind, ELiberaRuntimeResult Result) -> ELiberaRuntimeResult
{
    LastResult = Result;
    const auto why = ToNativeResult(Result);
    if (!liberafx::isGameCallMistake(why)) return Result;
    if (auto* playback = EnsurePackagePlayback(); playback && !playback->FirstMistake(What, liberafx::NameId::of(Name.Id), why)) return Result;
    const auto text = FTCHARToUTF8(Name.Text);
    const auto* played = (TakesProperties() ? PackagePlayback->Package : Package).Get(); // another one may wait for the next Play
    const auto problem = liberafx::gameCallProblem(LiberaGameValuesDetail::Ports(played), LiberaGameValuesDetail::Call(What, Name, text, Values, Kind), why);
    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: %s"), *ShownName(), UTF8_TO_TCHAR(problem.c_str()));
    return Result;
}

FString ULiberaEffectComponent::ShownName() const
{
    const auto* owner = GetOwner();
    const auto name = owner ? owner->GetActorNameOrLabel() : GetName();
    return Package ? name + TEXT(" (") + Package->GetName() + TEXT(")") : name;
}

auto ULiberaEffectComponent::KeepGameValue(FLiberaNameRef Name, TConstArrayView<double> Values, TOptional<ELiberaSpatialValueKind> Kind)
    -> ELiberaRuntimeResult
{
    const auto given = !TakesProperties() ? CheckCall(liberafx::GameCallKind::SetProperty, Name, Values, Kind)
        : Kind ? PackagePlayback->SetPropertySpatial(Name, *Kind, Values) : PackagePlayback->SetPropertyValues(Name, Values);
    if (given != ELiberaRuntimeResult::Ok) return AnswerCall(liberafx::GameCallKind::SetProperty, Name, Values, Kind, given);
    auto* item = GameValues.FindByPredicate([&](const auto& entry) { return entry.Name.GetId() == Name.Id; });
    if (!item)
    {
        item = &GameValues.AddDefaulted_GetRef();
        item->Name = FLiberaName(Name.Text);
    }
    item->Values.Reset();
    item->Values.Append(Values.GetData(), Values.Num());
    item->Kind = Kind;
    item->ToldOf = {};
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::SetPropertyValues(FLiberaNameRef name, TConstArrayView<double> values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return KeepGameValue(name, values, {});
}

auto ULiberaEffectComponent::SetPropertySpatial(FLiberaNameRef name, ELiberaSpatialValueKind kind, TConstArrayView<double> values)
    -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return KeepGameValue(name, values, kind);
}

auto ULiberaEffectComponent::SetPropertyLocation(FLiberaNameRef name, FVector location) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return KeepGameValue(name, {location.X, location.Y, location.Z}, ELiberaSpatialValueKind::Position);
}

auto ULiberaEffectComponent::SetPropertyTransform(FLiberaNameRef name, const FTransform& transform) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return KeepGameValue(name, FLiberaEffectPlay::TransformValues(transform), ELiberaSpatialValueKind::Transform);
}

auto ULiberaEffectComponent::ClearProperty(FLiberaNameRef name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    const auto removed = GameValues.RemoveAll([&](const auto& entry) { return entry.Name.GetId() == name.Id; });
    const auto result = TakesProperties() ? PackagePlayback->ClearProperty(name) : removed != 0 ? ELiberaRuntimeResult::Ok
        : CheckCall(liberafx::GameCallKind::ClearProperty, name, {}, {});
    return AnswerCall(liberafx::GameCallKind::ClearProperty, name, {}, {}, result);
}

auto ULiberaEffectComponent::ClearProperties() -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (TakesProperties())
        for (const auto& item : GameValues) PackagePlayback->ClearProperty(item.Name);
    GameValues.Reset();
    return LastResult = ELiberaRuntimeResult::Ok;
}

// Before the first step, so what is born at time 0 has them.
void FLiberaEffectPlay::ApplyGameValues(liberafx::SpawnableHost& host)
{
    if (Effect().GameValues.IsEmpty()) return;
    for (auto& item : Effect().GameValues)
    {
        const auto result = LiberaGameValuesDetail::Give(host, item);
        if (result == liberafx::Result::Ok || item.ToldOf == FObjectKey(Package)) continue;
        item.ToldOf = FObjectKey(Package);
        const auto text = FTCHARToUTF8(*item.Name.GetText());
        const auto problem = liberafx::gameCallProblem(LiberaGameValuesDetail::Ports(Package),
            LiberaGameValuesDetail::Call(liberafx::GameCallKind::SetProperty, item.Name, text, item.Values, item.Kind), result);
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: %s The value waits for a package that takes it."), *Effect().ShownName(), UTF8_TO_TCHAR(problem.c_str()));
    }
}
