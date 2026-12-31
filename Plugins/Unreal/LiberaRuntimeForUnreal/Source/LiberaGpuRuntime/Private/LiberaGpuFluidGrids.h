#pragma once

#include "LiberaGpuFluidPool.h"
#include "RenderGraphResources.h"

// The engine side of the fluid grid pool (#123): the resources of one grid set and the lease a
// running fluid holds. See Public/Gpu/LiberaGpuFluidPool.h.

struct FLiberaFluidGrid
{
    // Fluid 2D: Fluid2DField order (7). Fluid 3D: Fluid3DField order (8, Published holds 2 x cells).
    TArray<TRefCountPtr<FRDGPooledBuffer>> Fields;
    // Fluid 2D only: dye (PF_FloatRGBA), fields (PF_A32B32G32R32F), colour (PF_FloatRGBA).
    TArray<TRefCountPtr<IPooledRenderTarget>> Outputs;
};

// One live grid set. Its destructor returns the set to the pool exactly once (any thread).
struct LIBERAGPURUNTIME_API FLiberaFluidGridLease
{
    liberafx::gpu::FluidGridKey Key;
    FLiberaFluidGrid Grid;
    // A reused set holds the previous play's values: the first dispatch clears it either way.
    bool bReused = false;

    FLiberaFluidGridLease() = default;
    FLiberaFluidGridLease(const FLiberaFluidGridLease&) = delete;
    FLiberaFluidGridLease& operator=(const FLiberaFluidGridLease&) = delete;
    ~FLiberaFluidGridLease();
};

// Render thread. Null when the cap drops the request or the device refuses it (`result` says which).
TUniquePtr<FLiberaFluidGridLease> AcquireLiberaFluidGrid(const liberafx::gpu::FluidGridKey& key,
    liberafx::gpu::FluidGridAcquire& result);
