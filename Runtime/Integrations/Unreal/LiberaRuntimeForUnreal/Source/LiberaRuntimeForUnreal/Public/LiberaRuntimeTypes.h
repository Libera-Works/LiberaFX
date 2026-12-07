#pragma once

#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.generated.h"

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

USTRUCT(BlueprintType)
struct FLiberaGameIoEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FGuid ContainerId;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int64 InstanceId = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    int32 PortIndex = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    FString PortName;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaGameIoEventKind Kind = ELiberaGameIoEventKind::InputProperty;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bIsColor = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TArray<double> Values;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnLiberaEvaluationCompleted,
    ELiberaRuntimeResult, Result, double, TimeSeconds);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiberaSpawnableHostEvent,
    const FLiberaSpawnableHostEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiberaGameIoEvent,
    const FLiberaGameIoEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnLiberaSpawnableRuntimeError,
    ELiberaRuntimeResult, Result);
// A hint to poll the experimental LFSA16 batch/loss slots; not event delivery.
