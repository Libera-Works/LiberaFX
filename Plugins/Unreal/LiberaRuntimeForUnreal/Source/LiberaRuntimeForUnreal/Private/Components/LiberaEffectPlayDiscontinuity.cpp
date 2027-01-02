// #128 Owner Discontinuity (docs/design/camera-views.md "Owner discontinuity") and #94 camera views: the component
// samples Unreal (cameras, the owner's transform and attachment) and Core decides (#139, liberafx/engine/Host/LbFrameInputs.h):
// camera cuts, the Owner Matrix, and the reserved __LFX_DISCONTINUITY (1 on the frame of a report, else 0), _KIND,
// _PREVIOUS and _NEXT properties. Detected kinds: -1 re-attached, -2 teleport, -3 camera cut.
#include "Transport/LiberaSharedEffectWorld.h"
#include "LiberaEffectPlayPrivate.h"
#include "Render/LiberaSceneLight.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"

const USceneComponent* FLiberaEffectPlay::OwnerPlacement() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // #209: a Libera Effect placed in the actor's hierarchy (the root, or attached to a component, socket or bone), or with an
    // absolute location of its own (SpawnEffectAtLocation), is the owner; an unplaced one (created at runtime and never attached) leaves the owner to the actor's root, as before.
    const auto* owner = GetOwner();
    if (!owner) return nullptr;
    const auto* root = owner->GetRootComponent();
    if (const auto* source = &Effect(); source->GetOwner() == owner &&
        (source == root || source->GetAttachParent() || source->IsUsingAbsoluteLocation()))
        return source;
    return root;
}

FTransform FLiberaEffectPlay::CurrentOwnerTransform() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // The same transform the Owner Matrix publishes.
    const auto* owner = GetOwner();
    if (!owner) return FTransform::Identity;
    const auto* placement = OwnerPlacement();
    return placement ? placement->GetComponentTransform() : owner->GetActorTransform();
}

uint64 FLiberaEffectPlay::CurrentOwnerParentIdentity() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // All that it hangs on, with the sockets: a parent that gets another parent takes the effect along (#647). With a placed Libera Effect
    // (#209) both its own attachment and the actor root's count.
    const auto* actor = GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    auto result = uint64{};
    const auto follow = [&](const USceneComponent* component)
    {
        for (; component && component->GetAttachParent(); component = component->GetAttachParent())
        {
            const auto socket = component->GetAttachSocketName();
            result = (result ^ static_cast<uint64>(reinterpret_cast<UPTRINT>(component->GetAttachParent())) ^
                (static_cast<uint64>(GetTypeHash(socket)) << 32) ^ static_cast<uint64>(socket.GetNumber())) * 1099511628211ull;
        }
    };
    const auto* placement = OwnerPlacement();
    follow(placement);
    if (placement != root) follow(root);
    return result;
}

void FLiberaEffectPlay::ReportOwnerDiscontinuity(const FTransform& Previous, const FTransform& New, int32 Kind)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!FrameInputs) FrameInputs.Reset(new liberafx::host::FrameInputs{});
    // Negative kinds belong to the glue's own detections.
    FrameInputs->reportDiscontinuity(LiberaMatrixLanes(Previous.ToMatrixWithScale()),
        LiberaMatrixLanes(New.ToMatrixWithScale()), FMath::Max(Kind, 0));
}

void FLiberaEffectPlay::ReportOwnerJump(int32 Kind)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    check(IsInGameThread());
    if (!FrameInputs) FrameInputs.Reset(new liberafx::host::FrameInputs{});
    // From the owner last published to the owner at the next publish.
    FrameInputs->reportDiscontinuity(FMath::Max(Kind, 0));
}

bool FLiberaEffectPlay::WasPutElsewhere() const { return FrameInputs && FrameInputs->putElsewhere(); }

liberafx::Result FLiberaEffectPlay::PublishFrameInputs(liberafx::SpawnableHost& host)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!FrameInputs) FrameInputs.Reset(new liberafx::host::FrameInputs{});
    auto& inputs = *FrameInputs;
    // A new host starts without history: its first frame only primes the detection.
    if (FrameInputsHostGeneration != HostGeneration)
    {
        inputs.reset();
        FrameInputsHostGeneration = HostGeneration;
        PackageViews.Reset();
        for (const auto& name : host.frameInputPorts().views) PackageViews.Add(FName(UTF8_TO_TCHAR(name.c_str())));
    }
    inputs.settings.cameraCutDistance = Effect().CameraCutDistance;
    inputs.settings.teleportDistance = Effect().TeleportDistance;
    inputs.settings.detectReattach = Effect().bDetectReattach;
    inputs.settings.cameraCutDiscontinuity = Effect().bDetectCameraCut;
    inputs.beginFrame();
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Camera);
        const auto& ports = host.frameInputPorts(); // #394: most effects read no camera
        if (ports.camerasResult != liberafx::Result::Ok) return ports.camerasResult;
        if (liberafx::host::FrameInputs::needsGameCamera(host))
            inputs.setCamera(liberafx::host::kLbGameViewId, ToCoreCameraSample(SampleLiberaGameView(*this)));
        for (auto index = std::size_t{}; index < ports.viewIds.size(); ++index)
        {
            if (ports.viewIds[index] == liberafx::host::kLbGameViewId) continue;
            auto sample = FLiberaCameraViewSample{};
            if (const auto* named = CameraViews.Find(PackageViews[static_cast<int32>(index)])) sample = SampleLiberaCameraComponent(named->Get());
            inputs.setCamera(ports.viewIds[index], ToCoreCameraSample(sample));
        }
    }
    if (liberafx::host::FrameInputs::needsLight(host)) inputs.setLight(LiberaReadSceneLight(*this)); // #529
    // Owner Matrix: the owning actor's transform (#92). It is the only way an effect follows its actor; nothing
    // applies the actor transform implicitly. Core writes it only when the package reads it.
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Owner);
        if (GetOwner()) inputs.setOwner(LiberaMatrixLanes(CurrentOwnerTransform().ToMatrixWithScale()), CurrentOwnerParentIdentity());
    }
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_Advance_Publish);
    return inputs.publish(host);
}
