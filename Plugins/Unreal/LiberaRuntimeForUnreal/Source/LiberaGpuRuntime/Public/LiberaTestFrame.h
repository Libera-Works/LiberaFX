#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CustomResourcePool.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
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

    // #299: End, and the GPU has finished the frame too. For a test that plays a fixed number of frames and then asks what was
    // read back: 40 frames take 50 ms, another engine's work on the same GPU can hold ours up for longer, and the runtime
    // rightly never waits for a readback, so nothing had arrived.
    inline void EndAndWaitForGpu()
    {
        ENQUEUE_RENDER_COMMAND(LiberaTestFrameGpu)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
        End();
    }

    // The timing tests (GpuPoolScope.Timings, GpuChildren.Timings, Benchmark.*) play every case in every run, with a few frames:
    // enough for their checks and counts. run-ue-tests.py --timings passes -LiberaTimings: the steady state, and milliseconds.
    inline bool FullTimings() { return FParse::Param(FCommandLine::Get(), TEXT("LiberaTimings")); }
}
#endif
