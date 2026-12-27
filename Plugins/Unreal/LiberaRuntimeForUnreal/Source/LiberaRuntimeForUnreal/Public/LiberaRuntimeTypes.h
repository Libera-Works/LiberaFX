#pragma once

#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.generated.h"

class ULiberaEffectComponent;
class ULiberaGlobals;
class ULiberaSpawnableComponent;

UENUM(BlueprintType)
enum class ELiberaRuntimeResult : uint8
{
    Ok,
    InvalidArgument,
    InvalidBinary,
    UnsupportedBinary,
    InsufficientWork,
    Busy,
    QueueRejected,
    NotReady,
    NodeNotFound,
    DivideByZero,
    NonFinite,
    InvalidValueType,
    UnknownCustomNode,
    InvalidHandle,
    InstructionBudgetExceeded,
    CounterOverflow = 17,
    ArithmeticOverflow = 18
};

/** #162 how Core converts a Game I/O value from Unreal space (cm, Z up) into effect space (metres, Y up). */
UENUM(BlueprintType)
enum class ELiberaSpatialValueKind : uint8
{
    /** A point: axes turned, centimetres to metres. */
    Position = 0,
    /** A displacement or velocity: axes turned, centimetres to metres. */
    Vector = 1,
    /** A unit direction: axes turned, not scaled. */
    Direction = 2,
    /** A 4x4 transform (16 values, row-major, translation in the last column): axes turned, translation in metres. */
    Transform = 5,
    /** A rotation (a quaternion's X, Y, Z, W): axes and handedness turned. */
    Rotation = 7,
    /** 1 to 4 distances: centimetres to metres. */
    Length = 8
};

UENUM(BlueprintType)
enum class ELiberaValueType : uint8
{
    None = 0,
    Float = 1,
    Int32 = 2,
    Vector2 = 3,
    Vector3 = 4,
    Vector4 = 5,
    Color = 6,
    Enum = 7,
    Matrix3x3 = 8,
    Matrix3x4 = 9,
    Matrix4x4 = 10,
    Unknown = 255
};

UENUM(BlueprintType)
enum class ELiberaParameterInput : uint8
{
    A,
    B,
    C,
    D
};

UENUM(BlueprintType)
enum class ELiberaSpawnableHostEventKind : uint8
{
    None = 0,
    Spawn = 1,
    Stop = 2,
    Destroy = 3,
    Signal = 4,
    ForceTerminated = 5
};

/** #290 what an effect does now; the same names and numbers in every engine (docs/design/game-api.md §2.2). Paused is not
    a state: a paused effect is Playing or Ending. */
UENUM(BlueprintType)
enum class ELiberaEffectState : uint8
{
    /** Never played, or stopped. */
    Idle = 0,
    /** Play was called; something it needs is not there yet (LastError names it). It starts by itself. */
    Loading = 1,
    Playing = 2,
    /** Emits nothing more; what is alive finishes. */
    Ending = 3,
    /** Ended by itself; its last values and statistics can still be read. */
    Finished = 4,
    /** Ended by an error; LastError says why. */
    Failed = 5
};

UENUM(BlueprintType)
enum class ELiberaGameIoEventKind : uint8
{
    InputProperty,
    InputSignal,
    OutputProperty,
    OutputSignal,
    OwnerMatrix
};

USTRUCT(BlueprintType)
struct FLiberaSpawnableHostEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaSpawnableHostEventKind Kind = ELiberaSpawnableHostEventKind::None;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FGuid ContainerId;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 InstanceId = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    double TimeSeconds = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 Seed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FGuid SignalNodeId;

    // Spawn: the parent template's instance that spawned this one (0 = the effect root).
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 ParentInstanceId = 0;
};

/** #290: which global input or output of the project it is. The generated LiberaGlobals.generated.h has them by name; in the
    editor a property or a Blueprint pin of this type is a list to choose from. meta = (LiberaGlobalKind = "InputProperty"),
    "InputSignal" or "OutputSignal" on the property offers that kind alone. */
USTRUCT(BlueprintType)
struct FLiberaGlobalId
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Globals")
    FGuid Id;

    FLiberaGlobalId() = default;
    explicit FLiberaGlobalId(const FGuid& id) : Id(id) {}
    bool IsValid() const { return Id.IsValid(); }
    friend bool operator==(const FLiberaGlobalId& left, const FLiberaGlobalId& right) { return left.Id == right.Id; }
    friend uint32 GetTypeHash(const FLiberaGlobalId& value) { return GetTypeHash(value.Id); }
};

