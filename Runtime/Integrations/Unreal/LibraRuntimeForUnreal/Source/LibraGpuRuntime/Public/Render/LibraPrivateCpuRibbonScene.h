#pragma once

#include "CoreMinimal.h"
#include <atomic>
#include <memory>

class UMaterialInterface;
class UWorld;
class FLibraPrivateCpuRibbonApprovalEpoch;
class FLibraPrivateCpuRibbonScene;

// GT-only. Control block/deleter lives beside retirement, not in an approving
// module which could unload while submitted frames still retain the epoch.
LIBRAGPURUNTIME_API std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>
CreatePrivateCpuRibbonApprovalEpoch(uint64 revision);

// CPU-only authority withdrawal, GT PRE-mutation. Never accepts a GPU epoch.
LIBRAGPURUNTIME_API void RevokePrivateCpuRibbonApprovalEpoch(
    const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch);
LIBRAGPURUNTIME_API void RevokePrivateCpuRibbonApprovalsFor(const UObject* object);
#if WITH_EDITOR
// Project identity policy changes invalidate all diagnostic-only CPU scopes.
// Material/cooked scopes and their fence-based retirement remain separate.
LIBRAGPURUNTIME_API void RevokeAllPrivateCpuRibbonColorPreviews();
#endif

// Native-only, not an asset/Blueprint/serialized authority. A fresh epoch is
// issued PER PLAY by the independent CPU authority owner, not inferred from a
// manifest. Share within that play's CPU scopes only. Stop closes the token and
// all associated scopes; another play needs a fresh token. Never share with GPU.
// Closed epochs cannot be reopened; use the GT revoke API, not direct writes.
class FLibraPrivateCpuRibbonApprovalEpoch final
{
public:
    uint64 GetRevision() const
    {
        return revisionValue.load(std::memory_order_acquire);
    }

private:
    friend LIBRAGPURUNTIME_API std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch> CreatePrivateCpuRibbonApprovalEpoch(uint64 revision);
    friend LIBRAGPURUNTIME_API void RevokePrivateCpuRibbonApprovalEpoch(
        const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch);
    explicit FLibraPrivateCpuRibbonApprovalEpoch(uint64 revision)
        : revisionValue(revision)
    {
    }
    std::atomic<uint64> revisionValue;
};

enum class ELibraPrivateCpuRibbonHostAdmission : uint8
{
    Unsupported,
    // Explicit project-owner TRUST assertion, not detection of PKG_Cooked.
    // All direct native/BP writes to source artifact, project/material
    // authorities, base material and captured textures are forbidden during
    // this play. Revoke before any sanctioned replacement/mutation attempt.
    // Cooked flags alone cannot establish this contract; unnotified arbitrary
    // native mutation is outside the guarantee and cannot be made safe here.
    // The owner also guarantees native class/module code for all pinned
    // authorities/source remains loaded through submitted-resource retirement;
    // unsupported plugin hot reload/unload is not made safe by UObject pins.
    TrustedImmutableCookedV1
};

struct FLibraPrivateCpuRibbonMaterialApproval
{
    FGuid ProjectId;
    FGuid MaterialResourceId;
    FGuid MaterialStateId;
    FString BindingValue;
    // Exactly unreal.cpu-unlit-translucent-rgba-uv0-v1. Neither the old CPU
    // translucent contract nor the GPU contract implies this assertion.
    FString Contract;
    // Independent owner approval of the source CPU artifact, not a companion
    // self-hash. The CPU host must bind the actual accepted packet/graph to
    // that approved artifact; this geometry consumer cannot prove provenance.
    FString ApprovedArtifactSha256;
    ELibraPrivateCpuRibbonHostAdmission HostAdmission =
        ELibraPrivateCpuRibbonHostAdmission::Unsupported;
    // Borrowed on entry, validated/pinned by Begin through all consumer fences.
    // SourceOwner identifies the owning CPU artifact for pre-mutation revoke.
    UObject* SourceOwner = nullptr;
    UObject* ProjectAuthority = nullptr;
    UObject* Authority = nullptr;
    UMaterialInterface* Material = nullptr;
    std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch> Epoch;
    uint64 Revision = 0;
};

