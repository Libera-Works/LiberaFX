// #290 (docs/design/game-api.md §9.1): handlers bound to one Signal, and the Output Properties that come with it.
#include "LiberaGameIoEventLibrary.h"

#include "Components/LiberaGameThread.h"
#include "LiberaEffectComponent.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponentPrivate.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

ULiberaSpawnableComponent::FEventDelivery::FEventDelivery(ULiberaSpawnableComponent& component)
    : Component(component), Outer(component.DeliveringHost), Host(component.NativeHost.Get()),
      OuterDelivery(component.CurrentDelivery)
{
    Component.DeliveringHost = Host;
}

ULiberaSpawnableComponent::FEventDelivery::~FEventDelivery()
{
    Component.CurrentDelivery = OuterDelivery;
    if (Outer == Host) return; // inside a handler of the same host: that delivery ends it
    // A start in a handler took both away already.
    if (Component.DeliveringHost == Host) Component.DeliveringHost = Outer;
    if (Component.HeldHost.Get() == Host) Component.HeldHost.Reset();
}

auto ULiberaSpawnableComponent::GetEventProperty(const FLiberaGameIoEvent& event, const FString& name,
    TArray<double>& values) const -> ELiberaRuntimeResult
{
    values.Reset();
    if (!DeliveringHost || event.Delivery == 0 || event.Delivery != CurrentDelivery) return ELiberaRuntimeResult::NotReady;
    auto native = liberafx::NamedIoEvent{};
    native.kind = liberafx::NamedIoKind::OutputSignal;
    native.properties = static_cast<uint32>(event.Properties);
    double lanes[16]{};
    auto width = std::uint8_t{};
    const auto result = DeliveringHost->eventProperty(native, FTCHARToUTF8(*name).Get(), lanes, width);
    if (result == liberafx::Result::Ok) values.Append(lanes, width);
    return ToLiberaResult(result);
}

auto ULiberaSpawnableComponent::GetEventPropertyInWorld(const FLiberaGameIoEvent& event, const FString& name,
    ELiberaSpatialValueKind kind, TArray<double>& world) const -> ELiberaRuntimeResult
{
    auto values = TArray<double>{};
    world.Reset();
    const auto read = GetEventProperty(event, name, values);
    if (read != ELiberaRuntimeResult::Ok) return read;
    const auto width = values.Num();
    if (!liberafx::validSpatialWidth(static_cast<liberafx::SpatialValueKind>(kind), static_cast<std::size_t>(width))) return ELiberaRuntimeResult::InvalidValueType;
    world.SetNumZeroed(width);
    // Axes and units only: what the game sets as a place comes back as that place (§3.3).
    const auto result = liberafx::convertCoordinates(DeliveringHost->coordinateBasis(),
        static_cast<liberafx::SpatialValueKind>(kind), true, values.GetData(), static_cast<std::size_t>(width), world.GetData());
    if (result != liberafx::Result::Ok) world.Reset();
    return ToLiberaResult(result);
}

bool ULiberaSpawnableComponent::HasOutputSignal(const FString& name, FString& names) const
{
    names = NativeHost ? FString(UTF8_TO_TCHAR(NativeHost->outputSignalNames().c_str())) : FString{};
    auto all = TArray<FString>{};
    names.ParseIntoArray(all, TEXT("\n"));
    names = all.IsEmpty() ? FString(TEXT("none")) : FString::Join(all, TEXT(", "));
    return all.ContainsByPredicate([&](const auto& item) { return item.Equals(name, ESearchCase::CaseSensitive); });
}

auto ULiberaEffectComponent::BindSignal(const FString& Name, const FLiberaSignalHandler& Handler) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (Name.IsEmpty() || !Handler.IsBound()) return LastResult = ELiberaRuntimeResult::InvalidArgument;
    auto names = FString{};
    if (Package && PackagePlayback && PackagePlayback->HasHost() && !PackagePlayback->HasOutputSignal(Name, names))
    {
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s has no Output Signal '%s'. It has: %s."), *Package->GetName(), *Name, *names);
        return LastResult = ELiberaRuntimeResult::NodeNotFound;
    }
    const auto id = FLiberaName::IdOf(*Name);
    SignalBindings.RemoveAll([](const auto& item) { return !item.Handler.IsBound(); }); // of objects that are gone
    if (!SignalBindings.ContainsByPredicate([&](const auto& item) { return item.Is(id, Handler); }))
        SignalBindings.Add({FLiberaName(Name), Handler});
    return LastResult = ELiberaRuntimeResult::Ok;
}

