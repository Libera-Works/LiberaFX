// #88: a CPU particle topology frame on the GPU topology kernels (docs/design/topology-backend.md).
#include "Gpu/LiberaGpuTopologyCompute.h"
#include "LiberaGpuWork.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"

struct FLiberaGpuTopologyCompute::FState
{
    TRefCountPtr<FRDGPooledBuffer> History, Meta;
    TArray<uint32> Counters;
    TArray<float> Points;
    bool bOk = false;
};

namespace
{
bool WaitForReadback(FRHICommandListImmediate& commandList, FRHIGPUBufferReadback& readback)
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
        if (FPlatformTime::Seconds() >= deadline) return false;
        FPlatformProcess::SleepNoStats(0.0005f);
    }
    return true;
}

struct FFrameCopy
{
    LiberaTopologyComputeConstants Constants{};
    float PointRows[12]{};
    TArray<LiberaTopologyComputeParticle> Particles;
    TArray<LiberaTopologyComputeDispatch> Dispatches;
    uint32 HistoryCount = 1, MetaCount = 1, PointCount = 3, SegmentCount = 1, CounterCount = 16;
    bool bKeepState = false;
};
}

FLiberaGpuTopologyCompute::FLiberaGpuTopologyCompute() : State(MakeShared<FState, ESPMode::ThreadSafe>()) {}

FLiberaGpuTopologyCompute::~FLiberaGpuTopologyCompute()
{
    // The pooled buffers are released on the render thread after any command still using them.
    ENQUEUE_RENDER_COMMAND(LiberaGpuTopologyComputeRelease)([State = MoveTemp(State)](FRHICommandListImmediate&) mutable { State.Reset(); });
}

bool FLiberaGpuTopologyCompute::IsAvailable()
{
    return !GUsingNullRHI && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
}

LiberaResult FLiberaGpuTopologyCompute::Run(const LiberaTopologyComputeFrame& Frame, LiberaTopologyComputeReadback& Readback)
{
    if (!IsAvailable()) return LIBERA_NOT_READY;
    if (Frame.structSize < sizeof(LiberaTopologyComputeFrame) || Frame.version != LIBERA_TOPOLOGY_COMPUTE_VERSION ||
        Frame.particleCount != Frame.constants.capacity || (Frame.particleCount && !Frame.particles))
        return LIBERA_INVALID_ARGUMENT;
    auto copy = MakeShared<FFrameCopy, ESPMode::ThreadSafe>();
    copy->Constants = Frame.constants;
    FMemory::Memcpy(copy->PointRows, Frame.pointRows, sizeof(copy->PointRows));
    copy->Particles.Append(Frame.particles, int32(Frame.particleCount));
    copy->Dispatches.Append(Frame.dispatches, int32(Frame.dispatchCount));
    copy->HistoryCount = FMath::Max(Frame.historyCount, 1u);
    copy->MetaCount = FMath::Max(Frame.metaCount, 1u);
    copy->PointCount = FMath::Max(Frame.pointCount, 3u);
    copy->SegmentCount = FMath::Max(Frame.segmentCount, 1u);
    copy->CounterCount = FMath::Max(Frame.counterCount, 16u);
    copy->bKeepState = Frame.keepState != 0;
    auto state = State;
    state->bOk = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTopologyCompute)([state, copy](FRHICommandListImmediate& commandList)
    {
        FRDGBuilder graph(commandList);
        const auto persistent = [&](TRefCountPtr<FRDGPooledBuffer>& stored, uint32 count, const TCHAR* name)
        {
            if (copy->bKeepState && stored && stored->Desc.NumElements == count) return graph.RegisterExternalBuffer(stored);
            auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, count), name);
            AddClearUAVPass(graph, graph.CreateUAV(buffer), 0u);
            stored = graph.ConvertToExternalBuffer(buffer);
            return buffer;
        };
        if (copy->Particles.IsEmpty()) copy->Particles.AddZeroed(); // a buffer needs one element
        // The shader reads rows of 16 bytes (#394): with the stride of a whole particle it reads the wrong ones and finds no particle.
        constexpr auto row = sizeof(FVector4f);
        static_assert(sizeof(LiberaTopologyComputeParticle) % row == 0);
        auto particles = CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologyComputeParticles"),
            row, copy->Particles.Num() * uint32(sizeof(LiberaTopologyComputeParticle) / row), copy->Particles.GetData(),
            copy->Particles.Num() * sizeof(LiberaTopologyComputeParticle));
        auto history = persistent(state->History, copy->HistoryCount, TEXT("LiberaGpu.TopologyComputeHistory"));
        auto meta = persistent(state->Meta, copy->MetaCount, TEXT("LiberaGpu.TopologyComputeMeta"));
        auto points = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, copy->PointCount), TEXT("LiberaGpu.TopologyComputePoints"));
        auto segments = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, copy->SegmentCount), TEXT("LiberaGpu.TopologyComputeSegments"));
        auto counters = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, copy->CounterCount), TEXT("LiberaGpu.TopologyComputeCounters"));
        AddClearUAVPass(graph, graph.CreateUAV(counters), 0u);
        auto pointRows = CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologyComputePointRows"), sizeof(FVector4f), 3,
            copy->PointRows, sizeof(copy->PointRows));
        auto frame = LiberaTopologyComputeFrame{};
        frame.constants = copy->Constants;
        frame.dispatches = copy->Dispatches.GetData();
        frame.dispatchCount = uint32(copy->Dispatches.Num());
        static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
        builder.reset();
        // #277: the points show the same particles.
        liberafx::gpu_work::addTopologyFrame(builder, frame, {0, 0, 1, 2, 3, 4, 5, 6});
        AddLiberaGpuWork(graph, builder.view(), {{particles, nullptr}, {pointRows, nullptr}, {history, nullptr}, {meta, nullptr}, {points, nullptr},
            {segments, nullptr}, {counters, nullptr}}, nullptr, TEXT("LiberaTopologyCompute"));
        FRHIGPUBufferReadback counterReadback(TEXT("LiberaGpu.TopologyComputeCounters"));
        FRHIGPUBufferReadback pointReadback(TEXT("LiberaGpu.TopologyComputePointsReadback"));
        AddEnqueueCopyPass(graph, &counterReadback, counters, 4);
        AddEnqueueCopyPass(graph, &pointReadback, points, copy->PointCount * 16);
        graph.Execute();
        if (!WaitForReadback(commandList, counterReadback) || !WaitForReadback(commandList, pointReadback)) return;
        auto used = 0u;
        if (const auto* data = static_cast<const uint32*>(counterReadback.Lock(4))) used = *data;
        counterReadback.Unlock();
        state->Counters.SetNumZeroed(1);
        state->Counters[0] = used;
        const auto floats = FMath::Min<uint64>(uint64(used) * 12u, uint64(copy->PointCount) * 4u);
        state->Points.SetNumUninitialized(int32(floats));
        if (floats)
        {
            if (const auto* data = pointReadback.Lock(uint32(floats * 4))) FMemory::Memcpy(state->Points.GetData(), data, floats * 4);
            pointReadback.Unlock();
        }
        state->bOk = true;
    });
    FlushRenderingCommands();
    if (!state->bOk) return LIBERA_INTERNAL_ERROR;
    Readback = {};
    Readback.structSize = sizeof(Readback);
    Readback.counterCount = uint32(state->Counters.Num());
    Readback.counters = state->Counters.GetData();
    Readback.points = state->Points.GetData();
    Readback.pointFloats = uint64(state->Points.Num());
    return LIBERA_OK;
}
