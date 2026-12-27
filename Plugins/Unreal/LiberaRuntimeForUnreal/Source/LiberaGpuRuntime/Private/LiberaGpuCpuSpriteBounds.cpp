#include "LiberaGpuCpuSpriteBounds.h"
#include "LiberaGpuShaders.h"
#include "LiberaGpuWork.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

static constexpr uint32 kLbReachBytes = 2 * sizeof(uint32);

int32 FLiberaGpuCpuSpriteBounds::Update(FRDGBuilder& graph, FRDGBufferRef instances, uint32 count,
    const FLiberaGpuCpuSpriteFrame& frame, const FLiberaGpuFlowStep& step, FRDGBufferRef outputs)
{
    auto free = -1;
    for (auto slot = 0; slot < kLbSlots; ++slot)
    {
        if (bPending[slot] && Readbacks[slot].IsReady())
        {
            auto reach = -1.0; // no instance drawn: the tracker keeps what it has
            if (const auto* data = static_cast<const uint32*>(Readbacks[slot].Get().Lock(kLbReachBytes)))
            {
                reach = liberafx::gpu_work::reachOf(data);
                Readbacks[slot].Get().Unlock();
            }
            bPending[slot] = false;
            FScopeLock guard(&Lock);
            Reach.add(reach);
        }
        if (!bPending[slot] && free < 0) free = slot;
    }
    if (free < 0 || !frame.Positions.valid || count == 0) return -1; // every download in flight: skip, never wait
    const auto port = LiberaGpuStepPort(step, liberafx::draw::kLbWorldOffsetChannel);
    const auto offsets = port != INDEX_NONE && outputs;
    auto input = liberafx::gpu_work::ReachInput{};
    input.instances = count;
    if (offsets)
    {
        input.particles = uint32(frame.Count);
        input.outputStride = uint32(step.RenderStride);
        input.offsetSlot = uint32(step.ParameterOffsets[port]);
        input.unitsPerMetre = LiberaGpuUnitsPerMetre(frame.EffectToHost);
    }
    for (auto axis = 0; axis < 3; ++axis)
    {
        input.boxMin[axis] = float(frame.Positions.min[axis]);
        input.boxMax[axis] = float(frame.Positions.max[axis]);
        input.meshCentre[axis] = float(frame.MeshCentre[axis]);
        input.meshExtent[axis] = float(frame.MeshExtent[axis]);
    }
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto words = liberafx::gpu_work::addReach(builder, input, 0, offsets ? 1u : liberafx::gpu_work::kLbUnbound);
    const auto buffers = AddLiberaGpuWork(graph, builder.view(), {{instances, nullptr}, {outputs, nullptr}}, nullptr, nullptr);
    const auto reach = buffers[words];
    Readbacks[free].Enqueue(graph, reach, kLbReachBytes, TEXT("LiberaGpu.CpuSpriteBoundsReadback"));
    bPending[free] = true;
    return free;
}
