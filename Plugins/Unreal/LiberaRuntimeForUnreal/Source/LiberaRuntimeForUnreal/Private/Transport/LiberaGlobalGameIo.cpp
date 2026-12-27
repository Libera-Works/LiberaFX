// #290 (docs/design/game-api.md §9.2): the globals of a running game. The store itself is Core's liberafx::GlobalGameIo.
#include "LiberaGlobalGameIo.h"

#include "Components/LiberaGameThread.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "LiberaEffectComponent.h"
#include "LiberaNativeState.h"
#include "LiberaSharedEffectWorld.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaGlobals, Log, All);

namespace LiberaGlobalsDetail
{
liberafx::GlobalId NativeId(const FLiberaGlobalId& id)
{
    auto bytes = liberafx::GlobalId{};
    LiberaNodeIdBytes(id.Id, bytes);
    return bytes;
}

FGuid EngineId(const liberafx::GlobalId& id)
{
    const auto word = [&](int32 at) { return uint32(id[at]) << 24 | uint32(id[at + 1]) << 16 | uint32(id[at + 2]) << 8 | uint32(id[at + 3]); };
    return FGuid(word(0), word(4), word(8), word(12));
}

// FMatrix composes row vectors; Core stores row-major for column vectors (translation in the last column).
TArray<double> Numbers(const FTransform& transform)
{
    const auto matrix = transform.ToMatrixWithScale();
    auto values = TArray<double>{};
    values.SetNumUninitialized(16);
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) values[row * 4 + column] = matrix.M[column][row];
    return values;
}

#if WITH_EDITOR
// A packaged game has the file only when its folder is staged as it is.
bool IsPackaged(const FString& path)
{
    auto file = FPaths::ConvertRelativePathToFull(path);
    for (const auto* key : {TEXT("DirectoriesToAlwaysStageAsUFS"), TEXT("DirectoriesToAlwaysStageAsNonUFS")})
    {
        auto folders = TArray<FString>{};
        GConfig->GetArray(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), key, folders, GGameIni);
        for (const auto& folder : folders)
        {
            auto name = FString{};
            if (FParse::Value(*folder, TEXT("Path="), name) &&
                FPaths::IsUnderDirectory(file, FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), name))))
                return true;
        }
    }
    return false;
}
#endif

bool LoadSettingsList(liberafx::GlobalGameIo& store)
{
    auto path = GetDefault<ULiberaGlobalGameIoSettings>()->ListFile.FilePath;
    if (path.IsEmpty()) return false;
    if (FPaths::IsRelative(path)) path = FPaths::Combine(FPaths::ProjectDir(), path);
    auto json = FString{};
    if (!FFileHelper::LoadFileToString(json, *path))
    {
        UE_LOG(LogLiberaGlobals, Error, TEXT("LIBERA FX: cannot read the project's list of globals '%s' (Project Settings > Plugins > "
            "Libera Global Game I/O). A packaged game has it only when it is in a folder below Content that is in \"Additional Non-Asset "
            "Directories to Package\". Without it each effect brings its own globals with it."), *path);
        return false;
    }
    const auto text = FTCHARToUTF8(*json);
    if (store.loadList(text.Get(), static_cast<std::size_t>(text.Length())) != liberafx::Result::Ok)
    {
        UE_LOG(LogLiberaGlobals, Error, TEXT("LIBERA FX: '%s' is not a valid list of globals. Save the project settings in the editor again."), *path);
        return false;
    }
#if WITH_EDITOR
    if (!IsPackaged(path))
        UE_LOG(LogLiberaGlobals, Warning, TEXT("LIBERA FX: a packaged game will not have the list of globals '%s'. Put it in a folder below "
            "Content and add that folder to \"Additional Non-Asset Directories to Package\" (Project Settings > Packaging)."), *path);
#endif
    return true;
}
}

// ---- The store ----

ULiberaGlobals* ULiberaGlobals::Get(const UObject* WorldContext)
{
    const auto* world = GEngine && WorldContext ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
    const auto* game = world ? world->GetGameInstance() : nullptr;
    return game ? game->GetSubsystem<ULiberaGlobals>() : nullptr;
}

std::shared_ptr<liberafx::GlobalGameIo> ULiberaGlobals::Store()
{
    const FScopeLock lock(&Lock);
    if (Made || bEnded) return Made;
    auto store = std::shared_ptr<liberafx::GlobalGameIo>{};
    if (liberafx::GlobalGameIo::create(store) != liberafx::Result::Ok ||
        store->setCoordinateBasis(liberafx::CoordinateBasis::unreal()) != liberafx::Result::Ok)
        return nullptr;
    bHasList = LiberaGlobalsDetail::LoadSettingsList(*store);
    return Made = MoveTemp(store);
}

