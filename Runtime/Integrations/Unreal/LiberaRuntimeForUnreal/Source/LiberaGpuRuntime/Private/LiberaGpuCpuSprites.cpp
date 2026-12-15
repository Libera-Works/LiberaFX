// #151 fix 2b: CPU sprites through the GPU sprite chain (Gpu/LiberaGpuCpuSprites.h).
#include "Gpu/LiberaGpuCpuSprites.h"
#include "LiberaGpuState.h"
#include "GPUSceneWriter.h"
#include "PrimitiveSceneDesc.h"
#include "SceneInterface.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "liberafx/LbCpuSpriteGpu.h"
#include "liberafx/gpu/LbGpuPayload.h"

// The sprite timeline, uploaded once per writer.
struct FLiberaGpuCpuSpriteResources
{
    TRefCountPtr<FRDGPooledBuffer> Timeline;
};

FLiberaGpuCpuSprites::FLiberaGpuCpuSprites() = default;
FLiberaGpuCpuSprites::~FLiberaGpuCpuSprites() = default;

bool FLiberaGpuCpuSprites::Configure(const liberafx::draw::Draw& draw)
{
    Step.Reset();
    Resources.Reset();
    if (!draw.gpuRenderGraph || !draw.gpuRenderGraph->program) return false;
    const auto& graph = *draw.gpuRenderGraph->program;
    auto step = MakeShared<FLiberaGpuFlowStep, ESPMode::ThreadSafe>();
    step->Kind = TEXT("RenderSprite");
    step->Id = TEXT("cpu-sprite");
    step->bFrameBlend = draw.frameBlend;
    step->SortMode = static_cast<int32>(draw.sortMode);
    step->SortMethod = static_cast<int32>(draw.sortMethod);
    step->SortResolution = static_cast<int32>(draw.sortResolution);
    if (draw.bounds.mode == liberafx::draw::BoundsMode::Fixed)
    {
        step->bSortBox = true;
        step->SortBoxCenter = FVector(draw.bounds.center[0], draw.bounds.center[1], draw.bounds.center[2]);
        step->SortBoxExtent = FVector(draw.bounds.extent[0], draw.bounds.extent[1], draw.bounds.extent[2]);
    }
    step->RenderPacket = TArray<uint8>(graph.packet.data(), static_cast<int32>(graph.packet.size()));
    step->RenderStride = static_cast<int32>(graph.stride);
    step->RenderPositionSlot = graph.slots[0];
    step->RenderRightSlot = graph.slots[1];
    step->RenderUpSlot = graph.slots[2];
    step->RenderSizeSlot = graph.slots[3];
    step->RenderColorSlot = graph.slots[4];
    if (draw.spriteAnimation)
    {
        step->bSpriteAnimation = true;
        step->SpritePartCount = static_cast<int32>(draw.spriteAnimation->partCount);
        step->SpriteValues.Reserve(static_cast<int32>(draw.spriteAnimation->values.size()));
        for (const auto value : draw.spriteAnimation->values) step->SpriteValues.Add(static_cast<float>(value));
    }
    Step = step;
    Resources = MakeShared<FLiberaGpuCpuSpriteResources, ESPMode::ThreadSafe>();
    return true;
}

int32 FLiberaGpuCpuSprites::Parts() const
{
    return Step && Step->bSpriteAnimation ? FMath::Max(Step->SpritePartCount, 1) : 1;
}

namespace LiberaGpuCpuSpriteChain
{
// The chain on one frame's particles: Render Graph, sort, sprite instances (CPU flag). Fills instances (capacity
// instances, zero past the frame's) and returns the channels buffer (null without particles or a valid graph).
FRDGBufferRef Add(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FLiberaGpuCpuSpriteResources& resources,
    const FLiberaGpuCpuSpriteFrame& frame, int32 parts, FRDGBufferRef instances, FRDGBufferRef* drawnSlots)
{
    // Instances past this frame's particles stay all zero: the scene writer hides them.
    AddClearUAVFloatPass(graph, graph.CreateUAV(instances), 0.0f);
    const auto count = frame.Count;
    if (count <= 0) return nullptr;
    const auto particleBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteParticles"),
        sizeof(uint32) * liberafx::kLbCpuSpriteGpuParticleWords, count, frame.Particles.GetData(),
        frame.Particles.Num() * sizeof(uint32));
    const auto particles = graph.CreateSRV(particleBuffer);
    const auto customData = frame.Custom.IsEmpty() ? nullptr : graph.CreateSRV(CreateStructuredBuffer(graph,
        TEXT("LiberaGpu.CpuSpriteCustom"), sizeof(float), frame.Custom.Num(), frame.Custom.GetData(),
        frame.Custom.Num() * sizeof(float)));
    auto render = FLiberaGpuRenderView{};
    render.Step = &step;
    render.View = frame.View;
    render.Draw = frame.Draw;
    render.EffectToHost = frame.EffectToHost;
    render.HostOrigin = frame.HostOrigin;
    render.SizeScale = frame.SizeScale;
    render.Time = 0; // the CPU Render Graph's Time reads 0
    render.QualityTier = frame.QualityTier;
    render.Projection = frame.Projection;
    const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, GMaxRHIFeatureLevel,
        TEXT("LiberaCpuSprite"));
    if (!outputs) return nullptr;
    FVector4f rows[6];
    LiberaGpuInstanceRows(render, true, rows);
    auto sorted = false;
    const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, step, render.View, sorted);
    FRDGBufferRef timeline = nullptr;
    if (step.bSpriteAnimation && !step.SpriteValues.IsEmpty())
    {
        if (!resources.Timeline)
            resources.Timeline = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteTimeline"),
                16, step.SpriteValues.Num() / 4, step.SpriteValues.GetData(), step.SpriteValues.Num() * sizeof(float)));
        timeline = graph.RegisterExternalBuffer(resources.Timeline);
    }
    return AddLiberaGpuSpriteInstancesBuild(graph, timeline, step, particles, outputs, count, parts, rows, instances, order,
        sorted, true, drawnSlots);
}
}

