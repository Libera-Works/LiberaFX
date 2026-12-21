#pragma once
#include "CoreMinimal.h"
#include "LiberaGpuEffectAsset.h"
#include "RenderGraphBuilder.h"
#include "RHIGPUReadback.h"
#include <array>
#include <atomic>

// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect
// Libera Fluids. While a Field takes the tags, the simulation runs its FieldGrid kernel once a frame
// into the Divergence scratch (free between steps) and queues an asynchronous copy of the first
// CellCount float4s; a ring of three readbacks is polled on later frames and never waited for.
// The domain-to-effect matrix of the frame travels with its grid.
struct FLiberaGpuFluidFieldReadback
{
    static constexpr int32 Ring = 3;

    FLiberaGpuFluidField Source;
    std::atomic<bool> bEnabled{false}; // game thread: a Field collected these tags in the last advance
    // Render thread only.
    TUniquePtr<FRHIGPUBufferReadback> Readbacks[Ring];
    std::array<double, 16> Matrices[Ring] = {};
    uint32 Enqueued[Ring] = {};
    bool bPending[Ring] = {};
    uint32 Step = 0;
    // Shared with the game thread under Lock.
    FCriticalSection Lock;
    TArray<float> Cells;
    std::array<double, 16> DomainToEffect = {};
    int32 LatencySteps = 0;
    bool bFresh = false;

    uint32 Bytes() const { return uint32(Source.CellCount()) * 16u; }

    // Render thread, once a frame after the simulation steps: takes finished readbacks and returns a
    // free ring slot when a Field collects these tags, or -1 (nothing to do, or every readback in flight).
    int32 BeginStep();
    // Queues the copy of the reduced grid (domainToEffect: row-major, translation at 3, 7, 11).
    void Enqueue(FRDGBuilder& graph, int32 free, FRDGBufferRef grid, const std::array<double, 16>& domainToEffect);
    // Game thread: the newest grid, once.
    bool Consume(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latency);
};
