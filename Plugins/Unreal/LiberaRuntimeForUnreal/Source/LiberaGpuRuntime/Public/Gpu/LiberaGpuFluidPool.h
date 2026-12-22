#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"

// Fluid grid preallocation and pooling (#123, docs/design/fluid-prealloc.md).
//
// One process-wide pool keeps the large per-instance resources of Fluid 2D (seven float4 grids and the
// dye / field / colour textures) and Fluid 3D (seven float4 grids and the two-float4 Published grid).
// A play takes an idle set of the same size (no allocation), Stop returns it. The rules (cap, idle
// limit, drop) are the shared ones of liberafx/engine/Fields/LbFluidGridPool.h.

struct FLiberaFluidGridRequest
{
    liberafx::gpu::FluidGridKey Key;
    uint32 Count = 1;
};

// Game thread or any thread: enqueues a render command that allocates idle grid sets until `Count` of
// each key exist (within the cap and the idle limit) and creates the compute pipelines of every
// Fluid 2D / Fluid 3D kernel.
LIBERAGPURUNTIME_API void LiberaPrewarmFluidGrids(TArray<FLiberaFluidGridRequest> Requests);
// Bytes of live + idle sets; 0 = unlimited (the profile's fluidMemoryMiB). Idle sets over it are freed.
LIBERAGPURUNTIME_API void LiberaSetFluidPoolCapacity(uint64 Bytes);
// Idle sets above this are freed oldest first (default 256 MiB, 0 = no idle limit).
LIBERAGPURUNTIME_API void LiberaSetFluidPoolIdleLimit(uint64 Bytes);
// Frees every idle set (level unload, memory pressure). Live sets are untouched.
LIBERAGPURUNTIME_API void LiberaTrimFluidPool();
LIBERAGPURUNTIME_API liberafx::gpu::FluidGridPoolStatistics LiberaReadFluidPoolStatistics();
