#include "Components/LiberaEffectComponent.h"
#include "Components/LiberaEffectPlay.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Actor.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

// #105 Engine Splines and External Points (docs/design/spline-point-sets.md). Before every step each Engine Spline
// slot the package names gets its splines: the slot's bound Spline Components, else the owning actor's, in order.
// Knots go in the owner's space (the effect places them again with the Owner Matrix), 16 floats each: position,
// arrive and leave handles as Bezier offsets (UE tangents are Hermite derivatives: / 3, arrive negated), up, roll
// 0, scale. A spline is resent only when its knots change. Core converts UE units and axes.
namespace
{
constexpr int32 SplineFloatsPerKnot = 16;
constexpr int32 PointFloatsPerVertex = 18;

FTransform SplineOwnerTransform(const FLiberaEffectPlay& component)
{
    const auto* owner = component.GetOwner();
    const auto* placement = component.OwnerPlacement();
    return placement ? placement->GetComponentTransform() : owner ? owner->GetActorTransform() : FTransform::Identity;
}

void PutSplineVector(TArray<float>& out, const FVector& value)
{
    out.Add(static_cast<float>(value.X));
    out.Add(static_cast<float>(value.Y));
    out.Add(static_cast<float>(value.Z));
}

TArray<float> ReadSplineKnots(const USplineComponent& spline, const FTransform& owner)
{
    auto knots = TArray<float>{};
    const auto count = spline.GetNumberOfSplinePoints();
    knots.Reserve(count * SplineFloatsPerKnot);
    for (auto point = 0; point < count; ++point)
    {
        const auto position = spline.GetLocationAtSplinePoint(point, ESplineCoordinateSpace::World);
        const auto arrive = spline.GetArriveTangentAtSplinePoint(point, ESplineCoordinateSpace::World);
        const auto leave = spline.GetLeaveTangentAtSplinePoint(point, ESplineCoordinateSpace::World);
        PutSplineVector(knots, owner.InverseTransformPosition(position));
        PutSplineVector(knots, owner.InverseTransformVector(-arrive / 3.0));
        PutSplineVector(knots, owner.InverseTransformVector(leave / 3.0));
        PutSplineVector(knots, owner.InverseTransformVectorNoScale(spline.GetUpVectorAtSplinePoint(point, ESplineCoordinateSpace::World)));
        knots.Add(0.0f);
        PutSplineVector(knots, spline.GetScaleAtSplinePoint(point));
    }
    return knots;
}
}

void FLiberaEffectPlay::SetPointSetPoints(const FString& Slot, const TArray<FVector>& Positions, const TArray<FLinearColor>& Colors)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto* entry = PointSetPoints.FindByPredicate([&](const FLiberaPointSetPointsSlot& item) { return item.Slot == Slot; });
    if (!entry)
    {
        entry = &PointSetPoints.AddDefaulted_GetRef();
        entry->Slot = Slot;
        entry->CoreSlot = liberafx::sharedName(TCHAR_TO_UTF8(*Slot));
    }
    // Owner space, like splines: position, normal +Z, tangent +X (sign 1), UV0, UV1, color.
    const auto owner = SplineOwnerTransform(*this);
    entry->Vertices.Reset(Positions.Num() * PointFloatsPerVertex);
    for (auto index = 0; index < Positions.Num(); ++index)
    {
        PutSplineVector(entry->Vertices, owner.InverseTransformPosition(Positions[index]));
        entry->Vertices.Append({0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f});
        const auto color = Colors.IsValidIndex(index) ? Colors[index] : FLinearColor::White;
        entry->Vertices.Append({color.R, color.G, color.B, color.A});
    }
    entry->bDirty = true;
}

liberafx::Result FLiberaEffectPlay::PublishPointSetCurves(liberafx::SpawnableHost& host) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    const auto& slots = host.pointSetCurveSlots();
    if (!slots.empty())
    {
        const auto owner = SplineOwnerTransform(*this);
        auto ownSplines = TArray<USplineComponent*>{};
        if (const auto* actor = GetOwner()) actor->GetComponents<USplineComponent>(ownSplines);
        for (const auto& slot : slots)
        {
            auto* sent = SentSplineKnots.FindByPredicate([&](const FLiberaSentSplines& item) { return item.CoreSlot == slot.id; });
            if (!sent)
            {
                sent = &SentSplineKnots.AddDefaulted_GetRef();
                sent->CoreSlot = slot.id;
                sent->Slot = UTF8_TO_TCHAR(slot.name.c_str());
            }
            if (sent->Knots.Num() < static_cast<int32>(slot.count)) sent->Knots.SetNum(slot.count);
            auto splines = TArray<const USplineComponent*>{};
            if (const auto* bound = Effect().SplineSlots.FindByPredicate([&](const FLiberaPointSetSplineSlot& item) { return item.Slot == sent->Slot; }))
                for (const auto& spline : bound->Splines) splines.Add(spline.Get());
            else
                for (const auto* spline : ownSplines) splines.Add(spline);
            for (uint32 index = 0; index < slot.count; ++index)
            {
                const auto* spline = index < static_cast<uint32>(splines.Num()) ? splines[index] : nullptr;
                auto knots = spline && spline->GetNumberOfSplinePoints() >= 2 ? ReadSplineKnots(*spline, owner) : TArray<float>{};
                const auto closed = spline && spline->IsClosedLoop();
                if (closed) knots.Add(1.0f); // the closed flag is part of what was sent
                if (sent->Knots[index].IsSet() && sent->Knots[index].GetValue() == knots) continue;
                const auto count = static_cast<uint32>((knots.Num() - (closed ? 1 : 0)) / SplineFloatsPerKnot);
                const auto result = host.setPointSetCurve(slot.id, index, 0, closed, count ? knots.GetData() : nullptr, count);
                if (result != liberafx::Result::Ok) return result;
                sent->Knots[index] = MoveTemp(knots);
            }
        }
    }
    for (auto& points : PointSetPoints)
    {
        if (!points.bDirty) continue;
        const auto count = static_cast<uint32>(points.Vertices.Num() / PointFloatsPerVertex);
        const auto result = host.setPointSetPoints(points.CoreSlot,
            count ? reinterpret_cast<const LiberaProceduralModelVertex*>(points.Vertices.GetData()) : nullptr, count);
        // A slot the package does not name is kept for the next package.
        if (result != liberafx::Result::Ok) return result;
        points.bDirty = false;
    }
    return liberafx::Result::Ok;
}
