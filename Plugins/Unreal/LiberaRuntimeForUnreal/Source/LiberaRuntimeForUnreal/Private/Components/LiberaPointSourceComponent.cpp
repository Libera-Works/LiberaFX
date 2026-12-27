#include "Components/LiberaPointSourceComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "LiberaSharedEffectWorld.h"

ULiberaPointSourceComponent::ULiberaPointSourceComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

uint64 ULiberaPointSourceComponent::PublisherId() const
{
    // "LP" in the top bytes keeps point publishers apart from other ids an engine might pass.
    return (static_cast<uint64>(0x4c50) << 48) | static_cast<uint64>(GetUniqueID());
}

void ULiberaPointSourceComponent::SetWorldPoints(const TArray<FVector> &Points)
{
    WorldPoints = Points;
}

void ULiberaPointSourceComponent::SetPointAttribute(const FString &Name, const TArray<FVector4> &Values)
{
    for (auto &attribute : Attributes)
        if (attribute.Name == Name)
        {
            attribute.Values = Values;
            return;
        }
    Attributes.Add({Name, Values});
}

TArray<FVector> ULiberaPointSourceComponent::GetPublishedPoints() const
{
    TArray<FVector> points;
    const auto *parent = GetAttachParent();
    for (const auto &socket : Sockets)
        points.Add(parent && parent->DoesSocketExist(socket) ? parent->GetSocketLocation(socket) : GetComponentLocation());
    const auto &transform = GetComponentTransform();
    for (const auto &local : LocalPoints) points.Add(transform.TransformPosition(local));
    if (bIncludeChildComponents)
        for (const USceneComponent *child : GetAttachChildren())
            if (child) points.Add(child->GetComponentLocation());
    points.Append(WorldPoints);
    return points;
}

bool ULiberaPointSourceComponent::Publish()
{
    auto *world = GetWorld();
    if (!world || !LiberaSharedEffects::IsSharedWorld(world)) return false;
    if (!bEnabled || SharedName.IsEmpty())
    {
        Unpublish();
        return false;
    }
    const auto name = NameNumber.ReadOne(SharedName);
    if (bPublished && PublishedName != name) Unpublish(); // a renamed source leaves its old name
    const auto points = GetPublishedPoints();
    // #374: a socket that is missing keeps its place in the list with Alive 0, so the points after it do not move up.
    const auto *parent = GetAttachParent();
    TSet<int32> missing;
    for (auto index = 0; index < Sockets.Num(); ++index)
    {
        if (parent && parent->DoesSocketExist(Sockets[index])) continue;
        missing.Add(index);
        auto known = false;
        WarnedSockets.Add(Sockets[index], &known);
        if (!known)
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: socket or bone '%s' (Sockets[%d]) was not found on %s. Its point keeps its place with Alive 0."),
                   *GetPathName(), *Sockets[index].ToString(), index, parent ? *parent->GetPathName() : TEXT("anything: the source is not attached"));
    }
    TArray<uint64> ids;
    ids.SetNumUninitialized(points.Num());
    for (auto index = 0; index < points.Num(); ++index) ids[index] = static_cast<uint64>(index);
    constexpr auto aliveName = liberafx::NameId(liberafx::shared_points::kLbSharedAliveAttribute);
    const auto given = AttributeNames.Read(Attributes.Num(), [&](int32 index) -> const FString & { return Attributes[index].Name; });
    TArray<liberafx::NameId, TInlineAllocator<16>> names(given.data, static_cast<int32>(given.count));
    TArray<float> values;
    if (names.Contains(aliveName)) return false; // reserved
    if (!missing.IsEmpty()) names.Add(aliveName);
    values.SetNumZeroed(points.Num() * names.Num() * 4);
    auto column = 0;
    for (const auto &attribute : Attributes)
    {
        if (attribute.Name.IsEmpty()) continue;
        for (auto index = 0; index < points.Num() && index < attribute.Values.Num(); ++index)
            for (auto lane = 0; lane < 4; ++lane)
                values[(index * names.Num() + column) * 4 + lane] = static_cast<float>(attribute.Values[index][lane]);
        ++column;
    }
    if (!missing.IsEmpty())
        for (auto index = 0; index < points.Num(); ++index)
            values[(index * names.Num() + column) * 4] = missing.Contains(index) ? 0.0f : 1.0f;
    const auto ok = LiberaSharedEffects::SetSharedPoints(world, PublisherId(), name, points, ids,
                                                         {names.GetData(), static_cast<std::size_t>(names.Num())}, values);
    bPublished = ok && points.Num() > 0;
    PublishedName = name;
    return ok;
}

void ULiberaPointSourceComponent::Unpublish()
{
    if (!bPublished) return;
    bPublished = false;
    LiberaSharedEffects::RemoveSharedPointPublisher(GetWorld(), PublisherId());
}

bool ULiberaPointSourceComponent::GetSharedPointStats(const UObject *WorldContextObject, const FString &Name,
                                                      FLiberaSharedPointStats &Stats)
{
    Stats = {};
    auto *world = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
    auto native = liberafx::shared_points::NameStats{};
    if (!LiberaSharedEffects::SharedPointStats(world, Name, native)) return false;
    Stats.Publishers = static_cast<int64>(native.publishers);
    Stats.Points = static_cast<int64>(native.points);
    Stats.RejectedPublishers = static_cast<int64>(native.rejectedPublishers);
    Stats.DroppedPoints = static_cast<int64>(native.droppedPoints);
    Stats.MissingAttributes = static_cast<int64>(native.missingAttributes);
    Stats.Readers = static_cast<int64>(native.readers);
    return true;
}

TArray<FString> ULiberaPointSourceComponent::GetUnpublishedSharedPointNames(const UObject *WorldContextObject)
{
    TArray<FString> names;
    auto *world = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
    LiberaSharedEffects::DanglingSharedReads(world, names);
    return names;
}

void ULiberaPointSourceComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    // Every frame: the points follow the actor, and a shared world that started over (the editor preview's
    // restart) gets them again.
    (void)Publish();
}

void ULiberaPointSourceComponent::OnUnregister()
{
    Unpublish();
    Super::OnUnregister();
}

void ULiberaPointSourceComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Unpublish();
    Super::EndPlay(EndPlayReason);
}
