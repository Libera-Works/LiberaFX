// #290 (docs/design/game-api.md §2.3): the game's properties and Signals by name, and the settings and queries that the
// package playback has for this component.
#include "LiberaEffectComponent.h"
#include "Components/LiberaGameThread.h"

#include "Assets/LiberaAssetOverride.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <vector>

auto ULiberaEffectComponent::SetPropertyFloat(const FString& name, double value) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return SetPropertyValues(name, {value});
}

auto ULiberaEffectComponent::SetPropertyBool(const FString& name, bool value) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return SetPropertyValues(name, {value ? 1.0 : 0.0});
}

auto ULiberaEffectComponent::SetPropertyColor(const FString& name, FLinearColor color) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return SetPropertyValues(name, {color.R, color.G, color.B, color.A});
}

auto ULiberaEffectComponent::GetPropertyValues(const FString& name, TArray<double>& values) const -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    values.Reset();
    return Package && PackagePlayback ? PackagePlayback->GetPropertyValues(name, values) : ELiberaRuntimeResult::NotReady;
}

auto ULiberaEffectComponent::GetPropertyFloat(const FString& name, double& value) const -> ELiberaRuntimeResult
{
    value = 0;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto values = TArray<double>{};
    const auto result = GetPropertyValues(name, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    if (values.Num() != 1) return ELiberaRuntimeResult::InvalidValueType;
    value = values[0];
    return result;
}

auto ULiberaEffectComponent::GetPropertyBool(const FString& name, bool& value) const -> ELiberaRuntimeResult
{
    value = false;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto number = 0.0;
    const auto result = GetPropertyFloat(name, number);
    value = number != 0;
    return result;
}

auto ULiberaEffectComponent::GetPropertyColor(const FString& name, FLinearColor& color) const -> ELiberaRuntimeResult
{
    color = FLinearColor::Transparent;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto values = TArray<double>{};
    const auto result = GetPropertyValues(name, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    if (values.Num() != 4) return ELiberaRuntimeResult::InvalidValueType;
    color = FLinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]),
        static_cast<float>(values[3]));
    return result;
}

// #290: a property's place in Unreal's world. The axes and units only, as when it is set: a World Position is already
// absolute here, and what the game sets in another property goes in without the effect's origin, so it comes out without it.
static auto LiberaPropertyToWorld(const ULiberaSpawnableComponent& playback, liberafx::SpatialValueKind kind, TArray<double>& values)
    -> ELiberaRuntimeResult
{
    const auto numbers = values;
    return liberafx::effectToWorld(playback.EffectCoordinateBasis(), kind, numbers.GetData(), static_cast<std::size_t>(numbers.Num()),
        nullptr, values.GetData()) == liberafx::Result::Ok ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::InvalidArgument;
}

