#include "Components/LiberaSpawnableComponent.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Actor.h"
#include "liberafx/LbSpawnableHost.h"

// #105 Engine Splines and External Points (docs/design/spline-point-sets.md). Before every step each Engine Spline
// slot the package names gets its splines: the slot's bound Spline Components, else the owning actor's, in order.
// Knots go in the owner's space (the effect places them again with the Owner Matrix), 16 floats each: position,
// arrive and leave handles as Bezier offsets (UE tangents are Hermite derivatives: / 3, arrive negated), up, roll
// 0, scale. A spline is resent only when its knots change. Core converts UE units and axes.
namespace
{
constexpr int32 FloatsPerKnot = 16;
constexpr int32 FloatsPerVertex = 18;

FTransform OwnerTransform(const ULiberaSpawnableComponent& component)
{
    const auto* owner = component.GetOwner();
    const auto* root = owner ? owner->GetRootComponent() : nullptr;
    return root ? root->GetComponentTransform() : owner ? owner->GetActorTransform() : FTransform::Identity;
}

void Put(TArray<float>& out, const FVector& value)
{
    out.Add(static_cast<float>(value.X));
    out.Add(static_cast<float>(value.Y));
    out.Add(static_cast<float>(value.Z));
}

TArray<float> SplineKnots(const USplineComponent& spline, const FTransform& owner)
{
    auto knots = TArray<float>{};
    const auto count = spline.GetNumberOfSplinePoints();
    knots.Reserve(count * FloatsPerKnot);
    for (auto point = 0; point < count; ++point)
    {
        const auto position = spline.GetLocationAtSplinePoint(point, ESplineCoordinateSpace::World);
        const auto arrive = spline.GetArriveTangentAtSplinePoint(point, ESplineCoordinateSpace::World);
        const auto leave = spline.GetLeaveTangentAtSplinePoint(point, ESplineCoordinateSpace::World);
        Put(knots, owner.InverseTransformPosition(position));
        Put(knots, owner.InverseTransformVector(-arrive / 3.0));
        Put(knots, owner.InverseTransformVector(leave / 3.0));
        Put(knots, owner.InverseTransformVectorNoScale(spline.GetUpVectorAtSplinePoint(point, ESplineCoordinateSpace::World)));
        knots.Add(0.0f);
        Put(knots, spline.GetScaleAtSplinePoint(point));
    }
    return knots;
}
}

void ULiberaSpawnableComponent::SetPointSetPoints(const FString& Slot, const TArray<FVector>& Positions, const TArray<FLinearColor>& Colors)
{
    auto* entry = PointSetPoints.FindByPredicate([&](const FLiberaPointSetPointsSlot& item) { return item.Slot == Slot; });
    if (!entry)
    {
        entry = &PointSetPoints.AddDefaulted_GetRef();
        entry->Slot = Slot;
    }
    // Owner space, like splines: position, normal +Z, tangent +X (sign 1), UV0, UV1, color.
    const auto owner = OwnerTransform(*this);
    entry->Vertices.Reset(Positions.Num() * FloatsPerVertex);
    for (auto index = 0; index < Positions.Num(); ++index)
    {
        Put(entry->Vertices, owner.InverseTransformPosition(Positions[index]));
        entry->Vertices.Append({0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f});
        const auto color = Colors.IsValidIndex(index) ? Colors[index] : FLinearColor::White;
        entry->Vertices.Append({color.R, color.G, color.B, color.A});
    }
    entry->bDirty = true;
}

liberafx::Result ULiberaSpawnableComponent::PublishPointSetCurves(liberafx::SpawnableHost& host) const
{
    const auto slots = host.pointSetCurveSlots();
    if (!slots.empty())
    {
        const auto owner = OwnerTransform(*this);
        auto ownSplines = TArray<USplineComponent*>{};
        if (const auto* actor = GetOwner()) actor->GetComponents<USplineComponent>(ownSplines);
        for (const auto& slot : slots)
        {
            const auto name = FString(UTF8_TO_TCHAR(slot.name.c_str()));
            auto splines = TArray<const USplineComponent*>{};
            if (const auto* bound = SplineSlots.FindByPredicate([&](const FLiberaPointSetSplineSlot& item) { return item.Slot == name; }))
                for (const auto& spline : bound->Splines) splines.Add(spline.Get());
            else
                for (const auto* spline : ownSplines) splines.Add(spline);
            for (uint32 index = 0; index < slot.count; ++index)
            {
                const auto* spline = index < static_cast<uint32>(splines.Num()) ? splines[index] : nullptr;
                auto knots = spline && spline->GetNumberOfSplinePoints() >= 2 ? SplineKnots(*spline, owner) : TArray<float>{};
                const auto closed = spline && spline->IsClosedLoop();
                if (closed) knots.Add(1.0f); // the closed flag is part of what was sent
                const auto key = FString::Printf(TEXT("%s#%u"), *name, index);
                if (const auto* sent = SentSplineKnots.Find(key); sent && *sent == knots) continue;
                const auto count = static_cast<uint32>((knots.Num() - (closed ? 1 : 0)) / FloatsPerKnot);
                const auto result = host.setPointSetCurve(slot.name.c_str(), index, 0, closed, count ? knots.GetData() : nullptr, count);
                if (result != liberafx::Result::Ok) return result;
                SentSplineKnots.Add(key, MoveTemp(knots));
            }
        }
    }
    for (auto& points : PointSetPoints)
    {
        if (!points.bDirty) continue;
        const auto slot = std::string(TCHAR_TO_UTF8(*points.Slot));
        const auto count = static_cast<uint32>(points.Vertices.Num() / FloatsPerVertex);
        const auto result = host.setPointSetPoints(slot.c_str(),
            count ? reinterpret_cast<const LiberaProceduralModelVertex*>(points.Vertices.GetData()) : nullptr, count);
        // A slot the package does not name is kept for the next package.
        if (result != liberafx::Result::Ok) return result;
        points.bDirty = false;
    }
    return liberafx::Result::Ok;
}