// Native GT input, NOT a wire format or a GPU structure layout. Position is
// effect-local, copied unchanged from the CPU packet.
// Color is linear straight RGBA; UV0 is passed unchanged. No implicit basis,
// gamma, width, material, transform or asset substitution is performed.
struct FLibraPrivateCpuRibbonSceneVertex
{
    FVector3f Position = FVector3f::ZeroVector;
    FVector4f Color = FVector4f(0, 0, 0, 0);
    FVector2f UV0 = FVector2f::ZeroVector;
};

namespace LibraPrivateCpuRibbonSceneLimits
{
    // Whole-module CPU limits, independent of the GPU generation budget.
    // Physical frames include pending, displayed and fence-retiring owners.
    inline constexpr uint32 MaximumScopes = 8;
    inline constexpr uint32 MaximumPhysicalFrames = 8;
    inline constexpr uint32 MaximumPendingFramesPerScope = 2;
    inline constexpr uint32 MaximumVerticesPerFrame = 65536;
    inline constexpr uint32 MaximumIndicesPerFrame = 196608;
}

enum class ELibraPrivateCpuRibbonScenePhase : uint8
{
    Initializing,
    Ready,
    Stopped,
    Failed
};

enum class ELibraPrivateCpuRibbonSceneFailure : uint8
{
    None,
    UnsupportedHost,
    InvalidApproval,
    InvalidScene,
    InvalidGeometry,
    MissingGeometry,
    InvalidTransform,
    NonMonotonicFrame,
    BudgetExceeded,
    Revoked,
    UnsupportedMaterial,
    MissingShader,
    MaterialChanged,
    UnsupportedView,
    ResourceFailure,
    ShuttingDown
};

struct FLibraPrivateCpuRibbonSceneStatus
{
    ELibraPrivateCpuRibbonScenePhase Phase = ELibraPrivateCpuRibbonScenePhase::Stopped;
    ELibraPrivateCpuRibbonSceneFailure Failure = ELibraPrivateCpuRibbonSceneFailure::None;
    uint64 LastAdmittedFrameSerial = 0;
    // Commands recorded, NOT a pixel/visibility/Host simulation receipt.
    uint64 LastRecordedDrawFrameSerial = 0;
    FString Error;
};

// Opaque native owner. The implementation owns strong material/authority refs,
// immutable copied frames, scene admission and producer/draw retirement fences.
// All calls below are GT-only. Stop is required before abandoning the scope;
// world cleanup/module shutdown additionally revoke admission fail-closed.
using FLibraPrivateCpuRibbonSceneHandle =
    TSharedPtr<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>;

// Requires a trusted project-owner immutable-host assertion in addition to
// independently approved cooked CPU source/material and an explicit live
// targetWorld/scene. Package flags are necessary, never sufficient evidence.
// Editor/PIE, material instances and
// unsupported contracts are rejected. No implicit current/global world.
// Other scenes' view-extension callbacks are pass-through, not redirected.
// PrePostProcess insertion is NOT standard UE translucency sorting with other
// transparent objects/scopes. Unsupported matching views/targets fail closed.
// Non-null means initialization queued, NOT shader readiness or successful draw.
LIBRAGPURUNTIME_API FLibraPrivateCpuRibbonSceneHandle BeginPrivateCpuRibbonScene(
    UWorld* targetWorld, const FLibraPrivateCpuRibbonMaterialApproval& approval,
    FString& error);

#if WITH_EDITOR
// Separate diagnostic only: vertex linear RGB and straight alpha, double-sided,
// no artist material, textures or material parameters. It must not be used as
// a substitute for authored material playback or as an approval of it.
// The caller validates and snapshots the source descriptor/Host independently.
// Source and project are GT-only weak revoke keys, never rendered or retained
// by submitted frames. A fresh CPU epoch is required for every play.
LIBRAGPURUNTIME_API FLibraPrivateCpuRibbonSceneHandle BeginPrivateCpuRibbonColorPreview(
    UWorld* targetWorld, UObject* source, UObject* project,
    const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch,
    uint64 revision, FString& error);
#endif

