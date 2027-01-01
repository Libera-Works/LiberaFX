// See LiberaGpuCopies.h.
#include "LiberaGpuCopies.h"
#include "LiberaGpuAsyncReadback.h"
#include "RenderingThread.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include <atomic>

namespace LiberaGpuCopies
{
struct FCopy
{
    FLiberaGpuAsyncBufferReadback Readback; // keeps its staging buffer for the next copy
    uint32 Tag = 0, Bytes = 0;              // Tag 0: free
};
static TArray<TUniquePtr<FCopy>> Copies; // render thread only
static std::atomic<int32> Lose{0};
static std::atomic<bool> Collecting{false}; // a command for it waits already: many effects ask in a frame

void Enqueue(FRDGBuilder& graph, FRDGBufferRef source, uint32 bytes, uint32 tag)
{
    check(IsInRenderingThread() && tag != 0);
    const auto* known = Copies.FindByPredicate([](const auto& item) { return item->Tag == 0; });
    auto& copy = known ? **known : *Copies.Add_GetRef(MakeUnique<FCopy>());
    copy.Tag = tag;
    copy.Bytes = bytes;
    copy.Readback.Enqueue(graph, source, bytes, TEXT("LiberaGpu.Readback"));
}

static void Give()
{
    for (const auto& copy : Copies)
    {
        if (copy->Tag == 0 || !copy->Readback.IsReady()) continue;
        auto& readback = copy->Readback.Get();
        const auto* bytes = readback.Lock(copy->Bytes);
        const auto lost = !bytes || (Lose.load() > 0 && Lose.fetch_sub(1) > 0);
        liberafx::gpu::loneReadbacks()->give(copy->Tag, lost ? nullptr : bytes, lost ? 0 : copy->Bytes);
        readback.Unlock();
        copy->Tag = 0;
    }
}

void Collect()
{
    check(IsInGameThread());
    if (Collecting.exchange(true)) return;
    ENQUEUE_RENDER_COMMAND(LiberaGpuGiveCopies)([](FRHICommandListImmediate&)
    {
        Collecting.store(false);
        Give();
    });
}

void Shutdown()
{
    for (const auto& copy : Copies)
        if (copy->Tag != 0) liberafx::gpu::loneReadbacks()->give(copy->Tag, nullptr, 0);
    Copies.Empty();
}

void LoseNext(int32 count) { Lose.store(count); }
}
