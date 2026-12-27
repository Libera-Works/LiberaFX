#pragma once
#include "CoreMinimal.h"
#include "LiberaGpuEffectAsset.h"
#include "liberafx/engine/Fields/LbFluidGridShare.h"
#include "liberafx/engine/Fields/LbFluidReadback.h"
#include "RenderGraphBuilder.h"
#include "RHIGPUReadback.h"
#include <array>
#include <atomic>

// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect
// Libera Fluids. While a Field takes the tags, the simulation runs its FieldGrid kernel once a frame
// into the Divergence scratch (free between steps). GPU readers copy it on the GPU (#455,
// liberafx::gpu::FluidGridShare). For readers on the CPU an asynchronous copy of the first CellCount
// float4s is queued and polled on later frames; Core counts those on their way and keeps the newest
// (LbFluidReadback.h).
struct FLiberaGpuFluidFieldReadback
{
    explicit FLiberaGpuFluidFieldReadback(const FLiberaGpuFluidField& source) : Source(source), Copies(uint32(source.CellCount())) {}

    const FLiberaGpuFluidField Source;
    liberafx::gpu::FluidReadback Copies;
    // Game thread: who read this fluid in the last advance (kLbFluidReadBy...), and the name of its grid on the GPU.
    std::atomic<uint32> Readers{0}, GridId{0};
    std::atomic<int32> GridsMade{0}; // tests: grids made on the GPU
    // Render thread only.
    TUniquePtr<FRHIGPUBufferReadback> Readbacks[liberafx::gpu::kLbFluidReadbackSlots];
    // Set after the dispatch that Play() queues to fill the textures (#590). The effect has not placed the fluid then, and Readers may
    // already be those of the first frame, because the game thread is ahead: a grid of it would stand at the spawn placement.
    bool bStarted = false;

    // Tests: how many of the next read-backs of all fluids come back empty.
    static inline std::atomic<int32> LoseNext{0};

    ~FLiberaGpuFluidFieldReadback() { RemoveGrid(); }

    // Render thread, before the fluid steps: keeps the grid of the frame before for readers that need it.
    void BeginGrid(FRDGBuilder& graph);
    // Render thread, after FieldGridGpu wrote the grid: the readers of every effect find it.
    void GridMade(FRDGBuilder& graph, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect);
    // Any thread: the fluid stopped, nobody finds its grid any more.
    void RemoveGrid();
    // Render thread: nobody finds its grid until it steps again, on the GPU or on the CPU.
    void ForgetGrid();

    uint32 Bytes() const { return uint32(Source.CellCount()) * 16u; }
    // Render thread: who gets the grid of this dispatch (kLbFluidReadBy...).
    uint32 GridReaders() const { return bStarted ? Readers.load() : 0u; }
    bool ReadByGpu() const { return (GridReaders() & liberafx::gpu::kLbFluidReadByGpu) != 0; }

    // Render thread, once a frame: takes the readbacks that are there.
    void TakeArrived();
    // Queues the copy of the reduced grid into a slot of Copies.begin().
    void Enqueue(FRDGBuilder& graph, int32 slot, FRDGBufferRef grid);
    // The read-back of that slot, for a copy that the caller queues now.
    FRHIGPUBufferReadback* Take(int32 slot);
    // Game thread: the newest grid, once.
    bool Consume(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latency);
};

// Render thread: a reader's World Field words as a buffer, with the fluid grids that it reads copied behind them.
// wordCount: the words of the whole buffer. uploaded: the words that come from the CPU (0: all). bLate: the reader is a fluid in a
// loop, which takes the grids of the frame before.
FRDGBufferRef AddLiberaGpuWorldFieldWords(FRDGBuilder& graph, const TArray<uint32>* words, uint32 uploaded, bool bLate,
    const TCHAR* name, uint32& wordCount);