auto ULiberaEffectComponent::GetPropertyLocation(const FString& name, FVector& location) const -> ELiberaRuntimeResult
{
    location = FVector::ZeroVector;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto values = TArray<double>{};
    auto result = GetPropertyValues(name, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    if (values.Num() != 3) return ELiberaRuntimeResult::InvalidValueType;
    result = LiberaPropertyToWorld(*PackagePlayback, liberafx::SpatialValueKind::Position, values);
    if (result == ELiberaRuntimeResult::Ok) location = FVector(values[0], values[1], values[2]);
    return result;
}

auto ULiberaEffectComponent::GetPropertyTransform(const FString& name, FTransform& transform) const -> ELiberaRuntimeResult
{
    transform = FTransform::Identity;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto values = TArray<double>{};
    auto result = GetPropertyValues(name, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    if (values.Num() != 16) return ELiberaRuntimeResult::InvalidValueType;
    result = LiberaPropertyToWorld(*PackagePlayback, liberafx::SpatialValueKind::Transform, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    // Core is row-major for column vectors (translation in the last column); FMatrix composes row vectors.
    auto matrix = FMatrix::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[column][row] = values[row * 4 + column];
    transform = FTransform(matrix);
    return result;
}

auto ULiberaEffectComponent::ClearProperty(const FString& name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->ClearProperty(name);
}

auto ULiberaEffectComponent::GetGameIoPorts() const -> TArray<FLiberaGameIoPort>
{
    auto ports = TArray<FLiberaGameIoPort>{};
    if (!Package) return ports;
    const auto played = LiberaPlayedPackage(*Package);
    auto found = std::vector<liberafx::PackageGameIoPort>{};
    if (liberafx::readPackageGameIo(played.Bytes.GetData(), played.Bytes.Num(), found) != liberafx::Result::Ok) return ports;
    for (const auto& port : found)
    {
        const auto kind = static_cast<ELiberaGameIoEventKind>(port.kind);
        const auto name = FString(UTF8_TO_TCHAR(port.name.c_str()));
        const auto signal = kind == ELiberaGameIoEventKind::InputSignal || kind == ELiberaGameIoEventKind::OutputSignal;
        // #196: the property of the same name right after a Signal is that Signal's value, not a property of the game.
        if (!signal && !ports.IsEmpty() && ports.Last().Name == name &&
            (ports.Last().Kind == ELiberaGameIoEventKind::InputSignal || ports.Last().Kind == ELiberaGameIoEventKind::OutputSignal))
        {
            if (ports.Last().Width == 0)
            {
                ports.Last().Width = static_cast<int32>(port.width);
                ports.Last().bIsColor = port.isColor;
            }
            continue;
        }
        auto& item = ports.AddDefaulted_GetRef();
        item.Name = name;
        item.Kind = kind;
        item.Width = signal ? 0 : static_cast<int32>(port.width);
        item.bIsColor = port.isColor;
        item.bIsBool = port.isBool;
        if (port.settable) item.InitialValues.Append(port.initial.data(), port.width);
    }
    return ports;
}

auto ULiberaEffectComponent::SetInitialPropertyValues(const FString& Name, const TArray<double>& Values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (Name.IsEmpty() || Values.IsEmpty() || Values.Num() > 4) return LastResult = ELiberaRuntimeResult::InvalidArgument;
    for (const auto value : Values)
        if (!FMath::IsFinite(value)) return LastResult = ELiberaRuntimeResult::InvalidArgument;
    // Without a package the value waits for one.
    if (const auto ports = GetGameIoPorts(); !ports.IsEmpty())
    {
        const auto* port = ports.FindByPredicate([&](const auto& item) { return !item.InitialValues.IsEmpty() && item.Name.Equals(Name, ESearchCase::CaseSensitive); });
        if (!port) return LastResult = ELiberaRuntimeResult::NodeNotFound;
        if (port->InitialValues.Num() != Values.Num()) return LastResult = ELiberaRuntimeResult::InvalidValueType;
    }
    auto* item = InitialProperties.FindByPredicate([&](const auto& entry) { return entry.Name.Equals(Name, ESearchCase::CaseSensitive); });
    if (!item)
    {
        item = &InitialProperties.AddDefaulted_GetRef();
        item->Name = Name;
    }
    item->Values = Values;
    if (PackagePlayback) PackagePlayback->SetInitialProperties(InitialProperties);
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::SetInitialPropertyFloat(const FString& Name, double Value) -> ELiberaRuntimeResult
{
    return SetInitialPropertyValues(Name, {Value});
}

auto ULiberaEffectComponent::SetInitialPropertyBool(const FString& Name, bool Value) -> ELiberaRuntimeResult
{
    return SetInitialPropertyValues(Name, {Value ? 1.0 : 0.0});
}

auto ULiberaEffectComponent::SetInitialPropertyColor(const FString& Name, FLinearColor Color) -> ELiberaRuntimeResult
{
    return SetInitialPropertyValues(Name, {Color.R, Color.G, Color.B, Color.A});
}

auto ULiberaEffectComponent::ClearInitialProperty(const FString& Name) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    InitialProperties.RemoveAll([&](const auto& entry) { return entry.Name.Equals(Name, ESearchCase::CaseSensitive); });
    if (PackagePlayback) PackagePlayback->SetInitialProperties(InitialProperties);
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::SetTimeScale(double ratio) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!FMath::IsFinite(ratio) || ratio < 0 || ratio > 1000000) return LastResult = ELiberaRuntimeResult::InvalidArgument;
    if (Package && PackagePlayback)
    {
        const auto result = PackagePlayback->SetTimeScale(ratio);
        if (result != ELiberaRuntimeResult::Ok) return LastResult = result;
    }
    TimeScale = ratio;
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::SetSeed(int64 NewSeed) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (NewSeed < 0 || NewSeed > 0xffffffffll) return LastResult = ELiberaRuntimeResult::InvalidArgument;
    if (Package && PackagePlayback)
    {
        const auto result = PackagePlayback->SetSeed(NewSeed);
        if (result != ELiberaRuntimeResult::Ok) return LastResult = result;
    }
    Seed = NewSeed;
    bOverrideSeed = true;
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::ClearSeed() -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    bOverrideSeed = false;
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::SetRenderInterpolation(bool bOn) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return LastResult = Package && PackagePlayback ? PackagePlayback->SetRenderInterpolation(bOn) : ELiberaRuntimeResult::NotReady;
}

int64 ULiberaEffectComponent::GetInstanceSeed() const
{
    if (Package && PackagePlayback && PackagePlayback->GetState() != ELiberaEffectState::Idle) return PackagePlayback->GetInstanceSeed();
    return bOverrideSeed ? Seed : 0;
}

ELiberaTopologyBackend ULiberaEffectComponent::GetTopologyBackendInUse() const
{
    return PackagePlayback ? PackagePlayback->GetTopologyBackendInUse() : ELiberaTopologyBackend::Parent;
}

bool ULiberaEffectComponent::UsesPreparedStorage() const
{
    return PackagePlayback && PackagePlayback->UsesPreparedStorage();
}

auto ULiberaEffectComponent::Prewarm() -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto* playback = Package ? EnsurePackagePlayback() : nullptr;
    if (!playback) return LastResult = ELiberaRuntimeResult::NotReady;
    // The package playback may play another package now; the pool is made from the settings of the next Play.
    const auto playing = playback->Package;
    playback->Package = Package;
    playback->EventCapacity = EventCapacity;
    playback->InstructionBudget = PackageInstructionBudget;
    playback->MaxActivePerTemplate = MaxActivePerTemplate;
    playback->MemoryBudgetBytesPerTemplate = MemoryBudgetBytesPerTemplate;
    playback->TopologyBackend = TopologyBackend;
    playback->PreparedHostCapacity = PreparedHostCapacity;
    playback->PreparationWorkers = PreparationWorkers;
    const auto result = playback->Prewarm();
    playback->Package = playing;
    return LastResult = result;
}

#if WITH_EDITOR
void ULiberaEffectComponent::BakePointSetMeshes()
{
    const auto idle = GetState() == ELiberaEffectState::Idle;
    if (Restart() == ELiberaRuntimeResult::Ok && idle) Stop();
}
#endif

void ULiberaEffectComponent::SetPointSetPoints(const FString& Slot, const TArray<FVector>& Positions, const TArray<FLinearColor>& Colors)
{
    LIBERA_GAME_THREAD_OR();
    if (auto* playback = EnsurePackagePlayback()) playback->SetPointSetPoints(Slot, Positions, Colors);
}

void ULiberaEffectComponent::SetBoneSlot(const FString& Slot, const FString& Bones, USkinnedMeshComponent* Skeleton)
{
    LIBERA_GAME_THREAD_OR();
    auto* entry = BoneSlots.FindByPredicate([&](const FLiberaBoneSlot& item) { return item.Slot == Slot; });
    if (!entry) entry = &BoneSlots.AddDefaulted_GetRef();
    entry->Slot = Slot;
    entry->Bones = Bones;
    entry->Skeleton = Skeleton;
    // The playback takes the list with its next step (SyncSettings).
}

void ULiberaEffectComponent::SetEffectOrigin(FVector WorldPosition)
{
    LIBERA_GAME_THREAD_OR();
    if (auto* playback = EnsurePackagePlayback()) playback->SetEffectOrigin(WorldPosition);
}

void ULiberaEffectComponent::ClearEffectOrigin()
{
    LIBERA_GAME_THREAD_OR();
    if (PackagePlayback) PackagePlayback->ClearEffectOrigin();
}

void ULiberaEffectComponent::SetCameraView(const FString& View, UCameraComponent* Camera)
{
    LIBERA_GAME_THREAD_OR();
    if (auto* playback = EnsurePackagePlayback()) playback->SetCameraView(View, Camera);
}

auto ULiberaEffectComponent::SetPropertyValues(const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetPropertyValues(name, values);
}

auto ULiberaEffectComponent::SetPropertySpatial(const FString& name, ELiberaSpatialValueKind kind,
    const TArray<double>& values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetPropertySpatial(name, kind, values);
}

auto ULiberaEffectComponent::SetPropertyLocation(const FString& name, FVector location) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetPropertyLocation(name, location);
}