bool ULiberaGlobals::HasStore() const
{
    const FScopeLock lock(&Lock);
    return Made != nullptr;
}

ELiberaRuntimeResult ULiberaGlobals::SetList(const FString& Json)
{
    const auto store = Store();
    if (!store) return ELiberaRuntimeResult::NotReady;
    const auto text = FTCHARToUTF8(*Json);
    const auto result = ToLiberaResult(store->loadList(text.Get(), static_cast<std::size_t>(text.Length())));
    const FScopeLock lock(&Lock);
    bHasList = bHasList || result == ELiberaRuntimeResult::Ok;
    return result;
}

void ULiberaGlobals::Deinitialize()
{
    {
        const FScopeLock lock(&Lock);
        bEnded = true;
        Made.reset();
    }
    Bindings.Reset();
    Senders.Reset();
    OnSignal.Clear();
    OnStateSignal.Clear();
    States.reset();
    Players.Reset();
    Super::Deinitialize();
}

void ULiberaGlobals::AdoptBasis(const liberafx::SpawnableHost& host, liberafx::GlobalGameIo& store)
{
    const auto basis = host.coordinateBasis();
    const auto axes = FIntVector(basis.axes[0], basis.axes[1], basis.axes[2]);
    if (Axes == FIntVector::ZeroValue)
    {
        Axes = axes;
        UnitsPerMetre = basis.unitsPerMetre;
        (void)store.setCoordinateBasis(basis);
    }
    else if (!bMixedBasisWarned && (Axes != axes || UnitsPerMetre != basis.unitsPerMetre))
    {
        bMixedBasisWarned = true;
        UE_LOG(LogLiberaGlobals, Warning, TEXT("LIBERA FX: effects with different Effect Axes or Host Units Per Metre share the game's globals; "
            "places and transforms are converted with the first effect's. Give them the same basis."));
    }
}

void ULiberaGlobals::Join(ULiberaSpawnableComponent& component, liberafx::SpawnableHost& host)
{
    const auto store = Store();
    if (!store) return;
    AdoptBasis(host, *store);
    component.GlobalSender = ++LastSender;
    Senders.Add(component.GlobalSender, &component);
    host.setGlobalSender(component.GlobalSender);
    // The first step is made alone, before the world's next advance: the effect has the store itself until then.
    if (const auto result = host.setGlobalGameIo(store); result != liberafx::Result::Ok)
        UE_LOG(LogLiberaGlobals, Error, TEXT("LIBERA FX: an effect cannot use the game's globals (%s)."),
            *UEnum::GetValueAsString(ToLiberaResult(result)));
    LiberaSharedEffects::UseGlobals(component.GetWorld(), *this, store);
    if (const auto mismatches = store->statistics().typeMismatches; mismatches > TypeMismatches)
    {
        TypeMismatches = mismatches;
        UE_LOG(LogLiberaGlobals, Warning, TEXT("LIBERA FX: %s was exported when one of its globals had another type. That one keeps its "
            "initial value and hears nothing. Export the effect again."), component.Package ? *component.Package->GetName() : TEXT("an effect"));
    }
}

void ULiberaGlobals::Leave(ULiberaSpawnableComponent& component)
{
    Senders.Remove(component.GlobalSender);
    component.GlobalSender = 0;
}

// ---- The game's calls: any thread ----

ELiberaRuntimeResult ULiberaGlobals::Say(const FLiberaGlobalId& id, ELiberaRuntimeResult result, const TCHAR* what)
{
    if (result != ELiberaRuntimeResult::NodeNotFound && result != ELiberaRuntimeResult::InvalidValueType) return result;
    const FScopeLock lock(&Lock);
    auto known = false;
    Told.Add(id.Id, &known);
    if (known) return result;
    UE_LOG(LogLiberaGlobals, Warning, TEXT("LIBERA FX: %s"), result == ELiberaRuntimeResult::NodeNotFound
        ? *FString::Printf(TEXT("the project has no %s with the id %s. Generate the files of the globals again."), what, *id.Id.ToString(EGuidFormats::DigitsWithHyphensLower))
        : *FString::Printf(TEXT("the %s %s has another type. Generate the files of the globals again."), what, *id.Id.ToString(EGuidFormats::DigitsWithHyphensLower)));
    return result;
}

