// #151 fix 2b: CPU sprites through the GPU sprite chain (Gpu/LiberaGpuCpuSprites.h).
#include "Gpu/LiberaGpuCpuSprites.h"
#include "LiberaGpuCpuSpriteBounds.h"
#include "LiberaGpuState.h"
#include "GPUSceneWriter.h"
#include "PrimitiveSceneDesc.h"
#include "SceneInterface.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Gpu/LbInstanceLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <atomic>

// The sprite timeline, uploaded once per writer.
struct FLiberaGpuCpuSpriteResources
{
    TRefCountPtr<FRDGPooledBuffer> Timeline;
};

FLiberaGpuCpuSprites::FLiberaGpuCpuSprites() = default;
FLiberaGpuCpuSprites::~FLiberaGpuCpuSprites() = default;

namespace
{
// All that decides what the chain writes: draws with one number are drawn by one chain.
uint64 HashChain(const FLiberaGpuFlowStep& step)
{
    uint64 hash = 14695981039346656037ull;
    const auto mix = [&hash](const void* data, SIZE_T bytes) {
        const auto* p = static_cast<const uint8*>(data);
        for (SIZE_T index = 0; index < bytes; ++index) hash = (hash ^ p[index]) * 1099511628211ull;
    };
    const auto array = [&mix](const auto& values) {
        const auto count = values.Num();
        mix(&count, sizeof count);
        mix(values.GetData(), count * sizeof(*values.GetData()));
    };
    array(step.RenderPacket);
    array(step.SpriteValues);
    array(step.ParameterOffsets);
    array(step.ParameterValues);
    const int32 values[]{step.RenderStride, int32(step.ParticleLayout), step.bModel ? 1 : 0, step.bFrameBlend ? 1 : 0, step.bSpriteAnimation ? 1 : 0,
        step.SpritePartCount, step.RenderPositionSlot, step.RenderRightSlot, step.RenderUpSlot, step.RenderZAxisSlot, step.RenderScaleSlot,
        step.RenderSizeSlot, step.RenderColorSlot, step.SortMode, step.SortMethod, step.SortResolution, step.bSortBox ? 1 : 0,
        step.ParameterFirstChannel};
    mix(values, sizeof values);
    if (step.bSortBox)
    {
        mix(&step.SortBoxCenter, sizeof step.SortBoxCenter);
        mix(&step.SortBoxExtent, sizeof step.SortBoxExtent);
    }
    return hash == 0 ? 1 : hash;
}
}

bool FLiberaGpuCpuSprites::Configure(const liberafx::draw::Draw& draw)
{
    Step.Reset();
    Chain = 0;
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
    step->ParticleLayout = draw.gpuRenderGraph->particleLayout;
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
    LiberaGpuSetStepParameters(*step, draw.materialParameters);
    if (draw.spriteAnimation)
    {
        step->bSpriteAnimation = true;
        step->SpritePartCount = static_cast<int32>(draw.spriteAnimation->partCount);
        step->SpriteValues.Reserve(static_cast<int32>(draw.spriteAnimation->values.size()));
        for (const auto value : draw.spriteAnimation->values) step->SpriteValues.Add(static_cast<float>(value));
    }
    Step = step;
    Chain = HashChain(*step);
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
    const auto words = int32(liberafx::gpu::gpuParticleWords(ParticleLayout));
    if (Parts.IsEmpty()) return Particles.Num() == Count * words;
    auto count = 0;
    for (const auto& part : Parts)
    {
        if (!part || part->ParticleLayout != ParticleLayout || part->Particles.Num() != part->Count * words) return false;
        count += part->Count;
    }
    return count == Count;
}

namespace LiberaGpuCpuSpriteChain
{
// #573: for each particle of the frame its entry in the table before, its entry in the new one, and its mark.
FRDGBufferRef AddPlaces(FRDGBuilder& graph, const TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>& frame)
{
    const auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, frame->Count), TEXT("LiberaGpu.CpuModelPlaceOf"));
    graph.QueueBufferUpload(buffer, [frame](void* data, uint32)
    {
        auto* out = static_cast<FUintVector4*>(data);
        const auto add = [&out](const FLiberaGpuCpuSpriteFrame& part, FIntPoint first)
        {
            const auto salt = part.PlaceSalt * 2654435761u;
            for (const auto& place : part.Places)
                *out++ = FUintVector4(first.X == INDEX_NONE ? MAX_uint32 : uint32(first.X) + place.slot, uint32(first.Y) + place.slot, place.mark ^ salt, 0);
        };
        if (frame->Parts.IsEmpty()) add(*frame, FIntPoint::ZeroValue);
        for (auto index = 0; index < frame->Parts.Num(); ++index) add(*frame->Parts[index], frame->PartPlaces[index]);
    });
    return buffer;
}

