// Fluid Field readback (docs/design/field-kinds.md §7.1).
#include "LiberaGpuFluidFieldReadback.h"
#include "RenderGraphUtils.h"

int32 FLiberaGpuFluidFieldReadback::BeginStep()
{
    ++Step;
    for (int32 index = 0; index < Ring; ++index)
    {
        if (!bPending[index] || !Readbacks[index]->IsReady()) continue;
        if (const auto* data = static_cast<const float*>(Readbacks[index]->Lock(Bytes())))
        {
            FScopeLock scope(&Lock);
            Cells.SetNumUninitialized(Source.CellCount() * 4);
            FMemory::Memcpy(Cells.GetData(), data, Bytes());
            DomainToEffect = Matrices[index];
            LatencySteps = int32(Step - Enqueued[index]);
            bFresh = true;
        }
        Readbacks[index]->Unlock();
        bPending[index] = false;
    }
    if (!bEnabled.load() || !Source.IsSource()) return -1;
    auto free = -1;
    for (int32 index = 0; index < Ring && free < 0; ++index)
        if (!bPending[index]) free = index;
    if (free < 0) return -1; // never wait
    if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.FluidFieldReadback"));
    return free;
}

void FLiberaGpuFluidFieldReadback::Enqueue(FRDGBuilder& graph, int32 free, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect)
{
    AddEnqueueCopyPass(graph, Readbacks[free].Get(), grid, Bytes());
    Matrices[free] = domainToEffect;
    Enqueued[free] = Step;
    bPending[free] = true;
}

bool FLiberaGpuFluidFieldReadback::Consume(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latency)
{
    FScopeLock scope(&Lock);
    if (!bFresh) return false;
    cells = Cells;
    domainToEffect = DomainToEffect;
    latency = LatencySteps;
    bFresh = false;
    return true;
}
