// Particle Field (#120): the program's particleFields entries and their GPU gather + async readback.
#include "LiberaGpuParticleFieldReadback.h"
#include "LiberaGpuEffectAssetDetail.h"
#include "liberafx/LbParticleField.h"
#include "RenderGraphUtils.h"

bool LiberaReadGpuParticleFields(const TSharedPtr<FJsonObject>& owner, uint32 customFloatStride,
    TArray<FLiberaGpuParticleFieldGather>& output, FString& error)
{
    output.Reset();
    if (!owner->HasField(TEXT("particleFields"))) return true;
    const TArray<TSharedPtr<FJsonValue>>* entries = nullptr;
    if (!owner->TryGetArrayField(TEXT("particleFields"), entries) || entries->IsEmpty() || entries->Num() > 256)
    {
        error = TEXT("Invalid GPU Particle Fields: 1 to 256 entries.");
        return false;
    }
    static const TCHAR* const fields[] = {TEXT("field"), TEXT("boxMin"), TEXT("cell"), TEXT("dims"), TEXT("channel"),
        TEXT("customOffset"), TEXT("customWidth")};
    for (const auto& value : *entries)
    {
        const auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        const TArray<TSharedPtr<FJsonValue>>* boxMin = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* dims = nullptr;
        auto field = 0.0, cell = 0.0, channel = 0.0, offset = 0.0, width = 0.0;
        if (!object)
        {
            error = TEXT("Invalid GPU Particle Field.");
            return false;
        }
        if (!KnownGpuFields(object, fields, TEXT("particleFields"), error)) return false;
        if (!object->TryGetNumberField(TEXT("field"), field) || !object->TryGetArrayField(TEXT("boxMin"), boxMin) ||
            boxMin->Num() != 3 || !object->TryGetNumberField(TEXT("cell"), cell) || !object->TryGetArrayField(TEXT("dims"), dims) ||
            dims->Num() != 3 || !object->TryGetNumberField(TEXT("channel"), channel))
        {
            error = TEXT("Invalid GPU Particle Field: field, boxMin[3], cell, dims[3] and channel are required.");
            return false;
        }
        object->TryGetNumberField(TEXT("customOffset"), offset);
        object->TryGetNumberField(TEXT("customWidth"), width);
        auto gather = FLiberaGpuParticleFieldGather{};
        auto cells = 1.0;
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto lower = (*boxMin)[axis].IsValid() ? (*boxMin)[axis]->AsNumber() : NAN;
            const auto count = (*dims)[axis].IsValid() ? (*dims)[axis]->AsNumber() : 0.0;
            if (!FMath::IsFinite(lower) || FMath::Abs(lower) > 1e7 || count != FMath::Floor(count) || count < 1 ||
                count > liberafx::particle_field::kLbMaxAxisCells)
            {
                error = TEXT("Invalid GPU Particle Field grid: a finite box and 1 to 64 cells an axis.");
                return false;
            }
            gather.BoxMin[axis] = lower;
            gather.Dims[axis] = int32(count);
            cells *= count;
        }
        const auto whole = [](double number, double maximum) { return FMath::IsFinite(number) && number == FMath::Floor(number) && number >= 0 && number <= maximum; };
        if (cells > liberafx::particle_field::kLbMaxCells || !FMath::IsFinite(cell) || cell < 1e-3 || cell > 1e3 ||
            !whole(field, 255) || !whole(channel, 2) || !whole(offset, MAX_int32) || !whole(width, 3) ||
            (channel == 2) != (width >= 1) || (channel == 2 && offset + width > customFloatStride))
        {
            error = TEXT("Invalid GPU Particle Field: at most 32768 cells, a cell of 0.001 to 1000, channel 0 to 2 and attribute lanes inside the custom data.");
            return false;
        }
        gather.Field = int32(field);
        gather.Cell = cell;
        gather.Channel = int32(channel);
        gather.CustomOffset = channel == 2 ? int32(offset) : 0;
        gather.CustomWidth = channel == 2 ? int32(width) : 0;
        output.Add(gather);
    }
    return true;
}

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

void FLiberaGpuParticleFieldReadback::AddPasses(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef customData,
    int32 capacity, uint32 customStride, const TCHAR* profileName)
{
    ++Step;
    const auto bytes = Words() * 4u;
    for (int32 index = 0; index < Ring; ++index)
    {
        if (!bPending[index] || !Readbacks[index]->IsReady()) continue;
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