// The chain on one frame's particles: Render Graph, sort, sprite instances (CPU flag) or (#285 stage 2) model instances.
// Fills instances (capacity instances, zero past the frame's) and returns whether it built them (false without particles
// or a valid graph); channels: a sprite's channels buffer (null for a model); parameters: #300 the instances' material
// parameter blocks (null for a draw without them); rendered: the Render Graph's rows.
bool Add(FRDGBuilder& graph, const FLiberaGpuFlowStep& step, FLiberaGpuCpuSpriteResources& resources,
    const FLiberaGpuCpuSpriteFrame& frame, int32 parts, FRDGBufferRef instances, FRDGBufferRef* drawnSlots,
    FRDGBufferRef* channels, FRDGBufferRef* parameters = nullptr, FRDGBufferRef* rendered = nullptr,
    FLiberaGpuInstancePlaces* places = nullptr)
{
    if (channels) *channels = nullptr;
    if (parameters) *parameters = nullptr;
    // Instances past this frame's particles stay all zero: the scene writer hides them.
    AddClearUAVFloatPass(graph, graph.CreateUAV(instances), 0.0f);
    const auto count = frame.Count;
    if (count <= 0) return false;
    // #394: the rows the packet reads, as the shaders get them from the step (FLiberaGpuFlowStep::ParticleLayout).
    const auto words = int32(liberafx::gpu::gpuParticleWords(frame.ParticleLayout));
    const auto rows16 = uint32(count) * uint32(words) * uint32(sizeof(uint32)) / liberafx::gpu::kLbGpuParticleRowBytes;
    FRDGBufferRef particleBuffer = nullptr, segmentOfBuffer = nullptr;
    if (frame.Parts.IsEmpty())
    {
        particleBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteParticles"), liberafx::gpu::kLbGpuParticleRowBytes,
            rows16, frame.Particles.GetData(), SIZE_T(count) * words * sizeof(uint32));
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
        particleBuffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(liberafx::gpu::kLbGpuParticleRowBytes, rows16),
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
    auto render = FLiberaGpuRenderView{};
    render.Step = &step;
    render.View = frame.View;
    render.Draw = frame.Draw;
    render.EffectToHost = frame.EffectToHost;
    render.HostOrigin = frame.HostOrigin;
    render.SizeScale = frame.SizeScale;
    render.Time = frame.Time;
    render.QualityTier = frame.QualityTier;
    render.Finish = frame.Finish;
    render.Clock = frame.Clock;
    render.Projection = frame.Projection;
    const auto batch = !frame.Segments.IsEmpty();
    FRDGBufferRef outputs = nullptr;
    if (!batch)
    {
        outputs = AddLiberaGpuRenderGraphPass(graph, particles, count, render, GMaxRHIFeatureLevel,
            TEXT("LiberaCpuSprite"));
    }
    else if (segmentOfBuffer)
    {
        // #265: every member's particles in one dispatch, positions relative to the batch origin.
        const auto segments = graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuSpriteSegments"),
            sizeof(FVector4f), frame.Segments.Num(), frame.Segments.GetData(), frame.Segments.Num() * sizeof(FVector4f)));
        const auto segmentOf = graph.CreateSRV(segmentOfBuffer);
        outputs = AddLiberaGpuRenderGraphBatchPass(graph, particles, segments, segmentOf, count, render,
            GMaxRHIFeatureLevel, TEXT("LiberaCpuSprite"));
    }
    if (!outputs) return false;
    if (rendered) *rendered = outputs;
    FVector4f rows[6];
    LiberaGpuInstanceRows(render, !step.bModel, rows);
    auto sorted = false;
    // #265: a batch sorts every member's particles together in the first member's view (the batch's space); a sort box
    // is one member's, so a batch of several sorts exactly (an all-zero plan).
    static const uint32 kLbExactPlan[528]{};
    const auto order = AddLiberaGpuParticleSort(graph, particles, outputs, count, step, render.View, sorted,
        frame.Segments.Num() > FLiberaGpuCpuSpriteFrame::kLbSegmentVectors ? kLbExactPlan : nullptr);
    if (parameters) *parameters = AddLiberaGpuInstanceParameters(graph, step, outputs, render.EffectToHost, count, parts,
        !step.bModel, order, sorted);
    if (step.bModel)
    {
        if (places) *places = {particles, 0, frame.ParticleLayout, order, sorted, nullptr, frame.PlaceRows}; // #573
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
    TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> frame, const FLiberaGpuModelShare& share)
{
    check(IsInGameThread());
    if (!Step || !scene || !primitive || !primitive->GetSceneProxy() || capacity < InstanceCount(frame->Count) ||
        frame->ParticleLayout != Step->ParticleLayout || !frame->HasParticles())
        return false;
    auto step = Step.ToSharedRef();
    auto resources = Resources.ToSharedRef();
    auto bounds = Bounds.ToSharedRef();
    const auto parts = Parts();
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [step, resources, bounds, frame, parts, capacity, share](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE))
            return;
        RDG_EVENT_SCOPE(graph, "LiberaGpu.CpuSprites");
        auto instances = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(capacity) * 4u),
            TEXT("LiberaGpu.CpuSpriteInstances"));
        FRDGBufferRef slots = nullptr, extra = nullptr, parameters = nullptr, outputs = nullptr;
        auto places = FLiberaGpuInstancePlaces{};
        const auto built = LiberaGpuCpuSpriteChain::Add(graph, *step, *resources, *frame, parts, instances, &slots, &extra,
            &parameters, &outputs, &places);
        if (share.Places && places.Rows > 0) places.Of = LiberaGpuCpuSpriteChain::AddPlaces(graph, frame);
        if (share.Shows != FLiberaGpuModelShare::EShows::Mirrored) // measured with the others
            bounds->Update(graph, instances, built ? uint32(frame->Count * parts) : 0u, *frame, step.Get(), outputs);
        AddLiberaGpuInstanceSceneWrite(graph, params, instances, extra, capacity, frame->HostOrigin,
            frame->bParticleIndex ? slots : nullptr, parameters, *step, {}, share, places);
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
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
    if (!Step || frame->ParticleLayout != Step->ParticleLayout || !frame->HasParticles()) return {};
    auto step = Step.ToSharedRef();
    auto resources = Resources.ToSharedRef();
    const auto parts = Parts();
    return [step, resources, frame, parts](FRDGBuilder& graph, const FSceneView&, FLiberaRenderTargetGpuInstances& output,
        FLiberaGpuStages*) -> bool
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
        output.CustomStride = liberafx::gpu::kLbSpriteChannelsRowCount;
        output.Capacity = uint32(frame->Count); // part-major: instance i draws particle i % Count
        output.Origin = frame->HostOrigin;
        return true;
    };
}

