#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "HAL/CriticalSection.h"
#include "LiberaRuntimeTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include <memory>

#include "LiberaGlobalGameIo.generated.h"

class ULiberaSpawnableComponent;
namespace liberafx {
class GlobalGameIo;
class SpawnableHost;
struct GlobalSignalEvent;
}

/** Project Settings > Plugins > Libera Global Game I/O. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Libera Global Game I/O"))
class LIBERARUNTIMEFORUNREAL_API ULiberaGlobalGameIoSettings final : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** The editor's project.lfxsettings: the names, types and initial values of the project's globals. A relative path is
        relative to the project directory. A packaged game needs the file too: put it in a folder below Content that is in
        "Additional Non-Asset Directories to Package". Empty: each effect brings its own globals with it. */
    UPROPERTY(Config, EditAnywhere, Category = "Global Game I/O")
    FFilePath ListFile;
};

/** #290 (docs/design/game-api.md §9.2): the values and Signals that a running game shares with every effect in it, one for each
    running game: it stays over a level change, and each Play In Editor client has its own. Every call but the ones for handlers
    works from any thread, also while effects advance: they take what was set when their next frame begins. The generated
    LiberaGlobals.generated.h has a function for each input. */
UCLASS(meta = (DisplayName = "Libera Globals"))
class LIBERARUNTIMEFORUNREAL_API ULiberaGlobals final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    /** The one of the game that this object is in; null in the editor and in its previews. */
    static ULiberaGlobals* Get(const UObject* WorldContext);

    // ---- Properties. A value holds for every effect, also for those that start later, until it is set again. NodeNotFound: the
    // project has no such Input Property. InvalidValueType: it has another type. ----

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Float", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertyFloat(FLiberaGlobalId Id, double Value);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Bool", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertyBool(FLiberaGlobalId Id, bool Value);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Color", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertyColor(FLiberaGlobalId Id, FLinearColor Color);
    /** A place in Unreal's world (cm, Z up). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Location", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertyLocation(FLiberaGlobalId Id, FVector Location);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Transform", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertyTransform(FLiberaGlobalId Id, const FTransform& Transform);
    /** 3 numbers in Unreal's world for Position, Vector and Direction, 16 (row-major) for Transform. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Spatial", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertySpatial(FLiberaGlobalId Id, ELiberaSpatialValueKind Kind, const TArray<double>& Values);
    /** 1, 2, 3, 4 or 16 numbers as the effects have them. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Set Global Property Values", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult SetPropertyValues(FLiberaGlobalId Id, const TArray<double>& Values);

    /** The value that holds: the last one set, or the initial one. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Get Global Property Float", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult GetPropertyFloat(FLiberaGlobalId Id, double& Value);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Get Global Property Bool", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult GetPropertyBool(FLiberaGlobalId Id, bool& Value);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Get Global Property Color", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult GetPropertyColor(FLiberaGlobalId Id, FLinearColor& Color);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Get Global Property Location", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult GetPropertyLocation(FLiberaGlobalId Id, FVector& Location);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Get Global Property Transform", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult GetPropertyTransform(FLiberaGlobalId Id, FTransform& Transform);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Get Global Property Values", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult GetPropertyValues(FLiberaGlobalId Id, TArray<double>& Values);

    /** Back to the project's initial value. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Clear Global Property", LiberaGlobalKind = "InputProperty"))
    ELiberaRuntimeResult ClearProperty(FLiberaGlobalId Id);

    // ---- Signals to every effect that listens, once, in the order of the calls. An effect that starts later does not hear it. ----

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignal(FLiberaGlobalId Id);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal Float", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignalFloat(FLiberaGlobalId Id, double Value);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal Color", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignalColor(FLiberaGlobalId Id, FLinearColor Color);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal Location", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignalLocation(FLiberaGlobalId Id, FVector Location);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal Transform", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignalTransform(FLiberaGlobalId Id, const FTransform& Transform);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal Spatial", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignalSpatial(FLiberaGlobalId Id, ELiberaSpatialValueKind Kind, const TArray<double>& Values);
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Send Global Signal Values", LiberaGlobalKind = "InputSignal"))
    ELiberaRuntimeResult SendSignalValues(FLiberaGlobalId Id, const TArray<double>& Values);

    // ---- Signals from the effects. Game thread. ----

    /** Every global Signal an effect sends, once in each frame of the effects, after each of them has had its own events.
        Get Property ... (Event) reads the Output Properties of the effect that sent it, also when that effect is gone. */
    UPROPERTY(BlueprintAssignable, Category = "Libera Runtime|Globals")
    FOnLiberaGameIoEvent OnSignal;

    /** Calls the handler for each global Signal with this id, before On Signal. Binding the same handler twice is Ok and binds it
        once. NodeNotFound: the project's list has no such Output Signal. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Bind Global Signal", LiberaGlobalKind = "OutputSignal"))
    ELiberaRuntimeResult BindSignal(FLiberaGlobalId Id, const FLiberaSignalHandler& Handler);
    /** Ends a binding from the next event on. NodeNotFound: this handler is not bound to the id. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Globals", meta = (DisplayName = "Unbind Global Signal", LiberaGlobalKind = "OutputSignal"))
    ELiberaRuntimeResult UnbindSignal(FLiberaGlobalId Id, const FLiberaSignalHandler& Handler);

    /** The project's list in place of the settings' file: the text of a project.lfxsettings. For a game that brings it another
        way, and for tests. Values that were set stay. InvalidArgument: it is not a valid list; nothing changes. */
    ELiberaRuntimeResult SetList(const FString& Json);

    virtual void Deinitialize() override;

    // ---- For the plugin ----

    bool HasStore() const; // false until the first use or the first effect with a global
    void Join(ULiberaSpawnableComponent& component, liberafx::SpawnableHost& host); // before its first advance
    void Leave(ULiberaSpawnableComponent& component);
    void Deliver(); // what effects sent, to the handlers
    ELiberaRuntimeResult GetEventProperty(const FLiberaGameIoEvent& event, const FString& name, TArray<double>& values) const;
    ELiberaRuntimeResult GetEventPropertyInWorld(const FLiberaGameIoEvent& event, const FString& name, ELiberaSpatialValueKind kind,
        TArray<double>& world) const;