auto ULiberaEffectComponent::SetPropertyTransform(const FString& name, const FTransform& transform)
    -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetPropertyTransform(name, transform);
}

auto ULiberaEffectComponent::ConvertEffectToWorld(ELiberaSpatialValueKind kind, const TArray<double>& effectValues,
    TArray<double>& worldValues) const -> ELiberaRuntimeResult
{
    if (PackagePlayback) return PackagePlayback->ConvertEffectToWorld(kind, effectValues, worldValues);
    // Not playing yet: this component's basis, origin at the world origin.
    worldValues.Reset();
    const auto width = effectValues.Num(); // effectToWorld checks it
    worldValues.SetNumZeroed(width);
    if (liberafx::effectToWorld(liberafx::CoordinateBasis{{EffectAxes.X, EffectAxes.Y, EffectAxes.Z}, HostUnitsPerMetre},
            static_cast<liberafx::SpatialValueKind>(kind), effectValues.GetData(), static_cast<std::size_t>(width), nullptr,
            worldValues.GetData()) != liberafx::Result::Ok)
    {
        worldValues.Reset();
        return ELiberaRuntimeResult::InvalidArgument;
    }
    return ELiberaRuntimeResult::Ok;
}

FVector ULiberaEffectComponent::EffectLocationToWorld(FVector effectLocation) const
{
    auto world = TArray<double>{};
    return ConvertEffectToWorld(ELiberaSpatialValueKind::Position, {effectLocation.X, effectLocation.Y, effectLocation.Z},
        world) == ELiberaRuntimeResult::Ok ? FVector(world[0], world[1], world[2]) : FVector(NAN, NAN, NAN);
}

