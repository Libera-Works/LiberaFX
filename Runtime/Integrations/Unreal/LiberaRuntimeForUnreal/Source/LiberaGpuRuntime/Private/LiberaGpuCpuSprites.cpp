// #151 fix 2b: CPU sprites through the GPU sprite chain (Gpu/LiberaGpuCpuSprites.h).
#include "Gpu/LiberaGpuCpuSprites.h"
#include "Async/ParallelFor.h"
#include "LiberaGpuState.h"
#include "LiberaGpuModelExpansion.h"
#include "GPUSceneWriter.h"
#include "PrimitiveSceneDesc.h"
#include "SceneInterface.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "liberafx/LbCpuSpriteGpu.h"
#include "liberafx/gpu/LbGpuPayload.h"

#include <atomic>

// The sprite timeline, uploaded once per writer.
struct FLiberaGpuCpuSpriteResources
{
    TRefCountPtr<FRDGPooledBuffer> Timeline;
};

// Auto bounds (cpu-particle-speed.md, "Bounds"): the instance downloads in flight, each with the CPU position box of
// the frame it drew, and how far the sprites reached past it. The render thread queues and reads the downloads; the
// game thread reads the margin.
struct FLiberaGpuCpuSpriteBounds
{
    static constexpr int32 kLbSlots = 2;
    TUniquePtr<FRHIGPUBufferReadback> Readbacks[kLbSlots];
    liberafx::CpuSpriteGpuBox Positions[kLbSlots];
    uint32 Instances[kLbSlots]{};
    bool bPending[kLbSlots]{};
    FVector MeshCentre = FVector::ZeroVector;
    FVector MeshExtent = FVector::ZeroVector;
    mutable FCriticalSection Lock;
    liberafx::CpuSpriteGpuReachTracker Reach;

    // Render thread: reads the finished downloads, then queues one of instances (count instances) when a slot is free.
    void Update(FRDGBuilder& graph, FRDGBufferRef instances, uint32 count, const FLiberaGpuCpuSpriteFrame& frame)
    {
        const double centre[3]{MeshCentre.X, MeshCentre.Y, MeshCentre.Z};
        const double extent[3]{MeshExtent.X, MeshExtent.Y, MeshExtent.Z};
        auto free = -1;
        for (auto slot = 0; slot < kLbSlots; ++slot)
        {
            if (bPending[slot] && Readbacks[slot]->IsReady())
            {
                const auto bytes = Instances[slot] * 64u;
                auto reach = -1.0;
                if (const auto* data = static_cast<const float*>(Readbacks[slot]->Lock(bytes)))
                {
                    // #265/#266: a big download (a batch of many effects' sprites) is measured in pieces of 8,192
                    // instances on the game's workers, one rule for every draw (one piece measures here). The reach is
                    // the largest of the pieces', the same bits as one pass.
                    static constexpr uint32 kLbReachPiece = 8192;
                    const auto pieces = int32((Instances[slot] + kLbReachPiece - 1) / kLbReachPiece);
                    if (pieces <= 1)
                        reach = liberafx::cpuSpriteGpuReach(data, Instances[slot], centre, extent, Positions[slot]);
                    else
                    {
                        TArray<double, TInlineAllocator<64>> reaches;
                        reaches.SetNumUninitialized(pieces);
                        const auto total = Instances[slot];
                        const auto& positions = Positions[slot];
                        ParallelFor(pieces, [&](int32 piece)
                        {
                            const auto first = uint32(piece) * kLbReachPiece;
                            reaches[piece] = liberafx::cpuSpriteGpuReach(data + SIZE_T(first) * 16,
                                FMath::Min(kLbReachPiece, total - first), centre, extent, positions);
                        });
                        for (const auto value : reaches) reach = FMath::Max(reach, value);
                    }
                    Readbacks[slot]->Unlock();
                }
                bPending[slot] = false;
                FScopeLock guard(&Lock);
                Reach.add(reach);
            }
            if (!bPending[slot] && free < 0) free = slot;
        }
        if (free < 0 || !frame.Positions.valid || count == 0) return; // every download in flight: skip, never wait
        if (!Readbacks[free]) Readbacks[free] = MakeUnique<FRHIGPUBufferReadback>(TEXT("LiberaGpu.CpuSpriteBoundsReadback"));
        AddEnqueueCopyPass(graph, Readbacks[free].Get(), instances, count * 64u);
        Positions[free] = frame.Positions;
        Instances[free] = count;
        bPending[free] = true;
        MeshCentre = frame.MeshCentre;
        MeshExtent = frame.MeshExtent;
    }
};

