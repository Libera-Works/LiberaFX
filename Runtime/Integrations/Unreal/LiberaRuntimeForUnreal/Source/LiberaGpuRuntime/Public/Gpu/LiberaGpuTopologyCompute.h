#pragma once

#include "CoreMinimal.h"
#include "liberafx/LbTopologyCompute.h"

// #88 Topology backend (docs/design/topology-backend.md): runs a CPU particle topology's frame
// (libera_ribbon_topology_compute_prepare) through the GPU topology kernels and reads the points back.
// One per Ribbon renderer: it keeps that draw's Trail history between frames. Game thread; Run waits for the GPU
// (the strips of this frame are drawn this frame, as with the CPU).
class LIBERAGPURUNTIME_API FLiberaGpuTopologyCompute final
{
public:
    FLiberaGpuTopologyCompute();
    ~FLiberaGpuTopologyCompute();
    // A real RHI with SM5 compute (not NullRHI).
    static bool IsAvailable();
    LiberaResult Run(const LiberaTopologyComputeFrame& Frame, LiberaTopologyComputeReadback& Readback);

    struct FState;
private:
    TSharedPtr<FState, ESPMode::ThreadSafe> State;
};