// Copies BOTH arrays and localToWorld on GT; retains no caller memory. Serial
// must be strictly increasing and nonzero across Submit AND SetPresentation.
// It is a presentation counter, NOT the Core simulation/packet sequence.
// localToWorld explicitly includes all caller-required basis/unit conversion,
// FX placement and actor/root world transform. A full affine FMatrix preserves
// shear/reflections/composition; do not decompose it through FTransform.
// Transform/visibility changes require explicit Submit or SetPresentation, even
// while paused. No component polling or default transform substitution.
// Indices are triangle-list uint32, count % 3 == 0, all in range. Inputs and
// transformed/view-relative values must be finite. Empty BOTH arrays explicitly
// clears geometry; one empty array with the other nonempty is rejected.
// Surface/Unlit/Translucent, straight alpha, depth test on/write off; no Substrate,
// WPO/PDO, scene/GBuffer, MPC, VT or unsupported inputs. Missing shaders fail.
// True means bounded recording admission only. Rejection retains no input and
// closes scope admission (no stale successful-frame fallback); already submitted
// work remains pinned through actual fences. No GPU wait/readback/flush.
// Initializing accepts valid copied frames within the same pending/physical
// limits; time-zero geometry uses a NONZERO presentation serial (e.g. 1).
// Later initialization failure remains observable as Failed, never draw success.
// BudgetExceeded is TERMINAL for this scope, not retryable. There is currently
// no advisory capacity query or cross-call reservation ticket: a status/count
// observation is not permission to commit CPU Host state before submission.
LIBRAGPURUNTIME_API bool SubmitPrivateCpuRibbonScene(
    const FLibraPrivateCpuRibbonSceneHandle& handle,
    TConstArrayView<FLibraPrivateCpuRibbonSceneVertex> vertices,
    TConstArrayView<uint32> indices, const FMatrix& localToWorld,
    bool visible, uint64 frameSerial, FString& error);

// GT-only presentation update, no Core advance and no caller geometry retained.
// Reuses only this handle's last admitted immutable CPU geometry, never a GPU
// frame or a different approval. Creates a new immutable presentation owner
// with explicit transform/visibility and a higher presentation serial. Hiding
// retains geometry for a later explicit show; it is NOT an empty-geometry
// submission. Prior geometry is required, including an explicitly empty frame.
// Same budget, failure, stale-frame and fence rules as Submit.
LIBRAGPURUNTIME_API bool SetPrivateCpuRibbonScenePresentation(
    const FLibraPrivateCpuRibbonSceneHandle& handle, const FMatrix& localToWorld,
    bool visible, uint64 frameSerial, FString& error);

// Compatibility for callers whose placement genuinely IS a single TRS.
// Convert exactly that provided value; never decompose an existing matrix to
// call these overloads. Full affine basis/unit/parent composition uses FMatrix.
inline bool SubmitPrivateCpuRibbonScene(
    const FLibraPrivateCpuRibbonSceneHandle& handle,
    TConstArrayView<FLibraPrivateCpuRibbonSceneVertex> vertices,
    TConstArrayView<uint32> indices, const FTransform& localToWorld,
    bool visible, uint64 frameSerial, FString& error)
{
    return SubmitPrivateCpuRibbonScene(handle, vertices, indices,
        localToWorld.ToMatrixWithScale(), visible, frameSerial, error);
}

inline bool SetPrivateCpuRibbonScenePresentation(
    const FLibraPrivateCpuRibbonSceneHandle& handle, const FTransform& localToWorld,
    bool visible, uint64 frameSerial, FString& error)
{
    return SetPrivateCpuRibbonScenePresentation(handle, localToWorld.ToMatrixWithScale(),
        visible, frameSerial, error);
}

// Idempotent. Closes the per-play CPU epoch and all associated scope admission
// immediately; retirement does not block the GT. Cannot restart the old token.
LIBRAGPURUNTIME_API void StopPrivateCpuRibbonScene(
    const FLibraPrivateCpuRibbonSceneHandle& handle);

// Observe asynchronous shader/resource/scene failure on GT. Ready says the
// material resource is initialized, not that any view drew or pixels appeared.
LIBRAGPURUNTIME_API FLibraPrivateCpuRibbonSceneStatus GetPrivateCpuRibbonSceneStatus(
    const FLibraPrivateCpuRibbonSceneHandle& handle);