FLiberaGpuCpuSprites::FLiberaGpuCpuSprites() = default;
FLiberaGpuCpuSprites::~FLiberaGpuCpuSprites() = default;

bool FLiberaGpuCpuSprites::Configure(const liberafx::draw::Draw& draw)
{
    Step.Reset();
    Resources.Reset();
    Bounds.Reset();
    if (!draw.gpuRenderGraph || !draw.gpuRenderGraph->program) return false;
    const auto& graph = *draw.gpuRenderGraph->program;
    auto step = MakeShared<FLiberaGpuFlowStep, ESPMode::ThreadSafe>();
    step->Kind = TEXT("RenderSprite");
    step->Id = TEXT("cpu-sprite");
    // #285 stage 2: a CPU Model Renderer's chain writes model instances (slots: position, X, Y, Z axes, scale, colour).
    step->bModel = draw.kind == liberafx::draw::Kind::Model;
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
    if (step->bModel)
    {
        step->RenderZAxisSlot = graph.slots[3];
        step->RenderScaleSlot = graph.slots[4];
        step->RenderColorSlot = graph.slots[5];
    }
    else
    {
        step->RenderSizeSlot = graph.slots[3];
        step->RenderColorSlot = graph.slots[4];
    }
    if (draw.spriteAnimation)
    {
        step->bSpriteAnimation = true;
        step->SpritePartCount = static_cast<int32>(draw.spriteAnimation->partCount);
        step->SpriteValues.Reserve(static_cast<int32>(draw.spriteAnimation->values.size()));
        for (const auto value : draw.spriteAnimation->values) step->SpriteValues.Add(static_cast<float>(value));
    }
    Step = step;
    Resources = MakeShared<FLiberaGpuCpuSpriteResources, ESPMode::ThreadSafe>();
    Bounds = MakeShared<FLiberaGpuCpuSpriteBounds, ESPMode::ThreadSafe>();
    return true;
}

int32 FLiberaGpuCpuSprites::Parts() const
{
    return Step && Step->bSpriteAnimation ? FMath::Max(Step->SpritePartCount, 1) : 1;
}

bool FLiberaGpuCpuSpriteFrame::HasParticles() const
{
    const auto words = int32(liberafx::kLbCpuSpriteGpuParticleWords);
    if (Parts.IsEmpty()) return Particles.Num() == Count * words;
    auto count = 0;
    for (const auto& part : Parts)
    {
        if (!part || part->Particles.Num() != part->Count * words) return false;
        count += part->Count;
    }
    return count == Count;
}

