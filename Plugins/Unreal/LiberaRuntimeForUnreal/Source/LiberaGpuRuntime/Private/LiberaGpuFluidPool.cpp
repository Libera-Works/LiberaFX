// The process-wide fluid grid pool (#123, docs/design/fluid-prealloc.md).
#include "LiberaGpuFluidPool.h"
#include "LiberaGpuFluidGrids.h"
#include "LiberaGpuFluid3D.h"
#include "LiberaGpuShaders.h"
#include "PipelineStateCache.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

namespace
{
using liberafx::gpu::FluidGridKey;
using liberafx::gpu::FluidGridKind;

FCriticalSection& PoolLock()
{
    static FCriticalSection lock;
    return lock;
}

liberafx::gpu::FluidGridPool<FLiberaFluidGrid>& Pool()
{
    static liberafx::gpu::FluidGridPool<FLiberaFluidGrid> pool;
    return pool;
}

// Idle sets are freed by dropping their references (RDG pooled resources release on the last one).
const auto DestroyGrid = [](FLiberaFluidGrid&&) {};

bool AllocateGrid(const FluidGridKey& key, FLiberaFluidGrid& grid)
{
    const auto cells = liberafx::gpu::fluidGridCells(key);
    if (cells == 0 || cells > MAX_uint32 / 2) return false;
    if (key.kind == FluidGridKind::Fluid3D)
    {
        grid.Fields.SetNum(liberafx::gpu::kLbFluid3DFieldCount);
        for (auto index = 0; index < grid.Fields.Num(); ++index)
        {
            const auto published = index == int32(liberafx::gpu::Fluid3DField::Published);
            grid.Fields[index] = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f),
                uint32(published ? cells * 2 : cells)), TEXT("LiberaFluid3D.PooledField"));
            if (!grid.Fields[index]) return false;
        }
        return true;
    }
    grid.Fields.SetNum(7);
    for (auto& field : grid.Fields)
    {
        field = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), uint32(cells)),
            TEXT("LiberaFluid.PooledField"));
        if (!field) return false;
    }
    const auto size = FIntPoint(int32(key.width), int32(key.height));
    const EPixelFormat formats[] = {PF_FloatRGBA, PF_A32B32G32R32F, PF_FloatRGBA};
    const TCHAR* names[] = {TEXT("LiberaFluid.DyeOutput"), TEXT("LiberaFluid.FieldOutput"), TEXT("LiberaFluid.ColorOutput")};
    grid.Outputs.SetNum(3);
    for (auto index = 0; index < 3; ++index)
    {
        grid.Outputs[index] = AllocatePooledTexture(FRDGTextureDesc::Create2D(size, formats[index],
            FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource), names[index]);
        if (!grid.Outputs[index]) return false;
    }
    return true;
}

template<typename Shader>
void WarmComputePipeline(FRHICommandListImmediate& commandList)
{
    TShaderMapRef<Shader> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    if (shader.IsValid()) PipelineStateCache::GetAndOrCreateComputePipelineState(commandList, shader.GetComputeShader(), false);
}