private:
    ELiberaRuntimeResult Set(const FLiberaGlobalId& id, const ELiberaSpatialValueKind* kind, TConstArrayView<double> values);
    ELiberaRuntimeResult Send(const FLiberaGlobalId& id, const ELiberaSpatialValueKind* kind, TConstArrayView<double> values);
    ELiberaRuntimeResult Read(const FLiberaGlobalId& id, const ELiberaSpatialValueKind* kind, int32 width, TArray<double>& values);
    ELiberaRuntimeResult Say(const FLiberaGlobalId& id, ELiberaRuntimeResult result, const TCHAR* what);
    std::shared_ptr<liberafx::GlobalGameIo> Store(); // the first use makes it; null after the game has ended
    void AdoptBasis(const liberafx::SpawnableHost& host, liberafx::GlobalGameIo& store);

    struct FBinding
    {
        FLiberaGlobalId Id;
        FLiberaSignalHandler Handler;
    };
    TArray<FBinding> Bindings;
    mutable FCriticalSection Lock; // of what follows, up to the empty line
    std::shared_ptr<liberafx::GlobalGameIo> Made;
    bool bHasList = false;
    bool bEnded = false;
    TSet<FGuid> Told; // the ids that a log line was written about

    TMap<uint64, TWeakObjectPtr<ULiberaSpawnableComponent>> Senders;
    uint64 LastSender = 0;
    FIntVector Axes = FIntVector::ZeroValue; // of the first effect with a global (#162); zero until there is one
    double UnitsPerMetre = 0;
    bool bMixedBasisWarned = false;
    uint64 TypeMismatches = 0;
    const liberafx::GlobalSignalEvent* Delivering = nullptr; // the Signal that is with its handlers
    int64 LastDelivery = 0;
};
