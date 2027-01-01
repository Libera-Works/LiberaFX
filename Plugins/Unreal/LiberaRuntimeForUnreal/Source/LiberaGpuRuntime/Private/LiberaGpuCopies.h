// The read-backs of the work lists (docs/design/foundation-2.md section 2.2): one list for the device. A copy is queued with the tag that Core gave
// it, and a few frames later its bytes go back to Core with that tag; what they are for only Core knows.
#pragma once
#include "RenderGraphBuilder.h"

namespace LiberaGpuCopies
{
// Render thread: copies the first `bytes` of `source` where the graph is now.
void Enqueue(FRDGBuilder& graph, FRDGBufferRef source, uint32 bytes, uint32 tag);
// Game thread, by everyone who asks for copies, in each of its frames: the render thread gives Core what has arrived. Never waits. Not hung on the
// frames of the engine: an effect may be advanced outside of them.
void Collect();
// Render thread, before the module goes: what is on its way is lost.
void Shutdown();
// Tests: how many of the next copies arrive empty.
LIBERAGPURUNTIME_API void LoseNext(int32 count);
}