void WarmFluidPipelines(FRHICommandListImmediate& commandList, bool fluid2D, bool fluid3D)
{
    if (fluid2D)
    {
        WarmComputePipeline<FLiberaFluidClearCS>(commandList);
        WarmComputePipeline<FLiberaFluidAdvectVelocityCS>(commandList);
        WarmComputePipeline<FLiberaFluidApplyForcesCS>(commandList);
        WarmComputePipeline<FLiberaFluidDivergenceCS>(commandList);
        WarmComputePipeline<FLiberaFluidJacobiCS>(commandList);
        WarmComputePipeline<FLiberaFluidProjectVelocityCS>(commandList);
        WarmComputePipeline<FLiberaFluidAdvectDyeCS>(commandList);
        WarmComputePipeline<FLiberaFluidPublishCS>(commandList);
        WarmComputePipeline<FLiberaFluidRenderDyeCS>(commandList);
        WarmComputePipeline<FLiberaFluidInitializeWaterCS>(commandList);
        WarmComputePipeline<FLiberaFluidShallowWaterCS>(commandList);
        WarmComputePipeline<FLiberaFluidRenderFieldsCS>(commandList);
        WarmComputePipeline<FLiberaFluidRenderColorCS>(commandList);
        WarmComputePipeline<FLiberaFluidFieldGridCS>(commandList);
        WarmComputePipeline<FLiberaFluidFieldGridGpuCS>(commandList);
        WarmComputePipeline<FLiberaFluidFlowMapCS>(commandList);
        WarmComputePipeline<FLiberaFluidMoveWaterCS>(commandList);
        WarmComputePipeline<FLiberaFluidWaterNormalCS>(commandList);
        WarmComputePipeline<FLiberaFluidSharpenWaterCS>(commandList);
    }
    if (fluid3D)
    {
        WarmComputePipeline<FLiberaFluid3DClearCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DInitializeWaterCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DAdvectVelocityCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DApplyForcesCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DDivergenceCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DJacobiCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DProjectVelocityCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DAdvectStateCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DPublishCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DOutputCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DCollectCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DFieldGridCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DFieldGridGpuCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DWaterSidesCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DMoveWaterCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DWaterNormalCS>(commandList);
        WarmComputePipeline<FLiberaFluid3DSharpenWaterCS>(commandList);
    }
}
}

FLiberaFluidGridLease::~FLiberaFluidGridLease()
{
    FScopeLock lock(&PoolLock());
    Pool().release(Key, MoveTemp(Grid), DestroyGrid);
}

TUniquePtr<FLiberaFluidGridLease> AcquireLiberaFluidGrid(const FluidGridKey& key, liberafx::gpu::FluidGridAcquire& result)
{
    check(IsInRenderingThread());
    auto grid = FLiberaFluidGrid{};
    {
        FScopeLock lock(&PoolLock());
        result = Pool().acquire(key, grid, AllocateGrid, DestroyGrid);
    }
    if (result != liberafx::gpu::FluidGridAcquire::Reused && result != liberafx::gpu::FluidGridAcquire::Allocated)
        return nullptr;
    auto lease = MakeUnique<FLiberaFluidGridLease>();
    lease->Key = key;
    lease->Grid = MoveTemp(grid);
    lease->bReused = result == liberafx::gpu::FluidGridAcquire::Reused;
    return lease;
}

void LiberaPrewarmFluidGrids(TArray<FLiberaFluidGridRequest> Requests)
{
    if (Requests.IsEmpty()) return;
    ENQUEUE_RENDER_COMMAND(LiberaPrewarmFluidGrids)([requests = MoveTemp(Requests)](FRHICommandListImmediate& commandList)
    {
        auto fluid2D = false;
        auto fluid3D = false;
        for (const auto& request : requests)
        {
            if (!liberafx::gpu::fluidGridCells(request.Key)) continue;
            (request.Key.kind == FluidGridKind::Fluid3D ? fluid3D : fluid2D) = true;
            FScopeLock lock(&PoolLock());
            Pool().prewarm(request.Key, request.Count, AllocateGrid);
        }
        if (GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5) WarmFluidPipelines(commandList, fluid2D, fluid3D);
    });
}

void LiberaSetFluidPoolCapacity(uint64 Bytes)
{
    FScopeLock lock(&PoolLock());
    if (Pool().capacity() != Bytes) Pool().setCapacity(Bytes, DestroyGrid);
}

void LiberaSetFluidPoolIdleLimit(uint64 Bytes)
{
    FScopeLock lock(&PoolLock());
    Pool().setIdleLimit(Bytes, DestroyGrid);
}

void LiberaTrimFluidPool()
{
    FScopeLock lock(&PoolLock());
    Pool().trim(DestroyGrid);
}

liberafx::gpu::FluidGridPoolStatistics LiberaReadFluidPoolStatistics()
{
    FScopeLock lock(&PoolLock());
    return Pool().statistics();
}