/** #352 what happened to an effect, or to one instance in it. Ignore a type that you do not know: there may be more later. */
UENUM(BlueprintType)
enum class ELiberaStateSignalType : uint8
{
    /** It is over. This comes once, and nothing with its Effect Id comes after it. */
    Gone,
    /** The game or the budget hides the whole effect. */
    Hidden,
    Shown,
    /** Its own time stands still: Set Paused, or frozen by a game tag. Not when the whole game is paused. */
    Paused,
    Resumed
};

/** #290 why a play is over, with the words of the State Signal; the same numbers in every engine. */
UENUM(BlueprintType)
enum class ELiberaFinishReason : uint8
{
    /** By itself, also after Finish or a Stop with a Signal. */
    Ended = 0,
    /** By Stop, or by Restart, which stops it first. */
    Stopped = 1,
    /** It could not play, or not go on; Last Error says why. */
    Failed = 2
};

/** #290 what happens to the component when its effect is over. */
UENUM(BlueprintType)
enum class ELiberaWhenFinished : uint8
{
    Nothing = 0,
    /** Hidden in Game, with what is attached to it. The next Play shows it again. */
    Hide = 1,
    /** The component is destroyed. A Libera Effect actor, as a package dragged into the level makes it, goes with it. */
    Destroy = 2
};

/** #352 why an effect or an instance is gone. There may be more later. */
UENUM(BlueprintType)
enum class ELiberaGoneReason : uint8
{
    /** It is not a Gone. */
    None,
    /** It ended by itself, also after Finish. */
    Ended,
    /** Stop, Restart, or another package. */
    Stopped,
    /** Its component, actor or level is gone. */
    OwnerGone,
    /** An error; Last Error of the effect says why. */
    Failed,
    /** Only an instance: quality, distance or the budget switched it off. */
    SwitchedOff
};

USTRUCT(BlueprintType)
struct FLiberaGameIoEvent
{
    GENERATED_BODY()

    /** The effect that sent it. Empty for a global Signal whose effect is gone or plays again since. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<ULiberaEffectComponent> Effect;

    /** #352 one Play of an effect: never used again while the game runs, also when the same component plays again. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 EffectId = 0;

    /** #352 the instance of a Spawnable Group that sent an Output Signal, counted over all groups of the effect. 0: the effect
        itself. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 InstanceNumber = 0;

    /** Which global Signal it is; not valid for an effect's own events. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FLiberaGlobalId GlobalId;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FGuid ContainerId;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 InstanceId = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int32 PortIndex = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FString Name;

    // #593, C++: the number of Name; compare it with FLiberaName::GetId() in place of the text.
    uint64 NameId = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaGameIoEventKind Kind = ELiberaGameIoEventKind::InputProperty;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bIsColor = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TArray<double> Values;

    /** #290: where an Output Signal was sent, in world coordinates: its Position pin, else the instance of the Spawnable
        Group it came from, else the effect's place. Zero for a property. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FVector Position = FVector::ZeroVector;

    // What ULiberaGameIoEventLibrary reads the Output Properties with: the effect or, for a global Signal, the store, their
    // number in Core, and the delivery.
    UPROPERTY()
    TWeakObjectPtr<ULiberaSpawnableComponent> Source;
    UPROPERTY()
    TWeakObjectPtr<ULiberaGlobals> Globals;
    UPROPERTY()
    int64 Properties = 0;
    UPROPERTY()
    int64 Delivery = 0;
};

/** #290 one Game I/O port of an effect's package. */
USTRUCT(BlueprintType)
struct FLiberaGameIoPort
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FString Name;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaGameIoEventKind Kind = ELiberaGameIoEventKind::InputProperty;

    /** How many numbers its value has: 1, 2, 3, 4 or 16; 0 for a Signal without a value. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int32 Width = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bIsColor = false;

    /** One number that is 0 or 1. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bIsBool = false;

    /** #424 what the package starts an Input Property with. Empty: not an Input Property that a component can give a value of
        its own (Set Initial Property Values). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TArray<double> InitialValues;
};

/** #424 what a component gives an Input Property of its effect to start with. */
USTRUCT(BlueprintType)
struct FLiberaInitialProperty
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    FString Name;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    TArray<double> Values;
};

