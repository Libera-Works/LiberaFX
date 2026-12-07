// GPU World Field readback (W6-3).
#include "LibraGpuFieldReadback.h"
#include "LibraGpuState.h"

void FLibraGpuFieldReadback::Decode(const uint32* words, int32 latency)
{
    TArray<double> points;
    TArray<uint64> ids;
    const auto cell = double(Source.Cell);
    for (int32 slot = 0; slot < Source.Slots; ++slot)
    {
        const auto* entry = words + HeaderWords + slot * SlotWords;
        if (entry[0] == 0 || entry[1] == 0) continue;
        const auto key = entry[0] - 1;
        const double count = entry[1];
        const double grid[3] = {double(key & 1023u) - 512, double((key >> 10) & 1023u) - 512, double((key >> 20) & 1023u) - 512};
        for (int32 axis = 0; axis < 3; ++axis)
            points.Add((grid[axis] + (double(entry[2 + axis]) + 0.5 * count) / (count * 1024.0)) * cell);
        ids.Add(uint64(key));
    }
    FScopeLock scope(&Lock);
    Points = MoveTemp(points);
    Ids = MoveTemp(ids);
    LatencySteps = latency;
    Dropped = words[1];
    bFresh = true;
}

int32 FLibraGpuFieldReadback::BeginStep()
{
    ++Step;
    for (int32 index = 0; index < Ring; ++index)
    {
        if (!bPending[index] || !Readbacks[index]->IsReady()) continue;
        const auto bytes = Words() * 4;
        if (const auto* data = static_cast<const uint32*>(Readbacks[index]->Lock(bytes)))
            Decode(data, int32(Step - Enqueued[index]));
        Readbacks[index]->Unlock();
        bPending[index] = false;
    }
    if (!bEnabled.load()) return -1;
    auto free = -1;
    for (int32 index = 0; index < Ring && free < 0; ++index)
        if (!bPending[index]) free = index;
    if (free < 0) return -1; // never wait
    if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.FieldReadback"));
    return free;
}

FRDGBufferRef FLibraGpuFieldReadback::ClearedCells(FRDGBuilder& graph)
{
    FRDGBufferRef cells = Cells && Cells->Desc.NumElements == Words() ? graph.RegisterExternalBuffer(Cells) : nullptr;
    if (!cells)
    {
        cells = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Words()), TEXT("LibraGpu.FieldCells"));
        Cells = graph.ConvertToExternalBuffer(cells);
    }
    AddClearUAVPass(graph, graph.CreateUAV(cells), 0u);
    return cells;
}

void FLibraGpuFieldReadback::AddPasses(FRHICommandListImmediate&, FRDGBuilder& graph, FRDGBufferRef particles, int32 capacity, const TCHAR* profileName)
{
    const auto free = BeginStep();
    if (free < 0 || capacity <= 0 || !particles) return;
    RDG_EVENT_SCOPE(graph, "LibraGpu.FieldReduce");
    auto cells = ClearedCells(graph);
    auto parameters = graph.AllocParameters<FLibraGpuFieldReduceCS::FParameters>();
    parameters->LibraGpuFieldReduceParticles = graph.CreateSRV(particles);
    parameters->LibraGpuFieldReduceCells = graph.CreateUAV(cells);
    parameters->LibraGpuFieldReduceCapacity = uint32(capacity);
    parameters->LibraGpuFieldReduceSlotCount = uint32(Source.Slots);
    parameters->LibraGpuFieldReduceCell = Source.Cell;
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.FieldReduce", profileName),
        TShaderMapRef<FLibraGpuFieldReduceCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), parameters,
        FIntVector(FMath::DivideAndRoundUp(capacity, 64), 1, 1));
    Enqueue(graph, free, cells);
}
