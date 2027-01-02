#pragma once
// The settings of constraints and topologies for the work lists: from the description in the payload when the record names one, else from the numbers
// in the record (LbInteropGpuWork.cpp).
#include "LbInteropGpuSources.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <algorithm>
#include <cstring>

namespace interop_gpu_work_detail
{
// A source of another kind is a mistake; none is the old way.
inline bool sourceIs(LiberaGpuSourceHandle source, liberafx::gpu::GpuSourceKind kind) { return !source || source->source->kind() == kind; }

// The sources of a list that is being made. Unless it is kept, the engine never sees the list: what it took is given back, whatever ended it.
class ListSources final
{
public:
    explicit ListSources(const LiberaGpuWorkInputs& inputs) : inputs_(inputs)
    {
        each([](auto& source) { source.beginList(); });
    }
    ~ListSources()
    {
        if (!kept) each([](auto& source) { source.undoList(); });
    }
    ListSources(const ListSources&) = delete;
    auto operator=(const ListSources&) -> ListSources& = delete;
    bool kept = false;

private:
    template <typename Do>
    void each(Do&& act) const
    {
        const auto one = [&](LiberaGpuSourceHandle source) { if (source) act(*source->source); };
        for (auto index = 0u; index < inputs_.reduceCount; ++index) one(inputs_.reduces[index].source);
        for (auto index = 0u; index < inputs_.gatherCount; ++index) one(inputs_.gathers[index].source);
        for (auto index = 0u; index < inputs_.pointSetCount; ++index) one(inputs_.pointSets[index].source);
        for (auto index = 0u; index < inputs_.fluid2DCount; ++index) one(inputs_.fluid2Ds[index].gridSource);
        for (auto index = 0u; index < inputs_.fluid3DCount; ++index)
        {
            one(inputs_.fluid3Ds[index].cellsSource);
            one(inputs_.fluid3Ds[index].gridSource);
        }
    }
    const LiberaGpuWorkInputs& inputs_;
};

inline auto programOf(LiberaGpuPayloadHandle payload, std::uint32_t index) -> const liberafx::gpu_payload::Program*
{
    const auto& programs = liberafx::interop_detail::gpuPayloadOf(payload).programs;
    return index < programs.size() ? &programs[index] : nullptr;
}

inline auto constraintReadable(const LiberaGpuWorkConstraint& item) -> bool
{
    if (!item.payload) return true;
    const auto* program = programOf(item.payload, item.program);
    return program && item.constraint < program->constraints.size();
}

inline auto constraintSettings(const LiberaGpuWorkConstraint& item) -> liberafx::gpu_work::ConstraintSettings
{
    if (item.payload) return liberafx::gpu_work::constraintSettings(programOf(item.payload, item.program)->constraints[item.constraint]);
    auto settings = liberafx::gpu_work::ConstraintSettings{};
    settings.iterations = item.iterations;
    settings.substeps = item.substeps;
    settings.idOffset = item.idOffset;
    settings.prevOffset = item.prevOffset;
    settings.restOffset = item.restOffset;
    settings.invMassOffset = item.invMassOffset;
    settings.linkOffset = item.linkOffset;
    settings.restScaleOffset = item.restScaleOffset;
    settings.tensionOffset = item.tensionOffset;
    settings.shapeCount = item.shapeCount;
    settings.compliance = item.compliance;
    settings.bendCompliance = item.bendCompliance;
    settings.damping = item.damping;
    settings.breakStretch = item.breakStretch;
    settings.collideRadius = item.collideRadius;
    settings.collideFriction = item.collideFriction;
    settings.tetherLength = item.tetherLength;
    return settings;
}

inline auto breakEvents(const LiberaGpuWorkConstraint& item) -> std::uint32_t
{
    return item.payload ? liberafx::gpu_work::constraintBreakEvents(*programOf(item.payload, item.program), item.capacity) : item.breakEvents;
}

inline auto drawOf(const LiberaGpuWorkTopology& item) -> const liberafx::gpu_payload::TopologyDraw*
{
    const auto* program = programOf(item.payload, item.program);
    return program && item.draw < program->topologyDraws.size() ? &program->topologyDraws[item.draw] : nullptr;
}

inline auto topologyInput(const LiberaGpuWorkTopology& item) -> liberafx::gpu_work::TopologyInput
{
    auto input = liberafx::gpu_work::TopologyInput{};
    const auto* draw = item.payload ? drawOf(item) : nullptr;
    if (draw) input = liberafx::gpu_work::topologyInput(*draw, item.capacity);
    // Of the step; the width and tint may change in every frame.
    input.stage = static_cast<liberafx::gpu_work::TopologyStage>(item.stage);
    input.capacity = item.capacity;
    input.particleLayout = item.particleLayout;
    input.reset = item.reset;
    input.time = item.time;
    input.width = item.width;
    std::copy_n(item.tint, 4, input.tint);
    static_assert(sizeof input.pointRows == sizeof item.toEffect);
    std::memcpy(input.pointRows, item.toEffect, sizeof input.pointRows);
    input.custom.program = item.customProgram;
    if (draw) return input;
    input.builtCapacity = item.builtCapacity;
    input.rule = item.rule;
    input.metric = item.metric;
    input.falloff = item.falloff;
    input.aggregate = item.aggregate;
    input.passes = item.passes;
    input.includeSelf = item.includeSelf;
    input.links = item.links;
    input.trailPoints = item.trailPoints;
    input.maxNeighbors = item.maxNeighbors;
    input.subdivisions = item.subdivisions;
    input.curve = item.curve;
    input.crossRibbon = item.crossRibbon;
    input.loop = item.loop;
    input.valueRows = item.valueRows;
    input.uvMode = item.uvMode;
    input.maxAge = item.maxAge;
    input.minDistance = item.minDistance;
    input.joinGroup = item.joinGroup;
    input.maxSegment = item.maxSegment;
    input.maxLength = item.maxLength;
    input.tailWidth = item.tailWidth;
    input.tailAlpha = item.tailAlpha;
    input.radius = item.radius;
    input.maxDistance = item.maxDistance;
    input.blendWeight = item.blendWeight;
    input.filterLength = item.filterLength;
    std::copy_n(item.uv, 4, input.uv);
    std::copy_n(item.center, 3, input.center);
    input.custom.registers = item.customRegisters;
    input.custom.outputStride = item.customStride;
    input.custom.linkTo = item.customLinkTo;
    input.custom.width = item.customWidth;
    input.custom.color = item.customColor;
    input.custom.wrap = item.customWrap;
    input.custom.inputCount = item.customInputCount;
    input.custom.inputs = item.customInputs;
    input.pointValues = item.pointValues;
    input.pointValueCount = item.pointValueCount;
    return input;
}

// A word that says which rows a particle has, of a program or of uploaded CPU particles.
inline bool layoutKnown(std::uint32_t layout) { return liberafx::gpu::gpuParticleLayoutKnown(layout) || liberafx::gpu::gpuUploadLayoutKnown(layout); }

inline bool topologyReadable(const LiberaGpuWorkTopology& item)
{
    if (item.payload) return item.structSize == sizeof item && item.stage <= LIBERA_GPU_WORK_TOPOLOGY_FRAME && drawOf(item);
    return item.structSize == sizeof item && item.stage <= LIBERA_GPU_WORK_TOPOLOGY_FRAME && item.subdivisions != 0 &&
        (item.customInputCount == 0 || item.customInputs) && item.customInputCount <= liberafx::gpu_work::kLbTopologyInputs &&
        item.valueRows <= liberafx::gpu::gpuPointValueRows(liberafx::gpu::kLbGpuMaxPointValues) && (item.pointValueCount == 0 || item.pointValues);
}
} // namespace interop_gpu_work_detail