namespace LiberaGpuCpuSpriteChain
{
// The chain on one frame's particles: Render Graph, sort, sprite instances (CPU flag) or (#285 stage 2) model instances.
// Fills instances (capacity instances, zero past the frame's) and returns whether it built them (false without particles
// or a valid graph); channels: a sprite's channels buffer (null for a model).
bool Add(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FLiberaGpuCpuSpriteResources& resources,
    const FLiberaGpuCpuSpriteFrame& frame, int32 parts, FRDGBufferRef instances, FRDGBufferRef* drawnSlots,
    FRDGBufferRef* channels)
{
    if (channels) *channels = nullptr;
    // Instances past this frame's particles stay all zero: the scene writer hides them.
    AddClearUAVFloatPass(graph, graph.CreateUAV(instances), 0.0f);
    const auto count = frame.Count;
    if (count <= 0) return false;
    const auto words = int32(liberafx::kLbCpuSpriteGpuParticleWords);
    FRDGBufferRef particleBuffer = nullptr, customBuffer = nullptr, segmentOfBuffer = nullptr;
    if (frame.Parts.IsEmpty())
    {
        particleBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteParticles"), sizeof(uint32) * words, count,
            frame.Particles.GetData(), SIZE_T(count) * words * sizeof(uint32));
        if (!frame.Custom.IsEmpty())
            customBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteCustom"), sizeof(float), frame.Custom.Num(),
                frame.Custom.GetData(), frame.Custom.Num() * sizeof(float));
        if (frame.SegmentOf.Num() == count)
            segmentOfBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteSegmentOf"), sizeof(uint32), count,
                frame.SegmentOf.GetData(), count * sizeof(uint32));
    }
    else
    {
        // #265: no gathered copy. Each member's range of the batch buffers is reserved and filled straight from the
        // member's own arrays into the mapped upload memory when the graph uploads (one copy, as a separate draw's
        // upload), so neither the game thread nor this thread copies the members' particles first.
        using FParts = TArray<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>>;
        const auto members = MakeShared<FParts, ESPMode::ThreadSafe>(frame.Parts);
        const auto& head = *frame.Parts[0];
        const auto customStride = head.Count > 0 ? head.Custom.Num() / head.Count : 0;
        particleBuffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32) * words, count),
            TEXT("LiberaGpu.CpuSpriteParticles"));
        graph.QueueBufferUpload(particleBuffer, [members](void* data, uint32)
        {
            auto* out = static_cast<uint8*>(data);
            for (const auto& part : *members)
            {
                const auto bytes = SIZE_T(part->Particles.Num()) * sizeof(uint32);
                FMemory::Memcpy(out, part->Particles.GetData(), bytes);
                out += bytes;
            }
        });
        if (customStride > 0)
        {
            customBuffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), count * customStride),
                TEXT("LiberaGpu.CpuSpriteCustom"));
            graph.QueueBufferUpload(customBuffer, [members, customStride](void* data, uint32)
            {
                auto* out = static_cast<float*>(data);
                for (const auto& part : *members)
                {
                    if (part->Custom.Num() == part->Count * customStride)
                        FMemory::Memcpy(out, part->Custom.GetData(), part->Custom.Num() * sizeof(float));
                    else
                        FMemory::Memzero(out, SIZE_T(part->Count) * customStride * sizeof(float));
                    out += SIZE_T(part->Count) * customStride;
                }
            });
        }
        segmentOfBuffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), count),
            TEXT("LiberaGpu.CpuSpriteSegmentOf"));
        graph.QueueBufferUpload(segmentOfBuffer, [members](void* data, uint32)
        {
            auto* out = static_cast<uint32*>(data);
            for (auto index = 0; index < members->Num(); ++index)
                for (auto i = 0; i < (*members)[index]->Count; ++i) *out++ = uint32(index);
        });
    }
    const auto particles = graph.CreateSRV(particleBuffer);
    const auto customData = customBuffer ? graph.CreateSRV(customBuffer) : nullptr;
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
    render.LodFade = frame.LodFade; // #249
    const auto batch = !frame.Segments.IsEmpty();
    FRDGBufferRef outputs = nullptr;
    if (!batch)
    {
        outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, GMaxRHIFeatureLevel,
            TEXT("LiberaCpuSprite"));
    }
    else if (segmentOfBuffer)
    {
        // #265: every member's particles in one dispatch, positions relative to the batch origin.
        const auto segments = graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteSegments"),
            sizeof(FVector4f), frame.Segments.Num(), frame.Segments.GetData(), frame.Segments.Num() * sizeof(FVector4f)));
        const auto segmentOf = graph.CreateSRV(segmentOfBuffer);
        outputs = AddLiberaGpuRenderGraphBatchPass(graph, particles, customData, segments, segmentOf, count, render,
            GMaxRHIFeatureLevel, TEXT("LiberaCpuSprite"));
    }
    if (!outputs) return false;
    FVector4f rows[6];
    LiberaGpuInstanceRows(render, !step.bModel, rows);
    auto sorted = false;
    // #265: a batch sorts every member's particles together in the first member's view (the batch's space); a sort box
    // is one member's, so a batch of several sorts exactly (an all-zero plan).
    static const uint32 kLbExactPlan[528]{};
    const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, step, render.View, sorted,
        frame.Segments.Num() > FLiberaGpuCpuSpriteFrame::kLbSegmentVectors ? kLbExactPlan : nullptr);
    if (step.bModel)
    {
        AddLiberaGpuModelInstancesBuild(graph, step, particles, outputs, count, rows, instances, order, sorted);
        return true;
    }
    FRDGBufferRef timeline = nullptr;
    if (step.bSpriteAnimation && !step.SpriteValues.IsEmpty())
    {
        if (!resources.Timeline)
            resources.Timeline = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteTimeline"),
                16, step.SpriteValues.Num() / 4, step.SpriteValues.GetData(), step.SpriteValues.Num() * sizeof(float)));
        timeline = graph.RegisterExternalBuffer(resources.Timeline);
    }
    const auto built = AddLiberaGpuSpriteInstancesBuild(graph, timeline, step, particles, outputs, count, parts, rows,
        instances, order, sorted, true, drawnSlots);
    if (channels) *channels = built;
    return built != nullptr;
}
}

