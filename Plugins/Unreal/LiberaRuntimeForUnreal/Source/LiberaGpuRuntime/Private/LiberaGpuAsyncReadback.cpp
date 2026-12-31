// #306: the copy passes of TLiberaGpuAsyncReadback.
#include "LiberaGpuAsyncReadback.h"
#include "LiberaGpuState.h"
#include "RenderGraphUtils.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuReadbackBufferPass, )
    RDG_BUFFER_ACCESS(Source, ERHIAccess::CopySrc)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuReadbackTexturePass, )
    RDG_TEXTURE_ACCESS(Source, ERHIAccess::CopySrc)
END_SHADER_PARAMETER_STRUCT()

template <typename TReadback>
auto TLiberaGpuAsyncReadback<TReadback>::Begin(FRDGBuilder& graph, const TCHAR* name) -> FState*
{
    check(IsInRenderingThread());
    if (!State) State = MakeShared<FState, ESPMode::ThreadSafe>(name);
    else checkf(IsReady(), TEXT("%s: queued again while its last copy is in flight."), name);
    State->bRecorded.store(false, std::memory_order_relaxed);
    // A pass's captures are never destroyed, so the graph owns the reference.
    return &graph.AllocObject<TSharedRef<FState, ESPMode::ThreadSafe>>(State.ToSharedRef())->Get();
}

template <>
void FLiberaGpuAsyncBufferReadback::Enqueue(FRDGBuilder& graph, FRDGBufferRef source, uint32 bytes, const TCHAR* name)
{
    auto* state = Begin(graph, name);
    auto* parameters = graph.AllocParameters<FLiberaGpuReadbackBufferPass>();
    parameters->Source = source;
    graph.AddPass(RDG_EVENT_NAME("EnqueueCopy(%s)", source->Name), parameters, ERDGPassFlags::Readback,
        [state, source, bytes](FRDGAsyncTask, FRHICommandList& commands)
    {
        state->Readback.EnqueueCopy(commands, source->GetRHI(), bytes);
        state->bRecorded.store(true, std::memory_order_release);
    });
}

template <>
void FLiberaGpuAsyncTextureReadback::Enqueue(FRDGBuilder& graph, FRDGTextureRef source, const TCHAR* name)
{
    auto* state = Begin(graph, name);
    auto* parameters = graph.AllocParameters<FLiberaGpuReadbackTexturePass>();
    parameters->Source = source;
    graph.AddPass(RDG_EVENT_NAME("EnqueueCopy(%s)", source->Name), parameters, ERDGPassFlags::Readback,
        [state, source](FRDGAsyncTask, FRHICommandList& commands)
    {
        state->Readback.EnqueueCopy(commands, source->GetRHI());
        state->bRecorded.store(true, std::memory_order_release);
    });
}

bool WaitForLiberaGpuReadback(FRHICommandListImmediate& commandList, FRHIGPUMemoryReadback& readback)
{
    if (RHIGetInterfaceType() != ERHIInterfaceType::D3D12)
    {
        readback.Wait(commandList, readback.GetLastCopyGPUMask());
        return true;
    }
    // The D3D12 fence can exist before its command list has been submitted.
    commandList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!readback.IsReady())
    {
        if (FPlatformTime::Seconds() >= deadline)
        {
            return false;
        }
        FPlatformProcess::SleepNoStats(0.001f);
    }
    return true;
}
