#pragma once

#include "CoreMinimal.h"
#include "Gpu/LibraGpuRibbonDelivery.h"
#include "RenderGraphBuilder.h"

namespace LibraGpuPrivate
{
    struct FLibraGpuTopologyGraphOutputs
    {
        FRDGBufferRef Edges = nullptr;
        FRDGBufferRef EdgeCount = nullptr;
        FRDGBufferRef Distances = nullptr;
        FRDGBufferRef PropagatedScalars = nullptr;
    };

    void DispatchTopologyGraphPlan(
        FRDGBuilder& Graph,
        const FLibraGpuTopologyGraphPlan& Plan,
        FRDGBufferSRV* ParticlesSRV,
        uint32 Capacity,
        FLibraGpuTopologyGraphOutputs& OutOutputs);
}