bool FLiberaGpuCpuSprites::Write(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 capacity,
    TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame)
{
    check(IsInGameThread());
    if (!Step || !scene || !primitive || !primitive->GetSceneProxy() || capacity < InstanceCount(frame->Count) ||
        !frame->HasParticles())
        return false;
    auto step = Step.ToSharedRef();
    auto resources = Resources.ToSharedRef();
    auto bounds = Bounds.ToSharedRef();
    const auto parts = Parts();
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [step, resources, bounds, frame, parts, capacity](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE))
            return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.CpuSprites");
        auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(capacity) * 4u),
            TEXT("LiberaGpu.CpuSpriteInstances"));
        FRDGBufferRef slots = nullptr, extra = nullptr;
        const auto built = LiberaGpuCpuSpriteChain::Add(graph, *step, *resources, *frame, parts, instances, &slots, &extra);
        bounds->Update(graph, instances, built ? uint32(frame->Count * parts) : 0u, *frame);
        AddLiberaGpuInstanceSceneWrite(graph, params, instances, extra, capacity, frame->HostOrigin,
            frame->bParticleIndex ? slots : nullptr);
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    return true;
}

bool FLiberaGpuCpuSprites::WriteExpanded(const TSharedRef<FLiberaGpuModelExpansion, ESPMode::ThreadSafe>& expansion,
    TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame)
{
    check(IsInGameThread());
    const auto capacity = expansion->GetCapacity();
    if (!Step || !Step->bModel || capacity < frame->Count || !frame->HasParticles()) return false;
    auto step = Step.ToSharedRef();
    auto resources = Resources.ToSharedRef();
    auto bounds = Bounds.ToSharedRef();
    ENQUEUE_RENDER_COMMAND(LiberaGpuCpuModelExpand)([step, resources, bounds, frame, expansion, capacity](
        FRHICommandListImmediate& commandList)
    {
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.CpuModelExpand");
            auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(capacity) * 4u),
                TEXT("LiberaGpu.CpuModelInstances"));
            const auto built = LiberaGpuCpuSpriteChain::Add(graph, *step, *resources, *frame, 1, instances, nullptr, nullptr);
            bounds->Update(graph, instances, built ? uint32(frame->Count) : 0u, *frame);
            expansion->AddWritePasses(graph, instances, built ? frame->Count : 0);
        }
        graph.Execute();
        expansion->InitAfterWrite(commandList);
    });
    return true;
}

static std::atomic<uint64> GLiberaCpuSpriteTargetDispatches{0};

uint64 LiberaGpuCpuSpriteTargetDispatches()
{
    return GLiberaCpuSpriteTargetDispatches.load(std::memory_order_relaxed);
}

FLiberaRenderTargetGpuSource FLiberaGpuCpuSprites::RenderTargetSource(
    TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame) const
{
    check(IsInGameThread());
    if (!Step || !frame->HasParticles()) return {};
    auto step = Step.ToSharedRef();
    auto resources = Resources.ToSharedRef();
    const auto parts = Parts();
    return [step, resources, frame, parts](FRDGBuilder& graph, const FSceneView&, FLiberaRenderTargetGpuInstances& output) -> bool
    {
        // The CPU evaluator's one view (frame.View), as the CPU path's quads: a slot is not per camera.
        const auto count = frame->Count * parts;
        if (count <= 0) return false;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.CpuSpriteRenderTarget");
        const auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * 4u),
            TEXT("LiberaGpu.CpuSpriteTargetInstances"));
        FRDGBufferRef channels = nullptr;
        if (!LiberaGpuCpuSpriteChain::Add(graph, *step, *resources, *frame, parts, instances, nullptr, &channels) || !channels)
            return false;
        GLiberaCpuSpriteTargetDispatches.fetch_add(1, std::memory_order_relaxed);
        output.Instances = instances;
        output.Custom = channels;
        output.Count = uint32(count);
        output.CustomStride = 4;
        output.Capacity = uint32(frame->Count); // part-major: instance i draws particle i % Count
        output.Origin = frame->HostOrigin;
        return true;
    };
}

