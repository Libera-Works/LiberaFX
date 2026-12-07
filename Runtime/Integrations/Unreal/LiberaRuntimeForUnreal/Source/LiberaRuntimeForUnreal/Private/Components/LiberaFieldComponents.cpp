#include "Components/LiberaFieldComponents.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSharedEffectWorld.h"

ULiberaFieldSourceComponent::ULiberaFieldSourceComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void ULiberaFieldSourceComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto *world = GetWorld();
    if (!world || !world->IsGameWorld()) return;
    const auto transform = GetComponentTransform();
    const auto location = transform.GetLocation();
    const auto scale = transform.GetScale3D().GetAbs();
    auto velocity = FVector::ZeroVector;
    if (bHasLastLocation && DeltaTime > 0) velocity = (location - LastLocation) / DeltaTime;
    LastLocation = location;
    bHasLastLocation = true;

    auto shape = liberafx::ExternalFieldShape{};
    const FVector axes[3] = {transform.GetUnitAxis(EAxis::X), transform.GetUnitAxis(EAxis::Y), transform.GetUnitAxis(EAxis::Z)};
    for (auto k = 0; k < 3; ++k)
    {
        shape.center[k] = location[k];
        shape.velocity[k] = velocity[k];
        for (auto axis = 0; axis < 3; ++axis) shape.axes[axis][k] = axes[axis][k];
    }
    const auto radius = Radius * FMath::Max(scale.X, scale.Y);
    switch (Shape)
    {
    case ELiberaFieldSourceShape::Capsule:
        shape.type = 1;
        shape.extent[0] = radius;
        shape.extent[2] = FMath::Max(0.0, HalfHeight * scale.Z - radius);
        break;
    case ELiberaFieldSourceShape::Box:
        shape.type = 2;
        for (auto k = 0; k < 3; ++k) shape.extent[k] = FMath::Abs(BoxExtent[k]) * scale[k];
        break;
    default:
        shape.type = 0;
        shape.extent[0] = Radius * scale.GetMax();
        break;
    }
    bRegistered = LiberaSharedEffects::SetExternalShape(world, GetUniqueID(), Tags, shape);
}

void ULiberaFieldSourceComponent::OnUnregister()
{
    if (bRegistered)
        if (auto *world = GetWorld()) LiberaSharedEffects::RemoveExternalShape(world, GetUniqueID());
    bRegistered = false;
    bHasLastLocation = false;
    Super::OnUnregister();
}

ULiberaFieldReceiverComponent::ULiberaFieldReceiverComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

FLiberaFieldSample ULiberaFieldReceiverComponent::QueryAt(const FVector &Location) const
{
    auto sample = FLiberaFieldSample{};
    auto result = liberafx::FieldQueryResult{};
    if (!LiberaSharedEffects::QueryFields(GetWorld(), Tags, static_cast<uint8>(Match), static_cast<uint8>(Combine), Location, result))
        return sample;
    sample.Influence = static_cast<float>(result.influence);
    sample.bInside = result.inside != 0;
    sample.Distance = static_cast<float>(result.distance);
    sample.Count = static_cast<int32>(result.count);
    sample.Direction = FVector(result.direction[0], result.direction[1], result.direction[2]);
    sample.Nearest = FVector(result.nearest[0], result.nearest[1], result.nearest[2]);
    sample.Force = FVector(result.force[0], result.force[1], result.force[2]);
    return sample;
}

void ULiberaFieldReceiverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    const auto *owner = GetOwner();
    if (!owner) return;
    LastSample = QueryAt(owner->GetActorLocation());
    auto *body = Cast<UPrimitiveComponent>(owner->GetRootComponent());
    if (ForceScale != 0 && body && body->IsSimulatingPhysics() && !LastSample.Force.IsNearlyZero())
        body->AddForce(LastSample.Force * ForceScale, NAME_None, true);
}

int32 ULiberaFieldReceiverComponent::ReadPhysicsEventsForTest(UWorld *World, TArray<FVector4> &PositionStrength,
                                                              TArray<FVector4> &DirectionImpulse)
{
    TArray<liberafx::FieldPhysicsEvent> events;
    LiberaSharedEffects::LastPhysicsEvents(World, events);
    PositionStrength.Reset();
    DirectionImpulse.Reset();
    for (const auto &event : events)
    {
        PositionStrength.Add(FVector4(event.position[0], event.position[1], event.position[2], event.strength));
        DirectionImpulse.Add(FVector4(event.direction[0], event.direction[1], event.direction[2], event.impulse ? 1.0 : 0.0));
    }
    return events.Num();
}
