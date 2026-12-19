#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CustomResourcePool.h"
#include "Misc/CoreDelegates.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RHICommandList.h"

namespace LiberaTestFrame
{
    // What the engine does on the render thread between two frames. One RunTest is one engine frame, however many frames a
    // test plays in it, and the RHI lets go of memory only when a frame ends: a frame's GPU profiler events (16 KB a piece,
    // several for every render graph; GpuPoolScope.Timings used up the machine with them) and memory that LLM does not track,
    // by the engine's source the upload pages that wait for the frame fence (ThreadProvider: 25 GB). FlushRenderingCommands
    // alone frees neither. Call this once after every played frame; it also waits for the render thread.
    inline void End()
    {
        ENQUEUE_RENDER_COMMAND(LiberaTestFrameEnd)([](FRHICommandListImmediate& commands)
        {
            GRenderTargetPool.TickPoolElements();
            FRDGBuilder::TickPoolElements();
            ICustomResourcePool::TickPoolElements(commands);
            FCoreDelegates::OnEndFrameRT.Broadcast();
            commands.EndFrame();
        });
        FlushRenderingCommands();
    }
}
#endif
