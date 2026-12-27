#pragma once

#include "CoreMinimal.h"
#include "Components/LiberaSharedNameList.h"
#include "Components/SceneComponent.h"
#include "LiberaPointSourceComponent.generated.h"

// Shared Point Sets for Unreal (docs/design/shared-point-sets.md §8). A Libera Point Source publishes points (and
// per-point attributes) under a shared name; every Libera effect in the world whose External Points reads that name
// (From = Shared name) gets the points of all its publishers. Several actors may publish under one name: one effect
// then lights the candles of every chandelier. The component follows moves every frame and leaves the name when it is
// unregistered (destroyed, removed from its actor, level unloaded). Loading follows Unreal's asset lifecycle: the
// points exist while the actor that carries the component exists.

// One per-point attribute a publisher sends (Float..Float4 on the shared name; unused lanes are ignored).
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaPointAttribute
{
    GENERATED_BODY()

    // The attribute's name on the shared name (Alive is reserved). Normal, Velocity, Rotation and Radius are converted
    // from Unreal's axes and centimetres; any other name arrives as sent.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    FString Name;

    // One value a point, in the order of the points; missing values are 0.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    TArray<FVector4> Values;
};

// What effects read of a shared name at the last Libera frame (the shared name's health).
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaSharedPointStats
{
    GENERATED_BODY()

    // Publishers whose attributes match the name's schema, and their points.
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Points")
    int64 Publishers = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Points")
    int64 Points = 0;

    // Publishers kept out because their attribute names differ from the name's schema.
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Points")
    int64 RejectedPublishers = 0;

    // Points past a reader's slot limit.
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Points")
    int64 DroppedPoints = 0;

    // Attributes readers asked for that the name's schema lacks (they read 0).
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Points")
    int64 MissingAttributes = 0;

    // Effects that read the name at the last Libera frame.
    UPROPERTY(BlueprintReadOnly, Category = "Libera FX|Points")
    int64 Readers = 0;
};

UCLASS(ClassGroup = (Libera), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Point Source"))
class LIBERARUNTIMEFORUNREAL_API ULiberaPointSourceComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    ULiberaPointSourceComponent();

    // The shared name, rooted at the asset that owns the points (for example SM_Chandelier/Candles). Several
    // components may publish under one name; each is its own publisher.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    FString SharedName;

    // Off: effects no longer see this source's points (they fade with Alive 0 until it is on again).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    bool bEnabled = true;

    // Sockets or bones of the component this source is attached to (for example the candle sockets of a chandelier
    // mesh); one point each, at the socket. A missing one keeps its place in the list with Alive 0 (and is warned about
    // once), so the points after it keep their numbers.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    TArray<FName> Sockets;

    // Points relative to this component (cm, moved, turned and scaled with it).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points", meta = (MakeEditWidget = true))
    TArray<FVector> LocalPoints;

    // Also one point at every component attached to this one (place a Scene Component per candle).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    bool bIncludeChildComponents = false;

    // Points in world space set from Blueprint (Set World Points), after the sockets, local points and children.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    TArray<FVector> WorldPoints;

    // Per-point attributes, in the order of the points (sockets, local points, children, world points). Every
    // publisher of a name sends the same attribute names; the project's registry fixes them.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera FX|Points")
    TArray<FLiberaPointAttribute> Attributes;

    // Replaces the world-space points (Blueprint-driven sources such as a construction script).
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Points")
    void SetWorldPoints(const TArray<FVector> &Points);

    // Replaces one attribute's values (adds it when missing). LIBERA FX converts Normal, Velocity, Rotation (a
    // quaternion X, Y, Z, W) and Radius from Unreal's axes and centimetres; any other name arrives as sent.
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Points")
    void SetPointAttribute(const FString &Name, const TArray<FVector4> &Values);

    // Publishes now instead of at this component's next tick. False outside a game world or when Libera refuses the
    // points (an invalid name, too many points or attributes).
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Points")
    bool Publish();

    // Leaves the shared name now (the points fade with Alive 0); the next tick publishes again while enabled.
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Points")
    void Unpublish();

    // The points this source publishes, in world space and its order; a missing socket's place is at this component.
    UFUNCTION(BlueprintPure, Category = "Libera FX|Points")
    TArray<FVector> GetPublishedPoints() const;

    // The shared name's publishers, points and readers at the last Libera frame of the world.
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Points", meta = (WorldContext = "WorldContextObject"))
    static bool GetSharedPointStats(const UObject *WorldContextObject, const FString &Name, FLiberaSharedPointStats &Stats);

    // Shared names effects of the world read at its last Libera frame that nothing publishes (dangling reads, #203).
    UFUNCTION(BlueprintCallable, Category = "Libera FX|Points", meta = (WorldContext = "WorldContextObject"))
    static TArray<FString> GetUnpublishedSharedPointNames(const UObject *WorldContextObject);

    // The id this component publishes under (stable while it exists).
    uint64 PublisherId() const;

    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction) override;

protected:
    virtual void OnUnregister() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    bool bPublished = false;
    liberafx::NameId PublishedName; // a shared name (#593)
    FLiberaSharedNameList NameNumber, AttributeNames;
    TSet<FName> WarnedSockets;
};
