#pragma once

#include "liberafx/LbCpuRibbonOwner.h"
#include "liberafx/platform/LbRenderQueue.h"

namespace liberafx::topology {

struct CpuRibbonQueueStorage final {
    RenderVertex* vertices = nullptr;
    std::size_t vertexCapacity = 0;
    std::uint32_t* indices = nullptr;
    std::size_t indexCapacity = 0;
};

struct CpuRibbonQueueResult final {
    Result owner = Result::NotReady;
    RenderResult queue = RenderResult::NotReady;
};

// Convert a validated packet to one indexed triangle command and invoke the
// RenderQueue submit callback synchronously on the owner thread. Both Single
// and Cross consume the owner's shared packet; Cross includes both strips in
// the same indexed command. Storage must fit the selected mode. DrawCommand's
// material, texture, transform, tint, blend, sorting and depth settings come
// explicitly from the caller. Its geometry/pointer/count fields are replaced.
// Each returned status must be checked. On an empty packet the callback
// receives a zero-command batch and must clear any previous adapter geometry.
//
// The storage must be distinct from all other inputs, and the callback must
// consume or copy before returning. The written vertex/index spans are
// checked for alignment and against each other, the packet arrays and the
// DrawCommand before any copy; other aliases (including callback context)
// remain the caller's responsibility. Rejected callbacks must not partially
// submit or retain buffers. The temporary RenderQueue is discarded on any
// rejection: callers must not reuse a rejected queue to submit a stale epoch.
// This only provides a synchronous CPU boundary. It does NOT make queued
// engine/GPU work cancelable, retain epoch validation through another thread,
// retire old buffers, or submit to Unity/Unreal/Godot. Those are adapter duties.
LIBRA_RUNTIME_CORE_API CpuRibbonQueueResult submitCpuRibbonQueue(
    CpuRibbonOwner& owner, const DrawCommand& draw, CpuRibbonQueueStorage storage,
    SubmitRenderBatch submit, void* context) noexcept;
LIBRA_RUNTIME_CORE_API CpuRibbonQueueResult submitCpuRibbonQueue(
    CpuRibbonLifetime& lifetime, const DrawCommand& draw, CpuRibbonQueueStorage storage,
    SubmitRenderBatch submit, void* context) noexcept;
LIBRA_RUNTIME_CORE_API CpuRibbonQueueResult submitCpuRibbonQueue(
    CpuRibbonAttachment& attachment, const DrawCommand& draw, CpuRibbonQueueStorage storage,
    SubmitRenderBatch submit, void* context) noexcept;

}
