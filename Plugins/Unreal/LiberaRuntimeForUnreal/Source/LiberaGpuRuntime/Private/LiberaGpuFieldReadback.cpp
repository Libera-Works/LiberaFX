// GPU World Field readback (W6-3).
#include "LiberaGpuFieldReadback.h"
#include "LiberaGpuState.h"
#include "LiberaGpuWork.h"

void FLiberaGpuFieldReadback::Decode(const uint32* words, int32 latency)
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

int32 FLiberaGpuFieldReadback::BeginStep()
{
    ++Step;
    for (int32 index = 0; index < Ring; ++index)
    {
        if (!bPending[index] || !Readbacks[index]->IsReady()) continue;
        if (bForgotten[index])
        {
            bPending[index] = bForgotten[index] = false;
            continue;
        }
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
    if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.FieldReadback"));
    return free;
}

void FLiberaGpuFieldReadback::Forget()
{
    for (int32 index = 0; index < Ring; ++index) bForgotten[index] = bPending[index];
    FScopeLock scope(&Lock);
    bFresh = false;
}

FRDGBufferRef FLiberaGpuFieldReadback::CellTable(FRDGBuilder& graph)
{
    FRDGBufferRef cells = Cells && Cells->Desc.NumElements == Words() ? graph.RegisterExternalBuffer(Cells) : nullptr;
    if (!cells)
    {
        cells = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Words()), TEXT("LiberaGpu.FieldCells"));
        Cells = graph.ConvertToExternalBuffer(cells);
    }
    return cells;
}

FRDGBufferRef FLiberaGpuFieldReadback::ClearedCells(FRDGBuilder& graph)
{
    const auto cells = CellTable(graph);
    AddClearUAVPass(graph, graph.CreateUAV(cells), 0u);
    return cells;
}

void FLiberaGpuFieldReadback::AddPasses(FRHICommandListImmediate&, FRDGBuilder& graph, FRDGBufferRef particles, int32 capacity, uint32 particleLayout, const TCHAR* profileName)
{
    const auto free = BeginStep();
    if (free < 0 || capacity <= 0 || !particles) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.FieldReduce");
    auto cells = ClearedCells(graph);
    auto input = liberafx::gpu_work::FieldReduceInput{};
    input.capacity = uint32(capacity);
    input.particleLayout = particleLayout;
    input.slots = uint32(Source.Slots);
    input.cell = Source.Cell;
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    liberafx::gpu_work::addFieldReduce(builder, input, 0, 1);
    AddLiberaGpuWork(graph, builder.view(), {{particles, nullptr}, {cells, nullptr}}, nullptr, profileName);
    Enqueue(graph, free, cells);
}

const FLiberaGpuFieldSource* ULiberaGpuEffectRuntime::GetFieldSource() const
{
    return State && State->FieldReadback ? &State->FieldReadback->Source : nullptr;
}

void ULiberaGpuEffectRuntime::SetFieldReduceEnabled(bool enabled)
{
    if (State && State->FieldReadback) State->FieldReadback->bEnabled.store(enabled);
}

bool ULiberaGpuEffectRuntime::ConsumeFieldPoints(TArray<double>& points, TArray<uint64>& ids, int32& latencySteps)
{
    if (!State || !State->FieldReadback || !State->FieldReadback->Consume(points, ids, latencySteps)) return false;
    if (!ids.IsEmpty()) ++FieldPointDeliveries;
    return true;
}
