// Particle Field (#120): the GPU gather of a program's particleFields entries (Core reads them) + async readback.
#include "LiberaGpuParticleFieldReadback.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuWork.h"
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
    int32 capacity, uint32 particleLayout, uint32 customStride, const TCHAR* profileName)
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
    auto input = liberafx::gpu_work::FieldGatherInput{};
    input.particles = FMath::Min(uint32(capacity), MaxParticles);
    input.words = Words();
    input.particleLayout = particleLayout;
    input.channel = uint32(Gather.Channel);
    input.customStride = customStride;
    input.customOffset = uint32(Gather.CustomOffset);
    input.customWidth = uint32(Gather.CustomWidth);
    for (int32 axis = 0; axis < 3; ++axis) input.dims[axis] = uint32(Gather.Dims[axis]);
    input.cell = float(Gather.Cell);
    FMemory::Memcpy(input.gridRows, rows, sizeof(rows));
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto grid = liberafx::gpu_work::addFieldGather(builder, input, 0, 1);
    const auto cells = AddLiberaGpuWork(graph, builder.view(), {{particles, nullptr}, {customData, nullptr}}, nullptr, profileName)[grid];

    AddEnqueueCopyPass(graph, Readbacks[free].Get(), cells, bytes);
    Enqueued[free] = Step;
    bPending[free] = true;
}
