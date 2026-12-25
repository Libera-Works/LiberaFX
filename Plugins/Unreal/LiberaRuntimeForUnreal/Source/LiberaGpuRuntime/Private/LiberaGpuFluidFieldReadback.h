#pragma once
#include "CoreMinimal.h"
#include "LiberaGpuEffectAsset.h"
#include "liberafx/engine/Fields/LbFluidGridShare.h"
#include "RenderGraphBuilder.h"
#include "RHIGPUReadback.h"
#include <array>
#include <atomic>

// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect
// Libera Fluids. While a Field takes the tags, the simulation runs its FieldGrid kernel once a frame
// into the Divergence scratch (free between steps). GPU readers copy it on the GPU (#455,
// liberafx::gpu::FluidGridShare). For readers on the CPU an asynchronous copy of the first CellCount
// float4s is queued; a ring of three readbacks is polled on later frames and never waited for.
// The domain-to-effect matrix of the frame travels with its grid.
struct FLiberaGpuFluidFieldReadback
{
    static constexpr int32 Ring = 3;

    FLiberaGpuFluidField Source;
    // Game thread: who read this fluid in the last advance (kLbFluidReadBy...), and the name of its grid on the GPU.
    std::atomic<uint32> Readers{0}, GridId{0};
    std::atomic<int32> GridsMade{0}; // tests: grids made on the GPU
    // Render thread only.
    TUniquePtr<FRHIGPUBufferReadback> Readbacks[Ring];
    std::array<double, 16> Matrices[Ring] = {};
    uint32 Enqueued[Ring] = {};
    bool bPending[Ring] = {};
    bool bForgotten[Ring] = {}; // in flight, and of a fluid that has begun anew since
    uint32 Step = 0;
    bool bLost = false; // render thread: a read-back came back empty; a Flow Map, which stands still, is made again
    // Shared with the game thread under Lock.
    FCriticalSection Lock;
    TArray<float> Cells;
    std::array<double, 16> DomainToEffect = {};
    int32 LatencySteps = 0;
    bool bFresh = false;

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
    // Render thread: whether something on the GPU read this fluid in the last advance.
    bool ReadByGpu() const { return (Readers.load() & liberafx::gpu::kLbFluidReadByGpu) != 0; }

    // Render thread, once a frame after the simulation steps: takes finished readbacks and returns a
    // free ring slot when something on the CPU reads this fluid, or -1 (nothing to do, or every readback in flight).
    int32 BeginStep();
    // Queues the copy of the reduced grid (domainToEffect: row-major, translation at 3, 7, 11).
    void Enqueue(FRDGBuilder& graph, int32 free, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect);
    // Game thread: the newest grid, once.
    bool Consume(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latency);
};

// Render thread: a reader's World Field words as a buffer, with the fluid grids that it reads copied behind them.
// wordCount: the words of the whole buffer. uploaded: the words that come from the CPU (0: all). bLate: the reader is a fluid in a
// loop, which takes the grids of the frame before.
FRDGBufferRef AddLiberaGpuWorldFieldWords(FRDGBuilder& graph, const TArray<uint32>* words, uint32 uploaded, bool bLate,
    const TCHAR* name, uint32& wordCount);