auto ULiberaEffectComponent::SetOwnerMatrix(const TArray<double>& values) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady;
    return LastResult = PackagePlayback->SetOwnerMatrix(values);
}

// #196: valued signals, forwarded to the package playback.
#define LIBERA_FORWARD_SIGNAL(Call) \
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy); \
    if (!Package || !PackagePlayback) return LastResult = ELiberaRuntimeResult::NotReady; \
    auto playback = PackagePlayback; \
    auto result = playback->Call; \
    if (PackagePlayback == playback) SyncPackageState(); \
    return LastResult = result

auto ULiberaEffectComponent::SendSignalValues(const FString& name, const TArray<double>& values)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(SendSignalValues(name, values)); }
auto ULiberaEffectComponent::SendSignalFloat(const FString& name, double value)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(SendSignalFloat(name, value)); }
auto ULiberaEffectComponent::SendSignalColor(const FString& name, FLinearColor color)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(SendSignalColor(name, color)); }
auto ULiberaEffectComponent::SendSignalLocation(const FString& name, FVector location)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(SendSignalLocation(name, location)); }
auto ULiberaEffectComponent::SendSignalTransform(const FString& name, const FTransform& transform)
    -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(SendSignalTransform(name, transform)); }
auto ULiberaEffectComponent::SendSignalSpatial(const FString& name, ELiberaSpatialValueKind kind,
    const TArray<double>& values) -> ELiberaRuntimeResult { LIBERA_FORWARD_SIGNAL(SendSignalSpatial(name, kind, values)); }
auto ULiberaEffectComponent::FireInstanceSignalWithValues(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, const TArray<double>& values) -> ELiberaRuntimeResult
{ LIBERA_FORWARD_SIGNAL(FireInstanceSignalWithValues(generation, containerId, instanceId, name, values)); }
auto ULiberaEffectComponent::FireInstanceSpatialSignal(int64 generation, FGuid containerId, int64 instanceId,
    const FString& name, ELiberaSpatialValueKind kind, const TArray<double>& values) -> ELiberaRuntimeResult
{ LIBERA_FORWARD_SIGNAL(FireInstanceSpatialSignal(generation, containerId, instanceId, name, kind, values)); }
#undef LIBERA_FORWARD_SIGNAL
