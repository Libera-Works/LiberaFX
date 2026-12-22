#pragma once

#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "liberafx/engine/Gpu/LbGpuVerificationHost.h"
#include <memory>

namespace LiberaGpuPrivate {
// UE adapter storage, not a Core/API/asset-format assumption.
inline constexpr auto kLbRetirementCapacity = 8u;
void enqueueRetirement(TArray<TRefCountPtr<FRDGPooledBuffer>> buffers,
    TArray<FGPUFenceRHIRef> consumers, liberafx::gpu::VerificationHostFrame::Frame host,
    std::shared_ptr<void> physicalBudget, std::shared_ptr<void> materialLifetime = {});
void pollRetirements();
void shutdownRetirements();
}