ELiberaRuntimeResult ULiberaGlobals::Set(const FLiberaGlobalId& id, const ELiberaSpatialValueKind* kind, TConstArrayView<double> values)
{
    const auto store = Store();
    if (!store) return ELiberaRuntimeResult::NotReady;
    const auto native = LiberaGlobalsDetail::NativeId(id);
    const auto width = static_cast<std::size_t>(values.Num());
    return Say(id, ToLiberaResult(kind ? store->setSpatialProperty(native, static_cast<liberafx::SpatialValueKind>(*kind), values.GetData(), width)
                                       : store->setProperty(native, values.GetData(), width)), TEXT("global Input Property"));
}

ELiberaRuntimeResult ULiberaGlobals::Send(const FLiberaGlobalId& id, const ELiberaSpatialValueKind* kind, TConstArrayView<double> values)
{
    const auto store = Store();
    if (!store) return ELiberaRuntimeResult::NotReady;
    const auto native = LiberaGlobalsDetail::NativeId(id);
    const auto width = static_cast<std::size_t>(values.Num());
    return Say(id, ToLiberaResult(kind ? store->fireSpatialSignal(native, static_cast<liberafx::SpatialValueKind>(*kind), values.GetData(), width)
                                       : store->fireSignal(native, values.GetData(), width)), TEXT("global Input Signal"));
}

ELiberaRuntimeResult ULiberaGlobals::Read(const FLiberaGlobalId& id, const ELiberaSpatialValueKind* kind, int32 width, TArray<double>& values)
{
    values.Reset();
    const auto store = Store();
    if (!store) return ELiberaRuntimeResult::NotReady;
    const auto native = LiberaGlobalsDetail::NativeId(id);
    double lanes[16]{};
    auto count = std::uint8_t{};
    auto result = ToLiberaResult(kind ? store->spatialProperty(native, static_cast<liberafx::SpatialValueKind>(*kind), lanes, count)
                                      : store->property(native, lanes, count));
    if (result == ELiberaRuntimeResult::Ok && width != 0 && width != count) result = ELiberaRuntimeResult::InvalidValueType;
    if (result == ELiberaRuntimeResult::Ok) values.Append(lanes, count);
    return Say(id, result, TEXT("global Input Property"));
}

ELiberaRuntimeResult ULiberaGlobals::SetPropertyFloat(FLiberaGlobalId Id, double Value) { return Set(Id, nullptr, {Value}); }
ELiberaRuntimeResult ULiberaGlobals::SetPropertyBool(FLiberaGlobalId Id, bool Value) { return Set(Id, nullptr, {Value ? 1.0 : 0.0}); }
ELiberaRuntimeResult ULiberaGlobals::SetPropertyColor(FLiberaGlobalId Id, FLinearColor Color)
{
    return Set(Id, nullptr, {double(Color.R), double(Color.G), double(Color.B), double(Color.A)});
}
ELiberaRuntimeResult ULiberaGlobals::SetPropertyLocation(FLiberaGlobalId Id, FVector Location)
{
    const auto kind = ELiberaSpatialValueKind::Position;
    return Set(Id, &kind, {Location.X, Location.Y, Location.Z});
}
ELiberaRuntimeResult ULiberaGlobals::SetPropertyTransform(FLiberaGlobalId Id, const FTransform& Transform)
{
    const auto kind = ELiberaSpatialValueKind::Transform;
    return Set(Id, &kind, LiberaGlobalsDetail::Numbers(Transform));
}
ELiberaRuntimeResult ULiberaGlobals::SetPropertySpatial(FLiberaGlobalId Id, ELiberaSpatialValueKind Kind, const TArray<double>& Values)
{
    return Set(Id, &Kind, Values);
}
ELiberaRuntimeResult ULiberaGlobals::SetPropertyValues(FLiberaGlobalId Id, const TArray<double>& Values) { return Set(Id, nullptr, Values); }

