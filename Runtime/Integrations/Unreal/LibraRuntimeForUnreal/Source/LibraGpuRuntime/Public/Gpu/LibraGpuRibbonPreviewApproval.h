#pragma once
#include "Gpu/LibraGpuRibbonMaterialApproval.h"

// NOT actual-material authorization. Explicit Editor/PIE snapshot preview:
// unlit linear vertex RGBA only; authored material/UV/assets are NOT evaluated.
// The trusted editor host must exclude Live Coding/manual module unload,
// global-shader recompilation/replacement and device loss during the session
// AND pending retirement after Stop/PIE end. No all-retired notice is provided;
// native owning module code must remain loaded for the editor process lifetime.
// No claim of production appearance, transparent sorting or measured speed.
struct FLibraGpuRibbonPreviewApproval
{
    FGuid ProjectId, SystemId, RendererId, MaterialResourceId;
    FString ApprovedDeliverySha256, ApprovedManifestSha256;
    FString Contract; // Explicit unreal.gpu-pie-vertex-rgba-preview-v1, never material authorization.
    UObject* ProjectAuthority = nullptr; // GT registration keys only.
    UObject* ContentAuthority = nullptr;
    std::shared_ptr<FLibraGpuRibbonApprovalEpoch> Epoch;
    uint64 Revision = 0;
    bool TrustedRestrictedEditorHost = false;
    bool DiagnosticOnly = false; // Must match an actual LFXP v8 diagnostic snapshot.
};
