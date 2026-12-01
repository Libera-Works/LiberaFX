#pragma once

#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "liberafx/gpu/LbGpuGenerationEpoch.h"

namespace LibraGpuPrivate
{
    void startupRibbonApprovals();
    void shutdownRibbonApprovals();
    bool registerRibbonPreviewApproval(const std::shared_ptr<void>& lifetime,
        const std::shared_ptr<FLibraGpuRibbonApprovalEpoch>& epoch, uint64 revision,
        const TArray<const UObject*>& keys,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& scope,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& admission);
    // The lifetime must be the same scope material pin retained by every
    // physical owner/retirement record, not a short-lived GT temporary.
    bool registerRibbonApproval(const std::shared_ptr<void>& lifetime,
        const FLibraGpuRibbonMaterialApproval& approval, const UObject* effect,
        const TArray<const UObject*>& dependencies,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& scope,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& admission);
}
