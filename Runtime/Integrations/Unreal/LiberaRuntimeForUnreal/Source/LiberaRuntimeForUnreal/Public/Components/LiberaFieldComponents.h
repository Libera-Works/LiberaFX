#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "LiberaFieldComponents.generated.h"

// World Field glue for Unreal (world-layers.md §8). Libera effects in this world
// see a Field Source as a tagged shape (Collect External Shapes); a Field Receiver
// reads the published Fields (Primitive Field) and pushes its rigid body.

UENUM(BlueprintType)
enum class ELiberaFieldSourceShape : uint8
{
    Sphere,
    Capsule,
    Box,
};

UENUM(BlueprintType)
enum class ELiberaFieldMatch : uint8
{
    AnyTag,
    AllTags,
    NoneOfTheTags,
};

UENUM(BlueprintType)
enum class ELiberaFieldCombine : uint8
{
    Add,
    Strongest,
    Weakest,
};

// Published Fields read at a location, in Unreal units and axes.
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaFieldSample
{
    GENERATED_BODY()

    // 1 at a Field's core, 0 at its reach (the strongest one when combining by Add).
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    float Influence = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    bool bInside = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    float Distance = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    int32 Count = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    FVector Direction = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    FVector Nearest = FVector::ZeroVector;

    // Acceleration (cm/s²) the Fields push with.
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    FVector Force = FVector::ZeroVector;
};

// Registers this component's shape with Libera every frame (W7a). Effects collect
// it with Collect External Shapes by its tags (for example a hand pushing plasma).
UCLASS(ClassGroup = (Libera), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Field Source"))
class LIBERARUNTIMEFORUNREAL_API ULiberaFieldSourceComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    ULiberaFieldSourceComponent();

    // Libera tags (hierarchical, such as Libera.Hand.Left).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    TArray<FString> Tags;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    ELiberaFieldSourceShape Shape = ELiberaFieldSourceShape::Sphere;

    // Sphere and capsule radius (cm, scaled by the component).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field", meta = (ClampMin = "0"))
    float Radius = 50;

    // Capsule half height including the caps, along the component's Z (cm), like a capsule collision.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field", meta = (ClampMin = "0"))
    float HalfHeight = 100;

    // Box half size (cm, scaled by the component).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    FVector BoxExtent = FVector(50);

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction) override;
    virtual void OnUnregister() override;

private:
    FVector LastLocation = FVector::ZeroVector;
    bool bHasLastLocation = false;
    bool bRegistered = false;
};

// Reads the published Fields matching its tags at the owner's location (W7b) and,
// when the owner's root simulates physics, pushes it by Force × Force Scale.
UCLASS(ClassGroup = (Libera), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Field Receiver"))
class LIBERARUNTIMEFORUNREAL_API ULiberaFieldReceiverComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    ULiberaFieldReceiverComponent();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    TArray<FString> Tags;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    ELiberaFieldMatch Match = ELiberaFieldMatch::AnyTag;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    ELiberaFieldCombine Combine = ELiberaFieldCombine::Add;

    // 0 only reads the Field (see Last Sample) without pushing.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    float ForceScale = 1;

    // What the last tick read at the owner's location.
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Field")
    FLiberaFieldSample LastSample;

    // Reads the published Fields at any location (what the last Libera frame published).
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Field")
    FLiberaFieldSample QueryAt(const FVector &Location) const;

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction) override;

    // Tests: the physics events of the world's last Libera frame, as (position, strength) and
    // (direction, 1 for an impulse) pairs.
    static int32 ReadPhysicsEventsForTest(UWorld *World, TArray<FVector4> &PositionStrength, TArray<FVector4> &DirectionImpulse);
};
