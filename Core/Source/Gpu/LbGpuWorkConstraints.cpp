// The GPU constraint solver as work lists (#108, #193, #469, #574; docs/design/constraint-domain.md, GpuConstraint.lsl).
#include "LbGpuWorkBuild.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

enum ConstraintKernel : std::uint32_t { BeginKernel, SolveKernel, FinishKernel, ResetKernel, GatherKernel, LinkKernel };

// GpuConstraint.shader.json: resources and constants in its order.
struct ConstraintConstants {
    std::uint32_t capacity, spawnTotal, customStride, idOffset, prevOffset, restOffset, invMassOffset, linkOffset;
    std::uint32_t restScaleOffset, tensionOffset, pass, iterations, substeps, linkClass, segmentCapacity, pointCapacity;
    float deltaTime, substepTime, compliance, bendCompliance, damping, breakStretch, relaxation;
    std::uint32_t shapeCount;
    float collideRadius, collideFriction;
    std::uint32_t breakEvents, firstNew, further, particleLayout, reserved[2];
};
static_assert(sizeof(ConstraintConstants) == 128 && offsetof(ConstraintConstants, deltaTime) == 64);

// One list's passes of a Constraint: the bindings that all of them share, and their constants but for what a pass changes.
struct ConstraintPasses {
    static constexpr auto module = Module::Constraint;
    Builder& builder;
    std::uint32_t bound[8]; // Particles, CustomData, Positions, Links, TopologyPoints, TopologySegments, TopologyCounters, Events
    ConstraintConstants constants{};
    std::uint32_t threads, step = 0;

    ConstraintPasses(Builder& to, const ConstraintSettings& settings, const ConstraintStep& input, const ConstraintBuffers& buffers) : builder(to)
    {
        const std::uint32_t externals[8] = {buffers.particles, buffers.customData, buffers.positions, buffers.links, buffers.noPoints,
            buffers.noWords, buffers.noWords, buffers.events};
        for (auto slot = 0u; slot < 8; ++slot) bound[slot] = given(builder, externals[slot], module, slot);
        constants = {input.capacity, input.spawnTotal, input.customStride, settings.idOffset, settings.prevOffset, settings.restOffset,
            settings.invMassOffset, settings.linkOffset, settings.restScaleOffset, settings.tensionOffset, 0, settings.iterations,
            settings.substeps, 0, 0, 0, 0, 0, settings.compliance, settings.bendCompliance, settings.damping, settings.breakStretch,
            1.5f, // GpuConstraints.Relaxation
            settings.shapeCount, settings.collideRadius, settings.collideFriction, input.breakEvents,
            input.spawnTotal - input.spawnCount + 1u, input.constraint, input.particleLayout, {}};
        threads = input.capacity;
    }

    void add(std::uint32_t kernel, std::uint32_t bindings, std::uint32_t count)
    {
        addDispatch(builder, module, kernel, Stage::None, step++, bindings, append(builder.data, &constants, sizeof constants), sizeof constants,
            groupsFor(count));
    }

    auto bindAll() -> std::uint32_t
    {
        const auto first = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), bound, bound + 8);
        return first;
    }
};

inline auto runs(const ConstraintStep& step) noexcept -> bool { return step.capacity != 0 && step.customStride != 0; }

} // namespace gpu_work_detail

using namespace gpu_work_detail;

auto constraintSpawnTotal(std::uint32_t previousTotal, std::uint32_t spawnStart, std::uint32_t spawnCount, std::uint32_t capacity) noexcept -> std::uint32_t
{
    if (capacity == 0) return previousTotal;
    auto total = previousTotal + spawnCount;
    const auto cursor = (spawnStart % capacity + spawnCount) % capacity;
    if (total % capacity != cursor) total += (cursor + capacity - total % capacity) % capacity;
    return total;
}

void addConstraintBegin(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step, const ConstraintBuffers& buffers)
{
    if (!runs(step)) return;
    auto passes = ConstraintPasses(builder, settings, step, buffers);
    passes.add(BeginKernel, passes.bindAll(), passes.threads);
}

void addConstraintLinks(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step, const ConstraintBuffers& buffers,
    const ConstraintGather* gathers, std::uint32_t gatherCount)
{
    if (!runs(step)) return;
    auto passes = ConstraintPasses(builder, settings, step, buffers);
    const auto plain = passes.bindAll();
    passes.add(ResetKernel, plain, passes.threads);
    const auto constants = passes.constants;
    for (auto index = 0u; index < gatherCount; ++index)
    {
        const auto& gather = gathers[index];
        const auto topology = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), passes.bound, passes.bound + 8);
        const std::uint32_t externals[3] = {gather.points, gather.segments, gather.counters};
        for (auto slot = 0u; slot < 3; ++slot) builder.bindings[topology + 4 + slot] = given(builder, externals[slot], Module::Constraint, 4 + slot);
        passes.constants.linkClass = gather.bend;
        passes.constants.segmentCapacity = gather.segmentCapacity;
        passes.constants.pointCapacity = gather.pointCapacity;
        passes.add(GatherKernel, topology, gather.segmentCapacity);
    }
    passes.constants = constants;
    passes.add(LinkKernel, plain, passes.threads);
}

void addConstraintSolve(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step, const ConstraintBuffers& buffers)
{
    const auto count = settings.iterations * settings.substeps;
    if (count == 0 || !runs(step)) return;
    auto passes = ConstraintPasses(builder, settings, step, buffers);
    passes.constants.deltaTime = step.deltaTime;
    passes.constants.substepTime = step.deltaTime / static_cast<float>(settings.substeps);
    const auto plain = passes.bindAll();
    auto solve = plain;
    if (buffers.shapes != kLbUnbound)
    {
        solve = passes.bindAll();
        builder.bindings[solve + 4] = given(builder, buffers.shapes, Module::Constraint, 4);
    }
    for (auto pass = 0u; pass < count; ++pass)
    {
        passes.constants.pass = pass;
        passes.add(SolveKernel, solve, passes.threads);
    }
    passes.constants.pass = count;
    passes.add(FinishKernel, plain, passes.threads);
}

} // namespace liberafx::gpu_work
