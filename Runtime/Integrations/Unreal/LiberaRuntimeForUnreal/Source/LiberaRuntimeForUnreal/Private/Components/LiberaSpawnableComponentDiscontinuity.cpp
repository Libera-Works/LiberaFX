// #128 Owner Discontinuity (docs/design/camera-views.md "Owner discontinuity") and #94 camera views: the component
// samples Unreal (cameras, the owner's transform and attachment) and Core decides (#139, liberafx/host/LbFrameInputs.h):
// camera cuts, the Owner Matrix, and the reserved __LFX_DISCONTINUITY (1 on the frame of a report, else 0), _KIND,
// _PREVIOUS and _NEXT properties. Detected kinds: -1 re-attached, -2 teleport, -3 camera cut.
#include "LiberaSpawnableComponentPrivate.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"

void FLiberaFrameInputsDeleter::operator()(liberafx::host::FrameInputs* value) const
{
    delete value;
}

FTransform ULiberaSpawnableComponent::CurrentOwnerTransform() const
{
    // The same transform the Owner Matrix publishes.
    const auto* owner = GetOwner();
    if (!owner) return FTransform::Identity;
    const auto* root = owner->GetRootComponent();
    return root ? root->GetComponentTransform() : owner->GetActorTransform();
}

uint64 ULiberaSpawnableComponent::CurrentOwnerParentIdentity() const
{
    // The attach parent and socket: either changing is a re-attachment.
    const auto* actor = GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    const auto* parent = root ? root->GetAttachParent() : nullptr;
    if (!parent) return 0;
    const auto socket = root->GetAttachSocketName();
    return static_cast<uint64>(reinterpret_cast<UPTRINT>(parent)) ^
        (static_cast<uint64>(GetTypeHash(socket)) << 32) ^ static_cast<uint64>(socket.GetNumber());
}

void ULiberaSpawnableComponent::ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind)
{
    check(IsInGameThread());
    if (!FrameInputs) FrameInputs.Reset(new liberafx::host::FrameInputs{});
    // Negative kinds belong to the glue's own detections.
    FrameInputs->reportDiscontinuity(LiberaMatrixLanes(Previous.ToMatrixWithScale()),
        LiberaMatrixLanes(New.ToMatrixWithScale()), FMath::Max(Kind, 0));
}

void ULiberaSpawnableComponent::ReportOwnerJump(int32 Kind)
{
    check(IsInGameThread());
    if (!FrameInputs) FrameInputs.Reset(new liberafx::host::FrameInputs{});
    // From the owner last published to the owner at the next publish.
    FrameInputs->reportDiscontinuity(FMath::Max(Kind, 0));
}

liberafx::Result ULiberaSpawnableComponent::PublishFrameInputs(liberafx::SpawnableHost& host)
{
    if (!FrameInputs) FrameInputs.Reset(new liberafx::host::FrameInputs{});
    auto& inputs = *FrameInputs;
    // A new host starts without history: its first frame only primes the detection.
    if (FrameInputsHostGeneration != HostGeneration)
    {
        inputs.reset();
        FrameInputsHostGeneration = HostGeneration;
    }
    inputs.settings.cameraCutDistance = CameraCutDistance;
    inputs.settings.teleportDistance = TeleportDistance;
    inputs.settings.detectReattach = bDetectReattach;
    inputs.settings.cameraCutDiscontinuity = bDetectCameraCut;
    inputs.beginFrame();
    auto views = std::vector<std::string>{};
    if (const auto result = liberafx::host::FrameInputs::cameraViews(host, views); result != liberafx::Result::Ok)
        return result;
    inputs.setCamera(liberafx::host::kLbGameView, LiberaCameraSample(SampleLiberaGameView(*this)));
    for (const auto& name : views)
    {
        if (name == liberafx::host::kLbGameView) continue;
        const auto view = FString(UTF8_TO_TCHAR(name.c_str()));
        auto sample = FLiberaCameraViewSample{};
        if (view == TEXT("Menu") && IsValid(MenuCamera.Get())) sample = SampleLiberaCameraComponent(MenuCamera.Get());
        else if (const auto* named = CameraViews.Find(view)) sample = SampleLiberaCameraComponent(named->Get());
        inputs.setCamera(name, LiberaCameraSample(sample));
    }
    // Owner Matrix: the owning actor's transform (#92). It is the only way an effect follows its actor; nothing
    // applies the actor transform implicitly. Core writes it only when the package reads it.
    if (GetOwner()) inputs.setOwner(LiberaMatrixLanes(CurrentOwnerTransform().ToMatrixWithScale()), CurrentOwnerParentIdentity());
    return inputs.publish(host);
}