bool FLiberaGpuCpuSprites::ReadInstances(const FLiberaGpuCpuSpriteFrame& frame, TArray<float>& instances, TArray<float>& channels,
    TArray<uint32>& slots, TArray<float>* parameters)
{
    check(IsInGameThread());
    if (parameters) parameters->Reset();
    instances.Reset();
    channels.Reset();
    slots.Reset();
    const auto count = InstanceCount(frame.Count);
    if (!Step || count <= 0 || frame.ParticleLayout != Step->ParticleLayout || !frame.HasParticles()) return false;
    auto ok = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuCpuSpritesRead)([&](FRHICommandListImmediate& commandList)
    {
        FRHIGPUBufferReadback instanceReadback(TEXT("LiberaGpu.CpuSpriteInstancesReadback"));
        FRHIGPUBufferReadback channelReadback(TEXT("LiberaGpu.CpuSpriteChannelsReadback"));
        FRHIGPUBufferReadback slotReadback(TEXT("LiberaGpu.CpuSpriteSlotsReadback"));
        FRHIGPUBufferReadback parameterReadback(TEXT("LiberaGpu.InstanceParametersReadback"));
        FRDGBuilder graph(commandList);
        auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * 4u), TEXT("LiberaGpu.CpuSpriteInstances"));
        FRDGBufferRef drawn = nullptr, extra = nullptr, blocks = nullptr;
        const auto built = LiberaGpuCpuSpriteChain::Add(graph, *Step, *Resources, frame, Parts(), buffer, &drawn, &extra,
            parameters ? &blocks : nullptr);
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
        const auto parameterFloats = count * Step->ParameterOffsets.Num() * 4;
        if (blocks) AddEnqueueCopyPass(graph, &parameterReadback, blocks, uint32(parameterFloats) * 4u);
        graph.Execute();
        if (blocks && WaitForLiberaGpuReadback(commandList, parameterReadback))
            if (const auto* data = static_cast<const float*>(parameterReadback.Lock(uint32(parameterFloats) * 4u)))
            {
                parameters->Append(data, parameterFloats);
                parameterReadback.Unlock();
            }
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
    segments.Add(FVector4f(FMath::AsFloat(member.QualityTier), member.Finish.X, member.Finish.Y, member.Time));
    segments.Add(FVector4f(member.Clock[0], member.Clock[1], member.Clock[2], member.Clock[3]));
    segments.Add(FVector4f(member.Clock[4], 0, 0, 0));
    return true;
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
