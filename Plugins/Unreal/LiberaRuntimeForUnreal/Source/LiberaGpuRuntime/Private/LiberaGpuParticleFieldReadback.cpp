// Particle Field (#120): the GPU gather of a program's particleFields entries (Core reads them) + async readback.
#include "LiberaGpuParticleFieldReadback.h"
#include "LiberaGpuEffectAsset.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "RenderGraphUtils.h"

void FLiberaGpuParticleFieldReadback::Configure(bool enabled, const float rows[12])
{
    {
        FScopeLock scope(&Lock);
        FMemory::Memcpy(GridRows, rows, sizeof(GridRows));
        bHasRows = true;
    }
    bEnabled.store(enabled);
}

bool FLiberaGpuParticleFieldReadback::Consume(TArray<uint32>& cells, int32& latency)
{
    FScopeLock scope(&Lock);
    if (!bFresh) return false;
    cells = Cells;
    latency = LatencySteps;
    bFresh = false;
    return true;
}

void FLiberaGpuParticleFieldReadback::Forget()
{
    for (int32 index = 0; index < Ring; ++index) bForgotten[index] = bPending[index];
    FScopeLock scope(&Lock);
    bFresh = false;
}

void FLiberaGpuParticleFieldReadback::AddPasses(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef customData,
    int32 capacity, uint32 customStride, const TCHAR* profileName)
{
    ++Step;
    const auto bytes = Words() * 4u;
    for (int32 index = 0; index < Ring; ++index)
    {
        if (!bPending[index] || !Readbacks[index]->IsReady()) continue;
        if (bForgotten[index])
        {
            bPending[index] = bForgotten[index] = false;
            continue;
        }
        if (const auto* data = static_cast<const uint32*>(Readbacks[index]->Lock(bytes)))
        {
            FScopeLock scope(&Lock);
            Cells = TArray<uint32>(data, int32(Words()));
            LatencySteps = int32(Step - Enqueued[index]);
            bFresh = true;
        }
        Readbacks[index]->Unlock();
        bPending[index] = false;
    }
    if (!bEnabled.load() || capacity <= 0 || !particles || !customData) return;
    float rows[12];
    {
        FScopeLock scope(&Lock);
        if (!bHasRows) return;
        FMemory::Memcpy(rows, GridRows, sizeof(rows));
    }
    auto free = -1;
    for (int32 index = 0; index < Ring && free < 0; ++index)
        if (!bPending[index]) free = index;
    if (free < 0) return; // never wait
    if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.ParticleFieldReadback"));

    RDG_EVENT_SCOPE(graph, "LiberaGpu.ParticleField");
    const auto shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto dims = FUintVector4(uint32(Gather.Dims.X), uint32(Gather.Dims.Y), uint32(Gather.Dims.Z), uint32(Gather.CellCount()));
    auto cells = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Words()), TEXT("LiberaGpu.ParticleFieldCells"));
    auto clear = graph.AllocParameters<FLiberaGpuFieldGatherClearCS::FParameters>();
    clear->LiberaGpuFieldGatherCells = graph.CreateUAV(cells);
    clear->LiberaGpuFieldGatherDims = dims;
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ParticleFieldClear", profileName),
        TShaderMapRef<FLiberaGpuFieldGatherClearCS>(shaders), clear, FIntVector(FMath::DivideAndRoundUp(Words(), 64u), 1, 1));

    const auto slots = FMath::Min(uint32(capacity), MaxParticles);
    auto parameters = graph.AllocParameters<FLiberaGpuFieldGatherCS::FParameters>();
    parameters->LiberaGpuFieldGatherParticles = graph.CreateSRV(particles);
    parameters->LiberaGpuFieldGatherCustomData = graph.CreateSRV(customData);
    parameters->LiberaGpuFieldGatherCells = graph.CreateUAV(cells);
    parameters->LiberaGpuFieldGatherGridRow0 = FVector4f(rows[0], rows[1], rows[2], rows[3]);
    parameters->LiberaGpuFieldGatherGridRow1 = FVector4f(rows[4], rows[5], rows[6], rows[7]);
    parameters->LiberaGpuFieldGatherGridRow2 = FVector4f(rows[8], rows[9], rows[10], rows[11]);
    parameters->LiberaGpuFieldGatherDims = dims;
    parameters->LiberaGpuFieldGatherSource = FUintVector4(slots, uint32(Gather.Channel), 0, 0);
    parameters->LiberaGpuFieldGatherLayout = FUintVector4(customStride, uint32(Gather.CustomOffset), uint32(Gather.CustomWidth), 0);
    parameters->LiberaGpuFieldGatherScale = FVector4f(float(Gather.Cell), 0, 0, 0);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ParticleFieldGather", profileName),
        TShaderMapRef<FLiberaGpuFieldGatherCS>(shaders), parameters, FIntVector(FMath::DivideAndRoundUp(slots, 64u), 1, 1));

    AddEnqueueCopyPass(graph, Readbacks[free].Get(), cells, bytes);
    Enqueued[free] = Step;
    bPending[free] = true;
}
