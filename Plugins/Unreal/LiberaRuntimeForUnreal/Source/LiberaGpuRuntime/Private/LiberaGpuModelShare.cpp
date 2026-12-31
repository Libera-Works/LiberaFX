#include "Gpu/LiberaGpuModelShare.h"
#include "LiberaGpuAsyncReadback.h"
#include "RenderGraphUtils.h"

struct FLiberaGpuMirrorWatch::FReadback
{
    FLiberaGpuAsyncBufferReadback Copy;
    bool bPending = false;
};

FLiberaGpuMirrorWatch::FLiberaGpuMirrorWatch() = default;
FLiberaGpuMirrorWatch::~FLiberaGpuMirrorWatch() = default;

FRDGBufferRef FLiberaGpuMirrorWatch::Look(FRDGBuilder& graph)
{
    check(IsInRenderingThread());
    if (bFound.load(std::memory_order_relaxed)) return nullptr;
    if (!Readback) Readback = MakeUnique<FReadback>();
    if (Readback->bPending)
    {
        if (!Readback->Copy.IsReady()) return nullptr;
        if (const auto* word = static_cast<const uint32*>(Readback->Copy.Get().Lock(sizeof(uint32))))
        {
            if (*word != 0) bFound.store(true, std::memory_order_relaxed);
            Readback->Copy.Get().Unlock();
        }
        Readback->bPending = false;
        if (bFound.load(std::memory_order_relaxed)) return nullptr;
    }
    const auto word = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("LiberaGpu.MirroredModel"));
    AddClearUAVPass(graph, graph.CreateUAV(word), 0u);
    return word;
}

void FLiberaGpuMirrorWatch::Ask(FRDGBuilder& graph, FRDGBufferRef word)
{
    Readback->Copy.Enqueue(graph, word, sizeof(uint32), TEXT("LiberaGpu.MirroredModelReadback"));
    Readback->bPending = true;
}
