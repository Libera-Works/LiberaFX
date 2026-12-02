#pragma once

#include "CoreMinimal.h"
#include <atomic>
#include <memory>

class UMaterialInterface;
class FLibraGpuRibbonApprovalEpoch;
LIBRAGPURUNTIME_API std::shared_ptr<FLibraGpuRibbonApprovalEpoch> CreatePrivateRibbonApprovalEpoch(uint64 revision);
LIBRAGPURUNTIME_API void RevokePrivateRibbonApprovalEpoch(const std::shared_ptr<FLibraGpuRibbonApprovalEpoch>& epoch);

// GPU PER-PLAY token. Factory/control-block code belongs to GpuRuntime.
// Neither a CPU token nor a manifest value; closed tokens cannot be reopened.
class FLibraGpuRibbonApprovalEpoch final
{
public:
    uint64 GetRevision() const { return value.load(std::memory_order_acquire); }
private:
    friend LIBRAGPURUNTIME_API std::shared_ptr<FLibraGpuRibbonApprovalEpoch> CreatePrivateRibbonApprovalEpoch(uint64 revision);
    friend LIBRAGPURUNTIME_API void RevokePrivateRibbonApprovalEpoch(const std::shared_ptr<FLibraGpuRibbonApprovalEpoch>& epoch);
    explicit FLibraGpuRibbonApprovalEpoch(uint64 revision) : value(revision) {}
    std::atomic<uint64> value;
};

enum class ELibraGpuRibbonHostAdmission : uint8
{
    Unsupported,
    // No editor/reimport-capable host. Independently approved cooked assets,
    // Explicit project-owner promise: no direct native/BP asset writes, all
    // sanctioned replacements pre-revoke, source/authority native class/module
    // code stays loaded through ALL submitted-resource retirement AND eventual
    // affected UObject/control-block destruction. Cooked flags
    // alone prove none of this. Unnotified mutation/hot reload is unsupported.
    // Authored material/proxy/texture resources must stay immutable through
    // the last RT/GPU consumer, not merely until Stop/revoke returns.
    // Normal UE-managed texture streaming and same-layout live uniform recache
    // (sampler/scalability updates) use UE's synchronization and remain allowed.
    // This does NOT permit author/native resource or shader-layout replacement.
    // This API has no all-retired acknowledgment; an owner requiring mutation must
    // establish its own full drain externally. A new play is NOT such a drain.
    ImmutableCookedV1,
    // Explicit Editor/PIE experimental path: non-cooked assets are admitted
    // with pre-mutation/recompilation revocation hooks and consumer-fence pinning.
    ExperimentalEditorPieV1
};

// Native adapter transfer ONLY; not serialized, Blueprint-exposed, or derivable
// from LFGD/its companion manifest. The owning UE adapter must verify its
// independently registered authority and explicitly assert the GPU contract.
struct FLibraGpuRibbonMaterialApproval
{
    FGuid ProjectId;
    FGuid SystemId;
    FGuid RendererId;
    FGuid MaterialResourceId;
    FGuid MaterialStateId; // Base UMaterial StateId; BindingValue identifies the exact base/MIC.
    FString MaterialUniformRevision; // Existing owner-record fingerprint; required for MIC only.
    FString RendererFlowId;
    FString BindingValue;
    FString Contract;
    // Independent project-owner approval of WHOLE raw UTF-8 LFGD, or WHOLE
    // v9 container when CookedCarrier=true, including packets/header/length.
    // A companion/self-reported SHA is NOT this approval.
    // Native decoding does not prove source/packet semantic equivalence.
    FString ApprovedDeliverySha256;
    FString ApprovedManifestSha256;
    ELibraGpuRibbonHostAdmission HostAdmission = ELibraGpuRibbonHostAdmission::Unsupported;
    UObject* ProjectAuthority = nullptr;
    UObject* ContentAuthority = nullptr;
    UObject* Authority = nullptr;
    UMaterialInterface* Material = nullptr;

    // Authority edits/reimport/withdrawal revoke the old revision BEFORE any
    // replacement approval. 0 is permanently closed; never reopen that epoch.
    // Separate from the GPU scope epoch, frame nonce and renderer UUID.
    std::shared_ptr<FLibraGpuRibbonApprovalEpoch> Epoch;
    uint64 Revision = 0;
    bool CookedCarrier = false; // v9 container approval is not old raw-LFGD approval.
};

// GT-only PRE-mutation hook for the owning editor/import adapter. Revokes
// tracked scopes for an asset, authority, material/instance parent or captured texture.
// Does not wait for GPU work, release pins, or prove that every mutation source
// has been hooked. Already submitted consumers retire asynchronously.
LIBRAGPURUNTIME_API void RevokePrivateRibbonApprovalsFor(const UObject* object);
// Explicit withdrawal of the entire approval, closing every associated scope
// and draw admission without reading RT-owned sources or destroying consumers.
