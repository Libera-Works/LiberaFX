#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/LiberaSharedNameList.h"
#include "Components/SceneComponent.h"
#include "Engine/EngineTypes.h"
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

class ULiberaEffectComponent;

// Registers this component's shape with Libera every frame (W7a). Effects collect
// it with Collect External Shapes by its tags (for example a hand pushing plasma).
// Actor Field (#100, docs/design/actor-field.md): one shape per listed bone, a strength
// multiplier, four Channels effects read, and effects that ignore it.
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

    // Off: effects no longer see this source (its shapes are removed until it is on again).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    bool bEnabled = true;

    // Multiplies the Strength of every Collect External Shapes that reads this source (0 still answers Distance and Channels).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    float Strength = 1;

    // Four values effects read as the Channels output of the World Field node (from the nearest shape).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    FVector4 Channels = FVector4(0, 0, 0, 0);

    // Bones or sockets of the component this source is attached to (for example a Skeletal Mesh); one shape
    // each, posed every frame. Empty: one shape at this component.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field")
    TArray<FName> Bones;

    // Effects that do not see this source (for example the player's own aura). References, as the Details panel offers no component of the level
    // for a plain pointer.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Field",
        meta = (UseComponentPicker, AllowAnyActor, AllowedClasses = "/Script/LiberaRuntimeForUnreal.LiberaEffectComponent"))
    TArray<FComponentReference> IgnoredEffects;

    // Adds an effect to Ignored Effects, or takes it out, while the game runs.
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Field")
    void SetEffectIgnored(ULiberaEffectComponent* Effect, bool bIgnored = true);

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction) override;
    virtual void OnUnregister() override;

private:
    ULiberaEffectComponent* FindIgnored(const FComponentReference& reference) const;
    void RemoveShapes(int32 keep);
    FLiberaSharedNameList TagNames;
    // Entry i's last location (for its velocity); its shape id is derived from this component and i.
    TArray<FVector> LastLocations;
    TArray<bool> HasLastLocation;
    int32 RegisteredCount = 0;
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

private:
    mutable FLiberaSharedNameList TagNames;
};