auto ULiberaEffectComponent::UnbindSignal(const FString& Name, const FLiberaSignalHandler& Handler) -> ELiberaRuntimeResult
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (Name.IsEmpty()) return LastResult = ELiberaRuntimeResult::InvalidArgument;
    const auto id = FLiberaName::IdOf(*Name);
    const auto removed = SignalBindings.RemoveAll([&](const auto& item) { return item.Is(id, Handler); });
    return LastResult = removed ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::NodeNotFound;
}

void ULiberaEffectComponent::CallSignalBindings(const FLiberaGameIoEvent& event)
{
    // What a handler binds or unbinds counts from the next event.
    auto handlers = TArray<FLiberaSignalHandler, TInlineAllocator<4>>{};
    for (const auto& item : SignalBindings)
        if (item.Name.GetId() == event.NameId) handlers.Add(item.Handler);
    for (const auto& handler : handlers)
    {
        if (!IsValid(this)) return; // a handler destroyed the effect
        handler.ExecuteIfBound(event);
    }
}

void ULiberaEffectComponent::CheckSignalBindings() const
{
    auto names = FString{};
    for (const auto& item : SignalBindings)
        if (PackagePlayback && Package && !PackagePlayback->HasOutputSignal(item.Name.GetText(), names))
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: a handler is bound to the Signal '%s', which %s does not have. It has: %s."),
                *item.Name.GetText(), *Package->GetName(), *names);
}

auto ULiberaGameIoEventLibrary::GetPropertyValues(const FLiberaGameIoEvent& Event, const FString& Name, TArray<double>& Values)
    -> ELiberaRuntimeResult
{
    Values.Reset();
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (const auto* globals = Event.Globals.Get()) return globals->GetEventProperty(Event, Name, Values);
    const auto* source = Event.Source.Get();
    return source ? source->GetEventProperty(Event, Name, Values) : ELiberaRuntimeResult::NotReady;
}

static ELiberaRuntimeResult InWorld(const FLiberaGameIoEvent& event, const FString& name, ELiberaSpatialValueKind kind, TArray<double>& world)
{
    if (const auto* globals = event.Globals.Get()) return globals->GetEventPropertyInWorld(event, name, kind, world);
    const auto* source = event.Source.Get();
    return source ? source->GetEventPropertyInWorld(event, name, kind, world) : ELiberaRuntimeResult::NotReady;
}

auto ULiberaGameIoEventLibrary::GetPropertyFloat(const FLiberaGameIoEvent& Event, const FString& Name, double& Value)
    -> ELiberaRuntimeResult
{
    Value = 0;
    auto values = TArray<double>{};
    const auto result = GetPropertyValues(Event, Name, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    if (values.Num() != 1) return ELiberaRuntimeResult::InvalidValueType;
    Value = values[0];
    return result;
}

auto ULiberaGameIoEventLibrary::GetPropertyBool(const FLiberaGameIoEvent& Event, const FString& Name, bool& Value)
    -> ELiberaRuntimeResult
{
    auto number = 0.0;
    const auto result = GetPropertyFloat(Event, Name, number);
    Value = number != 0;
    return result;
}

auto ULiberaGameIoEventLibrary::GetPropertyColor(const FLiberaGameIoEvent& Event, const FString& Name, FLinearColor& Color)
    -> ELiberaRuntimeResult
{
    Color = FLinearColor::Transparent;
    auto values = TArray<double>{};
    const auto result = GetPropertyValues(Event, Name, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    if (values.Num() != 4) return ELiberaRuntimeResult::InvalidValueType;
    Color = FLinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]),
        static_cast<float>(values[3]));
    return result;
}

auto ULiberaGameIoEventLibrary::GetPropertyLocation(const FLiberaGameIoEvent& Event, const FString& Name, FVector& Location)
    -> ELiberaRuntimeResult
{
    Location = FVector::ZeroVector;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto world = TArray<double>{};
    const auto result = InWorld(Event, Name, ELiberaSpatialValueKind::Position, world);
    if (result == ELiberaRuntimeResult::Ok) Location = FVector(world[0], world[1], world[2]);
    return result;
}

auto ULiberaGameIoEventLibrary::GetPropertyTransform(const FLiberaGameIoEvent& Event, const FString& Name, FTransform& Transform)
    -> ELiberaRuntimeResult
{
    Transform = FTransform::Identity;
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    auto world = TArray<double>{};
    const auto result = InWorld(Event, Name, ELiberaSpatialValueKind::Transform, world);
    if (result != ELiberaRuntimeResult::Ok) return result;
    // Core is row-major for column vectors (translation in the last column); FMatrix composes row vectors.
    auto matrix = FMatrix::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[column][row] = world[row * 4 + column];
    Transform = FTransform(matrix);
    return result;
}
