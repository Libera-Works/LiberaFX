#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Fields/LbFluidGridShare.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include "RenderGraphBuilder.h"
#include <array>
#include <atomic>

// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect Libera Fluids. While a Field takes the tags, the
// simulation runs its FieldGrid kernel once a frame into the Divergence scratch (free between steps). GPU readers copy it on the GPU (#455,
// liberafx::gpu::FluidGridShare); the CPU gets it as a source of Core's (LiberaGpuEffectRuntimeSources.cpp).
struct LIBERAGPURUNTIME_API FLiberaGpuFluidField
{
    FLiberaGpuFluidField(std::shared_ptr<liberafx::gpu::GpuSource> source, std::shared_ptr<const liberafx::gpu_payload::FluidField> desc)
        : Source(MoveTemp(source)), Desc(MoveTemp(desc)) {}
    // Null: a fluid without tags.
    static TUniquePtr<FLiberaGpuFluidField> Make(const std::shared_ptr<const liberafx::gpu_payload::FluidField>& desc);
    ~FLiberaGpuFluidField() { RemoveGrid(); }

    const std::shared_ptr<liberafx::gpu::GpuSource> Source;
    const std::shared_ptr<const liberafx::gpu_payload::FluidField> Desc; // of the package
    std::atomic<int32> GridsMade{0}; // tests: grids made on the GPU
    // Render thread. Set after the dispatch that Play() queues to fill the textures (#590). The effect has not placed the fluid then, and it may
    // already have the readers of the first frame, because the game thread is ahead: a grid of it would stand at the spawn placement.
    bool bStarted = false;

    // Render thread, before the fluid steps: keeps the grid of the frame before for readers that need it.
    void BeginGrid(FRDGBuilder& graph);
    // Render thread, after FieldGridGpu wrote the grid: the readers of every effect find it.
    void GridMade(FRDGBuilder& graph, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect);
    // Any thread: nobody finds its grid any more until it steps again.
    void RemoveGrid();

    bool ReadByGpu() const { return bStarted && (Source->readers() & liberafx::gpu::kLbFluidReadByGpu) != 0; }
    // Render thread, once a step: the tag of the copy for the CPU, or 0.
    uint32 Ask(const std::array<double, 16>& domainToEffect) { return bStarted ? Source->ask(domainToEffect) : 0u; }
};

// Render thread: a reader's World Field words as a buffer, with the fluid grids that it reads copied behind them.
// wordCount: the words of the whole buffer. uploaded: the words that come from the CPU (0: all). bLate: the reader is a fluid in a
// loop, which takes the grids of the frame before.
FRDGBufferRef AddLiberaGpuWorldFieldWords(FRDGBuilder& graph, TConstArrayView<uint32> words, uint32 uploaded, bool bLate,
    const TCHAR* name, uint32& wordCount);