/** #128 one counter of an effect (drops, truncations, skips) and the limit that caused it. */
USTRUCT(BlueprintType)
struct FLiberaStatisticsCounter
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    FString Id;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Value = 0;

    /** "drop", "truncation" or "skip". */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    FString Kind;

    /** The limit id in Limits.json, and its class: temporary limit, feature not available yet or real constraint. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    FString Limit;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    FString LimitClass;
};

/** #153 the prepared playback pools of one world (docs/site/engine-integration.md#prepared-playback). Bytes are
    Core's estimate and leave out the packages the hosts share. */
USTRUCT(BlueprintType)
struct FLiberaPreparedPoolStatistics
{
    GENERATED_BODY()

    /** Package/option pools and the hosts they hold (playing + idle). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int32 Pools = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Hosts = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Active = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Idle = 0;

    /** Growth steps taken, and acquires refused at the pool maximum or the memory budget. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Growths = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Exhausted = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 ReservedBytes = 0;

    /** The profile's preparedPoolMemoryMiB in bytes; 0 = no budget. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 MemoryBudgetBytes = 0;

    /** Hosts freed by TrimPreparedPools and the automatic shrinking (preparedPoolIdleTrimSeconds). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Trimmed = 0;

    /** The most hosts prepared, and in use, at once (summed over pools): a guide to the starting capacity. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 PeakHosts = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 PeakActive = 0;
};

/** #376: a Spawnable Group that left new instances out, and the limit it reached. */
USTRUCT(BlueprintType)
struct FLiberaGroupLimit
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance") FGuid Id;
    /** The group's name with its owners ("Rocket / Burst"), or its id when the package has no name for it. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance") FString Name;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance") int64 Rejected = 0;
    /** Live instances, or bytes when bMemory is set. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance") int64 Limit = 0;
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance") bool bMemory = false;
};

/** #128 limits and costs of one playing effect (docs/site/limits-and-costs.md). */
USTRUCT(BlueprintType)
struct FLiberaEffectStatistics
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 AdvanceCount = 0;

    /** Core CPU time of the last advance, the slowest and the average, in milliseconds. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    double CpuMsLast = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    double CpuMsMax = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    double CpuMsAverage = 0;

    /** #251: what the shared effect world orders this effect by over the game's threads: the compiled cost weight from
        the package (first frames, 0 = none) and the measured advance time inside the world (smoothed, ms; 0 until measured). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 ScheduleWeight = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    double ScheduleMs = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int32 Systems = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 CpuParticles = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 CpuCapacity = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 CpuBytes = 0;

    /** GPU particle slots (the live GPU count is not read back: limit gpu-particle-counts). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 GpuCapacity = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 GpuBytes = 0;

    /** Sprite and model instances and CPU-side render bytes submitted in the last frame. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 Instances = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int64 RenderBytes = 0;

    /** #285: renderers that are not drawn and why: a sprite or model material without "Used with Instanced Static
        Meshes" (the editor sets it; a cooked game or play in editor cannot). One message per material, naming it and the fix. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    TArray<FString> NotDrawn;

    /** #493: materials whose shaders the editor still compiles. What the effect draws with them is not seen until they are
        ready; the game does not wait for them. Always empty in a cooked game. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    TArray<FString> CompilingMaterials;

    /** #300: renderers whose material is this effect's own, so their draws do not merge with the same effect's other
        instances, and why (an engine material parameter animated by the graph). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    TArray<FString> Unmerged;

    /** #302: the project renderers this effect names and nobody registered. Their draws are left out. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    TArray<FString> MissingRenderers;

    /** #300: material instances LIBERA FX shares, over every effect in the process: one per template, not per effect. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    int32 SharedMaterials = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    TArray<FLiberaStatisticsCounter> Counters;
    /** #376: the Spawnable Groups that left new instances out (empty while everything fits). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Performance")
    TArray<FLiberaGroupLimit> GroupLimits;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiberaSpawnableHostEvent,
    const FLiberaSpawnableHostEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiberaGameIoEvent,
    const FLiberaGameIoEvent&, Event);
DECLARE_DYNAMIC_DELEGATE_OneParam(FLiberaSignalHandler, const FLiberaGameIoEvent&, Event);
// #352: which Play of an effect; the instance of it, 0 for the effect with everything in it; what happened; why it is gone.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FOnLiberaStateSignal, int64, EffectId, int64, InstanceNumber, ELiberaStateSignalType, Type,
    ELiberaGoneReason, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiberaFinished, ELiberaFinishReason, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnLiberaError,
    ELiberaRuntimeResult, Result, const FString&, Message);
// A hint to poll the experimental LFSA16 batch/loss slots; not event delivery.