ELiberaRuntimeResult ULiberaGlobals::GetPropertyFloat(FLiberaGlobalId Id, double& Value)
{
    auto values = TArray<double>{};
    const auto result = Read(Id, nullptr, 1, values);
    Value = values.IsEmpty() ? 0 : values[0];
    return result;
}
ELiberaRuntimeResult ULiberaGlobals::GetPropertyBool(FLiberaGlobalId Id, bool& Value)
{
    auto number = 0.0;
    const auto result = GetPropertyFloat(Id, number);
    Value = number != 0;
    return result;
}
ELiberaRuntimeResult ULiberaGlobals::GetPropertyColor(FLiberaGlobalId Id, FLinearColor& Color)
{
    auto values = TArray<double>{};
    const auto result = Read(Id, nullptr, 4, values);
    Color = values.IsEmpty() ? FLinearColor::Transparent : FLinearColor(float(values[0]), float(values[1]), float(values[2]), float(values[3]));
    return result;
}
ELiberaRuntimeResult ULiberaGlobals::GetPropertyLocation(FLiberaGlobalId Id, FVector& Location)
{
    const auto kind = ELiberaSpatialValueKind::Position;
    auto values = TArray<double>{};
    const auto result = Read(Id, &kind, 3, values);
    Location = values.IsEmpty() ? FVector::ZeroVector : FVector(values[0], values[1], values[2]);
    return result;
}
ELiberaRuntimeResult ULiberaGlobals::GetPropertyTransform(FLiberaGlobalId Id, FTransform& Transform)
{
    const auto kind = ELiberaSpatialValueKind::Transform;
    auto values = TArray<double>{};
    Transform = FTransform::Identity;
    const auto result = Read(Id, &kind, 16, values);
    if (result != ELiberaRuntimeResult::Ok) return result;
    auto matrix = FMatrix::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[column][row] = values[row * 4 + column];
    Transform = FTransform(matrix);
    return result;
}
ELiberaRuntimeResult ULiberaGlobals::GetPropertyValues(FLiberaGlobalId Id, TArray<double>& Values) { return Read(Id, nullptr, 0, Values); }

ELiberaRuntimeResult ULiberaGlobals::ClearProperty(FLiberaGlobalId Id)
{
    const auto store = Store();
    if (!store) return ELiberaRuntimeResult::NotReady;
    return Say(Id, ToLiberaResult(store->clearProperty(LiberaGlobalsDetail::NativeId(Id))), TEXT("global Input Property"));
}

ELiberaRuntimeResult ULiberaGlobals::SendSignal(FLiberaGlobalId Id) { return Send(Id, nullptr, {}); }
ELiberaRuntimeResult ULiberaGlobals::SendSignalFloat(FLiberaGlobalId Id, double Value) { return Send(Id, nullptr, {Value}); }
ELiberaRuntimeResult ULiberaGlobals::SendSignalColor(FLiberaGlobalId Id, FLinearColor Color)
{
    return Send(Id, nullptr, {double(Color.R), double(Color.G), double(Color.B), double(Color.A)});
}
ELiberaRuntimeResult ULiberaGlobals::SendSignalLocation(FLiberaGlobalId Id, FVector Location)
{
    const auto kind = ELiberaSpatialValueKind::Position;
    return Send(Id, &kind, {Location.X, Location.Y, Location.Z});
}
ELiberaRuntimeResult ULiberaGlobals::SendSignalTransform(FLiberaGlobalId Id, const FTransform& Transform)
{
    const auto kind = ELiberaSpatialValueKind::Transform;
    return Send(Id, &kind, LiberaGlobalsDetail::Numbers(Transform));
}
ELiberaRuntimeResult ULiberaGlobals::SendSignalSpatial(FLiberaGlobalId Id, ELiberaSpatialValueKind Kind, const TArray<double>& Values)
{
    return Send(Id, &Kind, Values);
}
ELiberaRuntimeResult ULiberaGlobals::SendSignalValues(FLiberaGlobalId Id, const TArray<double>& Values) { return Send(Id, nullptr, Values); }

// ---- Signals from the effects: game thread ----

ELiberaRuntimeResult ULiberaGlobals::BindSignal(FLiberaGlobalId Id, const FLiberaSignalHandler& Handler)
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    if (!Id.IsValid() || !Handler.IsBound()) return ELiberaRuntimeResult::InvalidArgument;
    const auto store = Store();
    if (!store) return ELiberaRuntimeResult::NotReady;
    auto entry = liberafx::GlobalEntry{};
    const auto known = store->describe(LiberaGlobalsDetail::NativeId(Id), entry) == liberafx::Result::Ok;
    // Without the project's list an effect that starts later may bring it.
    if (known ? entry.kind != liberafx::GlobalKind::OutputSignal : bHasList)
        return Say(Id, ELiberaRuntimeResult::NodeNotFound, TEXT("global Output Signal"));
    Bindings.RemoveAll([](const auto& item) { return !item.Handler.IsBound(); }); // of objects that are gone
    if (!Bindings.ContainsByPredicate([&](const auto& item) { return item.Id == Id && item.Handler == Handler; })) Bindings.Add({Id, Handler});
    return ELiberaRuntimeResult::Ok;
}

ELiberaRuntimeResult ULiberaGlobals::UnbindSignal(FLiberaGlobalId Id, const FLiberaSignalHandler& Handler)
{
    LIBERA_GAME_THREAD_OR(ELiberaRuntimeResult::Busy);
    return Bindings.RemoveAll([&](const auto& item) { return item.Id == Id && item.Handler == Handler; })
        ? ELiberaRuntimeResult::Ok : ELiberaRuntimeResult::NodeNotFound;
}

