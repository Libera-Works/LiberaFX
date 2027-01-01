#include "Components/LiberaFieldComponents.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSharedEffectWorld.h"

ULiberaFieldSourceComponent::ULiberaFieldSourceComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

namespace
{
// Entry i of a source: a stable id from the component and i (actor-field.md §3).
uint64 ShapeId(const UObject &source, int32 entry)
{
    return (static_cast<uint64>(source.GetUniqueID()) << 20) + static_cast<uint64>(entry);
}
} // namespace

void ULiberaFieldSourceComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    auto *world = GetWorld();
    if (!world || !world->IsGameWorld()) return;
    if (!bEnabled)
    {
        RemoveShapes(0);
        return;
    }
    // Effects this source ignores, resolved to their current native instance every frame (a replayed effect is new).
    TArray<const liberafx::SpawnableHost *> ignored;
    for (const auto &reference : IgnoredEffects)
    {
        const auto *effect = FindIgnored(reference);
        const auto *host = effect ? effect->GetNativeHostForFields() : nullptr;
        if (host && ignored.Num() < static_cast<int32>(liberafx::kLbMaxIgnoredEffects)) ignored.AddUnique(host);
    }
    const auto entries = FMath::Max(1, Bones.Num());
    LastLocations.SetNum(entries);
    HasLastLocation.SetNum(entries);
    auto *parent = GetAttachParent();
    for (auto entry = 0; entry < entries; ++entry)
    {
        auto transform = GetComponentTransform();
        if (Bones.Num() > 0)
        {
            // A missing bone or socket registers nothing and removes its earlier shape.
            if (!parent || !parent->DoesSocketExist(Bones[entry]))
            {
                LiberaSharedEffects::RemoveExternalShape(world, ShapeId(*this, entry));
                HasLastLocation[entry] = false;
                continue;
            }
            transform = parent->GetSocketTransform(Bones[entry]);
        }
        const auto location = transform.GetLocation();
        const auto scale = transform.GetScale3D().GetAbs();
        auto velocity = FVector::ZeroVector;
        if (HasLastLocation[entry] && DeltaTime > 0) velocity = (location - LastLocations[entry]) / DeltaTime;
        LastLocations[entry] = location;
        HasLastLocation[entry] = true;

        auto shape = liberafx::ExternalFieldShape{};
        // The third axis is the up axis (Z) for every shape: Push Around turns around it.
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
        shape.strength = Strength;
        for (auto k = 0; k < 4; ++k) shape.channels[k] = Channels[k];
        shape.ignoredEffects = ignored.GetData();
        shape.ignoredEffectCount = static_cast<std::size_t>(ignored.Num());
        LiberaSharedEffects::SetExternalShape(world, ShapeId(*this, entry), TagNames.ReadTags(Tags), shape);
    }
    RemoveShapes(entries);
    RegisteredCount = entries;
}

ULiberaEffectComponent *ULiberaFieldSourceComponent::FindIgnored(const FComponentReference &reference) const
{
    // The engine looks in the own actor when the other one is gone, where a component of the same name may be.
    if (!reference.OtherActor.IsExplicitlyNull() && !reference.OtherActor.IsValid()) return nullptr;
    return Cast<ULiberaEffectComponent>(reference.GetComponent(GetOwner()));
}

void ULiberaFieldSourceComponent::SetEffectIgnored(ULiberaEffectComponent *Effect, bool bIgnored)
{
    if (!Effect) return;
    IgnoredEffects.RemoveAll([&](const FComponentReference &reference) { return FindIgnored(reference) == Effect; });
    if (bIgnored) IgnoredEffects.AddDefaulted_GetRef().OverrideComponent = Effect;
}

void ULiberaFieldSourceComponent::RemoveShapes(int32 keep)
{
    if (auto *world = GetWorld())
        for (auto entry = keep; entry < RegisteredCount; ++entry) LiberaSharedEffects::RemoveExternalShape(world, ShapeId(*this, entry));
    RegisteredCount = FMath::Min(RegisteredCount, keep);
    LastLocations.SetNum(FMath::Min(LastLocations.Num(), keep));
    HasLastLocation.SetNum(FMath::Min(HasLastLocation.Num(), keep));
}

void ULiberaFieldSourceComponent::OnUnregister()
{
    RemoveShapes(0);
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
    if (!LiberaSharedEffects::QueryFields(GetWorld(), TagNames.ReadTags(Tags), static_cast<uint8>(Match), static_cast<uint8>(Combine), Location, result))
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
    auto *body = Cast<UPrimitiveComponent>(owner->GetRootComponent());
    if (body && !body->IsSimulatingPhysics()) body = nullptr;
    LastSample = QueryAt(body ? body->GetCenterOfMass() : owner->GetActorLocation()); // where the force reaches it (#647)
    if (ForceScale != 0 && body && !LastSample.Force.IsNearlyZero())
        body->AddForce(LastSample.Force * ForceScale, NAME_None, true);
}