bool FLiberaGpuCpuSprites::ReadInstances(const FLiberaGpuCpuSpriteFrame& frame, TArray<float>& instances, TArray<float>& channels,
    TArray<uint32>& slots)
{
    check(IsInGameThread());
    instances.Reset();
    channels.Reset();
    slots.Reset();
    const auto count = InstanceCount(frame.Count);
    if (!Step || count <= 0 || !frame.HasParticles()) return false;
    auto ok = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuCpuSpritesRead)([&](FRHICommandListImmediate& commandList)
    {
        FRHIGPUBufferReadback instanceReadback(TEXT("LiberaGpu.CpuSpriteInstancesReadback"));
        FRHIGPUBufferReadback channelReadback(TEXT("LiberaGpu.CpuSpriteChannelsReadback"));
        FRHIGPUBufferReadback slotReadback(TEXT("LiberaGpu.CpuSpriteSlotsReadback"));
        FRDGBuilder graph(commandList);
        auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * 4u), TEXT("LiberaGpu.CpuSpriteInstances"));
        FRDGBufferRef drawn = nullptr, extra = nullptr;
        const auto built = LiberaGpuCpuSpriteChain::Add(graph, *Step, *Resources, frame, Parts(), buffer, &drawn, &extra);
        // #285 stage 2: a model's chain writes instances only (no channels or drawn slots).
        const auto model = Step->bModel;
        if (!built || (!model && (!extra || !drawn))) return;
        const auto bytes = uint32(count) * 64u;
        AddEnqueueCopyPass(graph, &instanceReadback, buffer, bytes);
        if (!model)
        {
            AddEnqueueCopyPass(graph, &channelReadback, extra, bytes);
            AddEnqueueCopyPass(graph, &slotReadback, drawn, uint32(count) * 4u);
        }
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, instanceReadback) ||
            (!model && (!WaitForLiberaGpuReadback(commandList, channelReadback) || !WaitForLiberaGpuReadback(commandList, slotReadback))))
            return;
        if (model)
        {
            if (const auto* data = static_cast<const float*>(instanceReadback.Lock(bytes)))
            {
                instances.Append(data, count * 16);
                instanceReadback.Unlock();
            }
            ok = instances.Num() == count * 16;
            return;
        }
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

bool LiberaGpuCpuSpriteSegment(const FLiberaGpuCpuSpriteFrame& member, const FVector& batchOrigin, TArray<FVector4f>& segments)
{
    // The member's origin offset in host units, then in effect space through the basis (rows 0-2, no translation).
    const auto offset = member.HostOrigin - batchOrigin;
    auto basis = FMatrix::Identity;
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column) basis.M[row][column] = member.EffectToHost.M[row][column];
    if (FMath::Abs(basis.Determinant()) < UE_SMALL_NUMBER) return false;
    const auto inverse = basis.Inverse();
    FVector effect;
    for (auto row = 0; row < 3; ++row)
        effect[row] = inverse.M[row][0] * offset.X + inverse.M[row][1] * offset.Y + inverse.M[row][2] * offset.Z;
    for (auto row = 0; row < 4; ++row)
        segments.Add(FVector4f(member.View.M[row][0], member.View.M[row][1], member.View.M[row][2], member.View.M[row][3]));
    for (auto row = 0; row < 4; ++row)
        segments.Add(FVector4f(member.Draw.M[row][0], member.Draw.M[row][1], member.Draw.M[row][2], member.Draw.M[row][3]));
    segments.Add(FVector4f(float(effect.X), float(effect.Y), float(effect.Z), member.SizeScale));
    segments.Add(member.LodFade);
    segments.Add(FVector4f(FMath::AsFloat(member.QualityTier), 0, 0, 0));
    return true;
}

bool FLiberaGpuCpuSprites::SameChain(const FLiberaGpuCpuSprites& other) const
{
    if (!Step || !other.Step) return false;
    if (Step == other.Step) return true;
    const auto& a = *Step;
    const auto& b = *other.Step;
    return a.RenderPacket == b.RenderPacket && a.RenderStride == b.RenderStride && a.RenderPositionSlot == b.RenderPositionSlot &&
        a.SortMode == b.SortMode && a.SortMethod == b.SortMethod && a.SortResolution == b.SortResolution &&
        a.bSortBox == b.bSortBox && a.SortBoxCenter == b.SortBoxCenter && a.SortBoxExtent == b.SortBoxExtent &&
        a.bSpriteAnimation == b.bSpriteAnimation && a.SpritePartCount == b.SpritePartCount && a.SpriteValues == b.SpriteValues;
}

uint32 FLiberaGpuCpuSprites::ChainHash() const
{
    if (!Step) return 0;
    auto hash = FCrc::MemCrc32(Step->RenderPacket.GetData(), Step->RenderPacket.Num());
    hash = FCrc::MemCrc32(Step->SpriteValues.GetData(), Step->SpriteValues.Num() * sizeof(float), hash);
    const int32 values[]{Step->RenderStride, Step->SortMode, Step->SortMethod, Step->SpritePartCount};
    return FCrc::MemCrc32(values, sizeof values, hash);
}

bool FLiberaGpuCpuSprites::ReachMargin(double estimate, double& margin) const
{
    if (!Bounds) return false;
    FScopeLock guard(&Bounds->Lock);
    Bounds->Reach.estimate(estimate);
    if (!Bounds->Reach.known()) return false;
    margin = Bounds->Reach.margin();
    return true;
}