void ULiberaGlobals::DeliverGlobals()
{
    if (Delivering || !HasStore()) return; // in a handler: the delivery around it goes on with the rest
    const auto store = Store();
    auto signal = liberafx::GlobalSignalEvent{};
    // One at a time: those that wait keep their Output Properties.
    while (store && !bEnded && store->nextSignal(signal))
    {
        TGuardValue<const liberafx::GlobalSignalEvent*> guard(Delivering, &signal);
        auto event = FLiberaGameIoEvent{};
        event.Kind = ELiberaGameIoEventKind::OutputSignal;
        event.GlobalId = FLiberaGlobalId(LiberaGlobalsDetail::EngineId(signal.id));
        if (auto entry = liberafx::GlobalEntry{}; store->describe(signal.id, entry) == liberafx::Result::Ok)
            event.Name = UTF8_TO_TCHAR(entry.name.c_str());
        event.NameId = FLiberaName::IdOf(*event.Name);
        event.bIsColor = signal.type == 4;
        event.Values.Append(signal.values, signal.width);
        event.EffectId = static_cast<int64>(signal.effect);
        event.InstanceNumber = static_cast<int64>(signal.instance);
        if (const auto* sender = Senders.Find(signal.sender))
            if (const auto* component = sender->Get()) event.Effect = component->PublicEffect();
        const auto basis = Axes == FIntVector::ZeroValue ? liberafx::CoordinateBasis::unreal()
                                                         : liberafx::CoordinateBasis{{Axes.X, Axes.Y, Axes.Z}, UnitsPerMetre};
        double position[3]{};
        if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Position, true, signal.position, 3, position) == liberafx::Result::Ok)
            event.Position = FVector(position[0], position[1], position[2]);
        event.Globals = this;
        event.Properties = signal.properties;
        event.Delivery = ++LastDelivery;
        // What a handler binds or unbinds counts from the next event.
        auto handlers = TArray<FLiberaSignalHandler, TInlineAllocator<4>>{};
        for (const auto& item : Bindings)
            if (item.Id == event.GlobalId) handlers.Add(item.Handler);
        for (const auto& handler : handlers)
            if (!bEnded) handler.ExecuteIfBound(event);
        if (!bEnded) OnSignal.Broadcast(event);
    }
}

ELiberaRuntimeResult ULiberaGlobals::GetEventProperty(const FLiberaGameIoEvent& event, const FString& name, TArray<double>& values) const
{
    values.Reset();
    if (!Delivering || event.Delivery != LastDelivery || !Made) return ELiberaRuntimeResult::NotReady;
    double lanes[16]{};
    auto width = std::uint8_t{};
    const auto result = Made->signalProperty(*Delivering, FTCHARToUTF8(*name).Get(), lanes, width);
    if (result == liberafx::Result::Ok) values.Append(lanes, width);
    return ToLiberaResult(result);
}

ELiberaRuntimeResult ULiberaGlobals::GetEventPropertyInWorld(const FLiberaGameIoEvent& event, const FString& name, ELiberaSpatialValueKind kind,
    TArray<double>& world) const
{
    auto values = TArray<double>{};
    world.Reset();
    const auto read = GetEventProperty(event, name, values);
    if (read != ELiberaRuntimeResult::Ok) return read;
    const auto width = values.Num();
    if (!liberafx::validSpatialWidth(static_cast<liberafx::SpatialValueKind>(kind), static_cast<std::size_t>(width))) return ELiberaRuntimeResult::InvalidValueType;
    world.SetNumZeroed(width);
    const auto basis = liberafx::CoordinateBasis{{Axes.X, Axes.Y, Axes.Z}, UnitsPerMetre}; // an effect has sent it: there is one
    const auto result = liberafx::convertCoordinates(basis, static_cast<liberafx::SpatialValueKind>(kind), true, values.GetData(),
        static_cast<std::size_t>(width), world.GetData());
    if (result != liberafx::Result::Ok) world.Reset();
    return ToLiberaResult(result);
}

// ---- The effect's side ----

ULiberaEffectComponent* ULiberaSpawnableComponent::PublicEffect() const
{
    return const_cast<ULiberaEffectComponent*>(Cast<ULiberaEffectComponent>(PlacementSource.Get()));
}

void ULiberaSpawnableComponent::JoinGlobals()
{
    Globals = NativeHost->usesGlobalGameIo() ? ULiberaGlobals::Get(this) : nullptr;
    if (auto* globals = Globals.Get()) globals->Join(*this, *NativeHost);
}
