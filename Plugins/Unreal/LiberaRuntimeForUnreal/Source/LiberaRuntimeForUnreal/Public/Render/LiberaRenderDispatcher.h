#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Host/LbRenderQueue.h"
#include <atomic>

class FRHICommandListImmediate;

// Engine-owned render resources, never UObject loading or graph traversal on RT.
class LIBERARUNTIMEFORUNREAL_API ILiberaRenderBackend
{
public:
    virtual ~ILiberaRenderBackend() = default;
    virtual bool Submit(FRHICommandListImmediate& commands, liberafx::RenderBatch batch) = 0;
};

class LIBERARUNTIMEFORUNREAL_API FLiberaRenderSubmission final
{
public:
    auto GetResult() const -> liberafx::RenderResult { return result.load(std::memory_order_acquire); }

private:
    friend class FLiberaRenderDispatcher;
    std::atomic<liberafx::RenderResult> result{liberafx::RenderResult::NotReady};
};

class LIBERARUNTIMEFORUNREAL_API FLiberaRenderDispatcher final
{
public:
    // GT snapshots borrowed buffers before releasing the Core queue. Completion
    // means backend submission on RT, not GPU completion. No global render flush.
    static auto Submit(liberafx::RenderQueue& queue,
        TSharedRef<ILiberaRenderBackend, ESPMode::ThreadSafe> backend,
        TSharedPtr<FLiberaRenderSubmission, ESPMode::ThreadSafe>& submission,
        uint64 maximumSnapshotBytes = 16 * 1024 * 1024) -> liberafx::RenderResult;
};
