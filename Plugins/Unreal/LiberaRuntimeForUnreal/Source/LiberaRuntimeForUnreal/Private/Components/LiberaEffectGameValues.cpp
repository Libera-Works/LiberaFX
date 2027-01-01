// #290 (docs/design/game-api.md §11): what the game gave the Input Properties. The values belong to the component, not to one
// play: they wait for Play, and stay until Clear Property.
#include "LiberaEffectComponent.h"

#include "Assets/LiberaAssetOverride.h"
#include "Components/LiberaGameThread.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "Transport/LiberaNativeState.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <string_view>
#include <vector>

namespace LiberaGameValuesDetail
{
static FString TypeName(int32 width, bool isBool, bool isColor)
{
    if (isBool) return TEXT("Bool");
    if (isColor) return TEXT("Color");
    return width == 1 ? FString(TEXT("Float")) : width == 16 ? FString(TEXT("Matrix")) : FString::Printf(TEXT("Vector%d"), width);
}

static std::vector<liberafx::PackageGameIoPort> Ports(const ULiberaSpawnableAsset* package)
{
    auto ports = std::vector<liberafx::PackageGameIoPort>{};
    if (!package) return ports;
    const auto played = LiberaPlayedPackage(*package);
    if (liberafx::readPackageGameIo(played.Bytes.GetData(), played.Bytes.Num(), ports) != liberafx::Result::Ok) ports.clear();
    return ports;
}

static ELiberaRuntimeResult Fits(const std::vector<liberafx::PackageGameIoPort>& ports, FLiberaNameRef name, int32 width, FString& problem)
{
    for (const auto& port : ports)
        if (!port.signalValue && port.kind == static_cast<std::uint8_t>(ELiberaGameIoEventKind::InputProperty) && liberafx::NameId(std::string_view(port.name)) == liberafx::NameId::of(name.Id))
        {
            problem = FString::Printf(TEXT("The Input Property %s is a %s, and the value is a %s."), name.Text,
                *TypeName(port.width, port.isBool, port.isColor), *TypeName(width, false, false));
            return port.width == width ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::InvalidValueType;
        }
    problem = FString::Printf(TEXT("The effect has no Input Property %s."), name.Text);
    return ELiberaRuntimeResult::NodeNotFound;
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

// Without a package the value waits for one.
auto ULiberaEffectComponent::CheckGameValue(FLiberaNameRef Name, TConstArrayView<double> Values,
    const TOptional<ELiberaSpatialValueKind>& Kind, FString& Problem) const -> ELiberaRuntimeResult
{
    const auto width = Values.Num();
    Problem = TEXT("A property needs a name and 1, 2, 3, 4 or 16 finite values.");
    if (Name.IsEmpty() || (width != 16 && (width < 1 || width > 4))) return ELiberaRuntimeResult::InvalidArgument;
    for (const auto value : Values)
        if (!FMath::IsFinite(value)) return ELiberaRuntimeResult::InvalidArgument;
    if (Kind && !liberafx::validSpatialWidth(static_cast<liberafx::SpatialValueKind>(*Kind), static_cast<std::size_t>(width)))
    {
        Problem = FString::Printf(TEXT("%s takes another number of values than %d."),
            *StaticEnum<ELiberaSpatialValueKind>()->GetNameStringByValue(static_cast<int64>(*Kind)), width);
        return ELiberaRuntimeResult::InvalidArgument;
    }
    const auto ports = LiberaGameValuesDetail::Ports(Package);
    return ports.empty() ? ELiberaRuntimeResult::Ok : LiberaGameValuesDetail::Fits(ports, Name, width, Problem);
}

auto ULiberaEffectComponent::RefuseProperty(ELiberaRuntimeResult Result, const FString& Problem) -> ELiberaRuntimeResult
{
    LastResult = Result;
    LastError = Problem;
    if (PackagePlayback) PackagePlayback->ReportedError = Problem; // it does not explain the next error
    OnError.Broadcast(Result, Problem);
    return Result;
}

auto ULiberaEffectComponent::KeepGameValue(FLiberaNameRef Name, TConstArrayView<double> Values, TOptional<ELiberaSpatialValueKind> Kind)
    -> ELiberaRuntimeResult
{
    if (TakesProperties())
    {
        const auto given = Kind ? PackagePlayback->SetPropertySpatial(Name, *Kind, Values) : PackagePlayback->SetPropertyValues(Name, Values);
        if (given != ELiberaRuntimeResult::Ok) return LastResult = given;
    }
    else
    {
        auto problem = FString{};
        if (const auto result = CheckGameValue(Name, Values, Kind, problem); result != ELiberaRuntimeResult::Ok)
            return RefuseProperty(result, problem);
    }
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
    return KeepGameValue(name, ULiberaSpawnableComponent::TransformValues(transform), ELiberaSpatialValueKind::Transform);
}

auto ULiberaEffectComponent::ClearProperty(FLiberaNameRef name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    const auto removed = GameValues.RemoveAll([&](const auto& entry) { return entry.Name.GetId() == name.Id; });
    if (TakesProperties()) return LastResult = PackagePlayback->ClearProperty(name);
    if (removed != 0) return LastResult = ELiberaRuntimeResult::Ok;
    auto problem = FString{};
    const auto ports = LiberaGameValuesDetail::Ports(Package);
    const auto known = ports.empty() || LiberaGameValuesDetail::Fits(ports, name, 0, problem) != ELiberaRuntimeResult::NodeNotFound;
    return known ? LastResult = ELiberaRuntimeResult::Ok : RefuseProperty(ELiberaRuntimeResult::NodeNotFound, problem);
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
void ULiberaSpawnableComponent::ApplyGameValues(liberafx::SpawnableHost& host)
{
    if (Effect().GameValues.IsEmpty()) return;
    const auto ports = LiberaGameValuesDetail::Ports(Package);
    for (auto& item : Effect().GameValues)
    {
        auto problem = FString{};
        if (LiberaGameValuesDetail::Fits(ports, item.Name, item.Values.Num(), problem) == ELiberaRuntimeResult::Ok)
        {
            const auto result = LiberaGameValuesDetail::Give(host, item);
            if (result == liberafx::Result::Ok) continue;
            problem = FString::Printf(TEXT("Setting the property %s failed: %s."), *item.Name.GetText(),
                *StaticEnum<ELiberaRuntimeResult>()->GetNameStringByValue(static_cast<int64>(ToLiberaResult(result))));
        }
        if (item.ToldOf == FObjectKey(Package)) continue;
        item.ToldOf = FObjectKey(Package);
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: %s The value waits for a package that takes it."), *Package->GetName(), *problem);
    }
}