bool FLiberaGpuCpuSprites::Write(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 capacity,
    TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame)
{
    check(IsInGameThread());
    if (!Step || !scene || !primitive || !primitive->GetSceneProxy() || capacity < InstanceCount(frame->Count) ||
        frame->Particles.Num() != frame->Count * int32(liberafx::kLbCpuSpriteGpuParticleWords))
        return false;
    auto step = Step.ToSharedRef();
    auto resources = Resources.ToSharedRef();
    const auto parts = Parts();
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [step, resources, frame, parts, capacity](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE))
            return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.CpuSprites");
        auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(capacity) * 4u),
            TEXT("LiberaGpu.CpuSpriteInstances"));
        FRDGBufferRef slots = nullptr;
        const auto extra = LiberaGpuCpuSpriteChain::Add(graph, *step, *resources, *frame, parts, instances, &slots);
        AddLiberaGpuInstanceSceneWrite(graph, params, instances, extra, capacity, frame->HostOrigin,
            frame->bParticleIndex ? slots : nullptr);
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    return true;
}

bool FLiberaGpuCpuSprites::ReadInstances(const FLiberaGpuCpuSpriteFrame& frame, TArray<float>& instances, TArray<float>& channels,
    TArray<uint32>& slots)
{
    check(IsInGameThread());
    instances.Reset();
    channels.Reset();
    slots.Reset();
    const auto count = InstanceCount(frame.Count);
    if (!Step || count <= 0 || frame.Particles.Num() != frame.Count * int32(liberafx::kLbCpuSpriteGpuParticleWords)) return false;
    auto ok = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuCpuSpritesRead)([&](FRHICommandListImmediate& commandList)
    {
        FRHIGPUBufferReadback instanceReadback(TEXT("LiberaGpu.CpuSpriteInstancesReadback"));
        FRHIGPUBufferReadback channelReadback(TEXT("LiberaGpu.CpuSpriteChannelsReadback"));
        FRHIGPUBufferReadback slotReadback(TEXT("LiberaGpu.CpuSpriteSlotsReadback"));
        FRDGBuilder graph(commandList);
        auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * 4u), TEXT("LiberaGpu.CpuSpriteInstances"));
        FRDGBufferRef drawn = nullptr;
        const auto extra = LiberaGpuCpuSpriteChain::Add(graph, *Step, *Resources, frame, Parts(), buffer, &drawn);
        if (!extra || !drawn) return;
        const auto bytes = uint32(count) * 64u;
        AddEnqueueCopyPass(graph, &instanceReadback, buffer, bytes);
        AddEnqueueCopyPass(graph, &channelReadback, extra, bytes);
        AddEnqueueCopyPass(graph, &slotReadback, drawn, uint32(count) * 4u);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, instanceReadback) || !WaitForLiberaGpuReadback(commandList, channelReadback) ||
            !WaitForLiberaGpuReadback(commandList, slotReadback)) return;
        if (const auto* data = static_cast<const float*>(instanceReadback.Lock(bytes)))
        {
            instances.Append(data, count * 16);
            instanceReadback.Unlock();
        }
        if (const auto* data = static_cast<const float*>(channelReadback.Lock(bytes)))
        {
            channels.Append(data, count * 16);
            channelReadback.Unlock();
        }
        if (const auto* data = static_cast<const uint32*>(slotReadback.Lock(uint32(count) * 4u)))
        {
            slots.Append(data, count);
            slotReadback.Unlock();
        }
        ok = instances.Num() == count * 16 && channels.Num() == count * 16 && slots.Num() == count;
    });
    FlushRenderingCommands();
    return ok;
}
