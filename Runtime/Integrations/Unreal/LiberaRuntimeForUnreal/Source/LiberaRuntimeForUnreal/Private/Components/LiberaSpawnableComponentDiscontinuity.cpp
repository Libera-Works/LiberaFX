// #128 Owner Discontinuity (docs/design/camera-views.md "Owner discontinuity"): the game reports, or the glue detects,
// that the effect's owner jumped. The package then declares four reserved Input Properties, written before every
// advance: __LFX_DISCONTINUITY (1 on the frame of a report, else 0), _KIND, _PREVIOUS and _NEXT (Matrix, effect space;
// these keep the last report). Detected kinds: -1 re-attached, -2 teleport, -3 camera cut.
#include "LiberaSpawnableComponentPrivate.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"

namespace
{
constexpr int32 DiscontinuityKindReattached = -1;
constexpr int32 DiscontinuityKindTeleport = -2;
constexpr int32 DiscontinuityKindCameraCut = -3;
}

FTransform ULiberaSpawnableComponent::CurrentOwnerTransform() const
{
    // The same transform the Owner Matrix publishes.
    const auto* owner = GetOwner();
    if (!owner) return FTransform::Identity;
    const auto* root = owner->GetRootComponent();
    return root ? root->GetComponentTransform() : owner->GetActorTransform();
}

void ULiberaSpawnableComponent::QueueOwnerDiscontinuity(const FTransform& previous, const FTransform& next, int32 kind)
{
    // Several reports before one publish: the first Previous, the latest Next and Kind.
    if (!bDiscontinuityPending) DiscontinuityPrevious = previous;
    DiscontinuityNext = next;
    DiscontinuityKind = kind;
    bDiscontinuityPending = true;
}

void ULiberaSpawnableComponent::ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind)
{
    check(IsInGameThread());
    // Negative kinds belong to the glue's own detections.
    QueueOwnerDiscontinuity(Previous, New, FMath::Max(Kind, 0));
}

void ULiberaSpawnableComponent::ReportOwnerJump(int32 Kind)
{
    check(IsInGameThread());
    const auto current = CurrentOwnerTransform();
    ReportOwnerDiscontinuity(bDiscontinuityTracked ? LastOwnerTransform : current, current, Kind);
}

void ULiberaSpawnableComponent::DetectOwnerDiscontinuity(double unitsPerMetre)
{
    const auto owner = CurrentOwnerTransform();
    const auto* actor = GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    auto* parent = root ? root->GetAttachParent() : nullptr;
    const auto socket = root ? root->GetAttachSocketName() : NAME_None;
    const auto camera = bDetectCameraCut ? SampleLiberaGameView(*this) : FLiberaCameraViewSample{};
    // The first frame of a host has nothing to compare with.
    if (bDiscontinuityTracked && DiscontinuityHostGeneration == HostGeneration)
    {
        if (bDetectReattach && (parent != LastAttachParent.Get() || socket != LastAttachSocket))
            QueueOwnerDiscontinuity(LastOwnerTransform, owner, DiscontinuityKindReattached);
        if (TeleportDistance > 0 &&
            FVector::Distance(LastOwnerTransform.GetLocation(), owner.GetLocation()) / unitsPerMetre > TeleportDistance)
            QueueOwnerDiscontinuity(LastOwnerTransform, owner, DiscontinuityKindTeleport);
        // The camera cut rule of the Game view (__LFX_CAMERA_CUT): the camera manager's cut, or a move farther than
        // CameraCutDistance in one frame.
        if (bDetectCameraCut && camera.bValid && bHasLastDiscontinuityCamera &&
            (camera.bCut || FVector::Distance(LastDiscontinuityCamera.GetLocation(), camera.Transform.GetLocation()) /
                unitsPerMetre > CameraCutDistance))
            QueueOwnerDiscontinuity(LastDiscontinuityCamera, camera.Transform, DiscontinuityKindCameraCut);
    }
    bDiscontinuityTracked = true;
    DiscontinuityHostGeneration = HostGeneration;
    LastOwnerTransform = owner;
    LastAttachParent = parent;
    LastAttachSocket = socket;
    bHasLastDiscontinuityCamera = camera.bValid;
    if (camera.bValid) LastDiscontinuityCamera = camera.Transform;
}

liberafx::Result ULiberaSpawnableComponent::PublishOwnerDiscontinuity(liberafx::SpawnableHost& host)
{
    static const std::string happened = "__LFX_DISCONTINUITY";
    static const std::string kind = happened + "_KIND";
    static const std::string previous = happened + "_PREVIOUS";
    static const std::string next = happened + "_NEXT";
    auto declaresHappened = false, declaresKind = false, declaresPrevious = false, declaresNext = false;
    for (const auto& port : host.package().gameIoPorts)
    {
        if (port.kind != static_cast<uint8>(liberafx::NamedIoKind::InputProperty)) continue;
        declaresHappened = declaresHappened || port.name == happened;
        declaresKind = declaresKind || port.name == kind;
        declaresPrevious = declaresPrevious || port.name == previous;
        declaresNext = declaresNext || port.name == next;
    }
    // Only effects with an Owner Discontinuity node declare them; others pay nothing.
    if (!declaresHappened && !declaresKind && !declaresPrevious && !declaresNext) return liberafx::Result::Ok;
    const auto unitsPerMetre = host.coordinateBasis().unitsPerMetre > 0 ? host.coordinateBasis().unitsPerMetre : 1.0;
    DetectOwnerDiscontinuity(unitsPerMetre);
    const auto pending = bDiscontinuityPending;
    bDiscontinuityPending = false;
    auto result = liberafx::Result::Ok;
    if (declaresHappened)
    {
        const auto value = pending ? 1.0 : 0.0;
        result = host.setGameProperty(happened.c_str(), &value, 1);
        if (result != liberafx::Result::Ok) return result;
    }
    // Without a report the values stay those of the last one.
    if (!pending) return liberafx::Result::Ok;
    if (declaresKind)
    {
        const auto value = static_cast<double>(DiscontinuityKind);
        result = host.setGameProperty(kind.c_str(), &value, 1);
        if (result != liberafx::Result::Ok) return result;
    }
    const auto publishMatrix = [&host](const std::string& name, const FTransform& transform)
    {
        auto lanes = std::array<double, 16>{};
        const auto converted = LiberaEffectMatrixLanes(host, transform.ToMatrixWithScale(), lanes);
        return converted != liberafx::Result::Ok ? converted : host.setGameProperty(name.c_str(), lanes.data(), lanes.size());
    };
    if (declaresPrevious && (result = publishMatrix(previous, DiscontinuityPrevious)) != liberafx::Result::Ok) return result;
    if (declaresNext && (result = publishMatrix(next, DiscontinuityNext)) != liberafx::Result::Ok) return result;
    return liberafx::Result::Ok;
}
