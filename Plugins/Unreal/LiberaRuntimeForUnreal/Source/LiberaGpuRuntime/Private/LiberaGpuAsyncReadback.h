#pragma once
// #306: a GPU download queued in a scene renderer's graph (CPU sprite bounds, CPU scene depth).
#include "RHIGPUReadback.h"
#include "RenderGraphBuilder.h"

#include <atomic>

// FRHIGPUMemoryReadback::IsReady() answers for the last copy that was recorded, and AddEnqueueCopyPass records its copy
// when the pass runs: in a graph that executes in parallel (the scene renderer's) on a worker, possibly after Execute()
// returned. Until then IsReady() is still true from the copy before. Taking that for the new copy reads old data and
// queues the readback a second time; two workers then write its fence at once and the editor stops with "Assertion
// failed: IsCompleted()" (the fence event one of them made is destroyed before it was signalled).
// This readback is ready only when the copy queued last was recorded and the GPU finished it. Render thread only.
template <typename TReadback>
class TLiberaGpuAsyncReadback
{
public:
    void Enqueue(FRDGBuilder& graph, FRDGBufferRef source, uint32 bytes, const TCHAR* name);
    void Enqueue(FRDGBuilder& graph, FRDGTextureRef source, const TCHAR* name);

    bool IsReady() const { return State && State->bRecorded.load(std::memory_order_acquire) && State->Readback.IsReady(); }
    // The finished copy (only after IsReady).
    TReadback& Get() { return State->Readback; }

private:
    struct FState
    {
        explicit FState(const TCHAR* name) : Readback(name) {}
        TReadback Readback;
        std::atomic<bool> bRecorded{false};
    };
    // Starts a new copy; the graph holds the state until its last task ended, so the owner may go away before that.
    FState* Begin(FRDGBuilder& graph, const TCHAR* name);
    TSharedPtr<FState, ESPMode::ThreadSafe> State;
};

using FLiberaGpuAsyncBufferReadback = TLiberaGpuAsyncReadback<FRHIGPUBufferReadback>;
using FLiberaGpuAsyncTextureReadback = TLiberaGpuAsyncReadback<FRHIGPUTextureReadback>;

// Defined in LiberaGpuAsyncReadback.cpp; the other two pairings do not exist.
template <> LIBERAGPURUNTIME_API void FLiberaGpuAsyncBufferReadback::Enqueue(FRDGBuilder& graph, FRDGBufferRef source, uint32 bytes, const TCHAR* name);
template <> LIBERAGPURUNTIME_API void FLiberaGpuAsyncTextureReadback::Enqueue(FRDGBuilder& graph, FRDGTextureRef source, const TCHAR* name);
